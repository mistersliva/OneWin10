// The registry's index: changes anything in the registry by chance, and starts a process now and then. With
// POCKETNT_INDEX=check the kernel of each compares what the index says with what the journal does, and logs it.
//   index.exe NUMBER   another number, other changes. Each is a session that goes on with what the one before has left.
// link: ntdll.dll kernelbase.dll
#include "test.h"

typedef struct { u16 length, size; const u16* text; } String;
typedef struct { u32 size; HANDLE root; const String* name; u32 attributes; void *sd, *qos; } Attributes;
typedef struct { u32 size; u16 *reserved, *desktop, *title; u32 x[8]; u16 show, cb; void* r2; HANDLE in, out, err; } Startup;
typedef struct { HANDLE process, thread; u32 pid, tid; } ProcessInfo;
IMPORT u32 NtOpenKeyEx(HANDLE*, u32, Attributes*, u32);
IMPORT u32 NtCreateKey(HANDLE*, u32, Attributes*, u32, const String*, u32, u32*);
IMPORT u32 NtCreateKeyTransacted(HANDLE*, u32, Attributes*, u32, const String*, u32, HANDLE, u32*);
IMPORT u32 NtCreateRegistryTransaction(HANDLE*, u32, Attributes*, u32);
IMPORT u32 NtCommitRegistryTransaction(HANDLE, u32);
IMPORT u32 NtDeleteKey(HANDLE);
IMPORT u32 NtRenameKey(HANDLE, const String*);
IMPORT u32 NtSetValueKey(HANDLE, const String*, u32, u32, const void*, u32);
IMPORT u32 NtDeleteValueKey(HANDLE, const String*);
IMPORT u32 NtEnumerateKey(HANDLE, u32, u32, void*, u32, u32*);
IMPORT u32 NtEnumerateValueKey(HANDLE, u32, u32, void*, u32, u32*);
IMPORT u32 NtLoadKeyEx(Attributes*, Attributes*, u32, HANDLE, HANDLE, u32, HANDLE*, void*);
IMPORT u32 NtUnloadKey(Attributes*);
IMPORT u32 NtSetSecurityObject(HANDLE, u32, const void*);
IMPORT u32 NtClose(HANDLE);
IMPORT int DeleteFileW(const u16*);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, Startup*, ProcessInfo*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int CloseHandle(HANDLE);
IMPORT void Sleep(u32);
IMPORT u16* GetCommandLineW(void);

#define ALL 0x2000000
static u32 seed;
static u32 any(u32 n) {
    seed = seed * 1103515245 + 12345;
    return (seed >> 16) % n;
}
static u64 length(const u16* s) { u64 n = 0; while (s[n]) ++n; return n; }
static String string(const u16* s) { String r = {(u16)(2 * length(s)), (u16)(2 * length(s) + 2), s}; return r; }

// Few names, so that the same ones come again and again. Every other time the case is another one.
static u16 name_text[16];
static String some_name(void) {
    static const u16* const all[] = {L"One", L"Two", L"Three", L"Four", L"Five", L"\x00c4pfel", L"\x4e2d\x6587"};
    const u16* s = all[any(7)];
    u32 n = 0, upper = any(2);
    for (; s[n]; ++n) name_text[n] = upper && s[n] >= 'a' && s[n] <= 'z' ? s[n] - 32 : s[n];
    String r = {(u16)(2 * n), (u16)(2 * n), name_text};
    return r;
}

static HANDLE open(HANDLE root, String name) {
    Attributes a = {sizeof a, root, &name, 0x140};  // case does not count; a link itself, not where it leads
    HANDLE h = 0;
    return NtOpenKeyEx(&h, ALL, &a, 8) ? 0 : h;
}

// Below one of these: what Windows has there, and what was made here.
static const u16* const places[] = {
    L"\\REGISTRY\\MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer", L"\\REGISTRY\\MACHINE\\SOFTWARE\\Test-Index",
    L"\\REGISTRY\\MACHINE\\SYSTEM\\ControlSet001\\Services\\Tcpip", L"\\REGISTRY\\MACHINE\\HARDWARE",
    L"\\REGISTRY\\USER\\Test-A", L"\\REGISTRY\\USER\\Test-B", L"\\REGISTRY\\USER\\Test-C", L"\\REGISTRY\\USER\\.DEFAULT\\Software",
};
static HANDLE some_key(void) {
    HANDLE h = open(0, string(places[any(8)]));
    while (h && any(4)) {
        static struct { u64 time; u32 title, length; u16 name[260]; } kid;
        u32 count = 0, got;
        while (count < 40 && !NtEnumerateKey(h, count, 0, &kid, sizeof kid, &got)) ++count;
        if (!count || NtEnumerateKey(h, any(count), 0, &kid, sizeof kid, &got)) break;
        String name = {(u16)kid.length, (u16)kid.length, kid.name};
        HANDLE next = open(h, name);
        if (!next) break;
        NtClose(h);
        h = next;
    }
    return h;
}

// Self-relative ones, in bytes: to make them from text would start the services, which change the registry, too.
#define HEAD(control) 1, 0, control, 0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 20, 0, 0, 0
#define FULL_WORLD 0, 2, 20, 0, 0x3F, 0, 0xF, 0, 1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0
#define FULL_SYSTEM 0, 2, 20, 0, 0x3F, 0, 0xF, 0, 1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0
static u8 one_ace[] = {HEAD(4), 2, 0, 28, 0, 1, 0, 0, 0, FULL_WORLD};
static u8 two_aces[] = {HEAD(4), 2, 0, 48, 0, 2, 0, 0, 0, FULL_SYSTEM, FULL_WORLD};
static u8 its_own[] = {HEAD(0x10 | 4), 2, 0, 48, 0, 2, 0, 0, 0, FULL_WORLD, FULL_SYSTEM};  // protected from what is inherited
static void* const descriptors[3] = {one_ace, two_aces, its_own};

static u8 data[20000];
static void set_some(HANDLE k) {
    static const u32 sizes[] = {0, 1, 4, 13, 40, 300, 17000};
    u32 size = sizes[any(any(8) ? 6 : 7)];
    for (u32 i = 0; i < size && i < 64; ++i) data[i] = (u8)any(256);
    String name = some_name();
    if (!any(6)) name.length = 0;
    NtSetValueKey(k, &name, 0, any(12), data, size);
}
static void make_some(HANDLE k, HANDLE transaction) {
    String name = some_name(), cls = string(L"A class");
    Attributes a = {sizeof a, k, &name, 0x40, any(3) ? 0 : descriptors[any(3)]};
    HANDLE h = 0;
    u32 options = any(5) ? 0 : 1, how;
    if (transaction) NtCreateKeyTransacted(&h, ALL, &a, 0, 0, options, transaction, &how);
    else NtCreateKey(&h, ALL, &a, 0, any(4) ? 0 : &cls, options, &how);
    for (u32 i = any(4); h && i; --i) set_some(h);
    if (h) NtClose(h);
}
static void make_link(HANDLE k) {
    String name = some_name(), value = string(L"SymbolicLinkValue");
    Attributes a = {sizeof a, k, &name, 0x140};
    HANDLE h = 0;
    u32 how;
    if (NtCreateKey(&h, ALL, &a, 0, 0, 2, &how)) return;
    String to = string(places[any(2)]);
    if (any(5)) NtSetValueKey(h, &value, 0, 6, to.text, to.length);
    NtClose(h);
}
static void hives(void) {
    static const u16* const files[] = {L"\\??\\C:\\t\\one.dat", L"\\??\\C:\\t\\two.dat", L"\\??\\C:\\t\\three.dat"};
    static const u16* const same[] = {L"\\??\\c:\\T\\ONE.dat", L"\\??\\C:\\t\\Two.DAT", L"\\??\\C:\\t\\three.dat"};
    u32 n = any(3);
    String key = string(places[4 + any(3)]), file = string(any(2) ? files[n] : same[n]);
    Attributes a = {sizeof a, 0, &key, 0x40}, b = {sizeof b, 0, &file, 0x40};
    switch (any(5)) {
        case 0: case 1: NtUnloadKey(&a); break;
        case 2: if (!any(3)) DeleteFileW(files[n] + 4); break;  // a new one comes in its place, or none
        default: NtLoadKeyEx(&a, &b, 0, 0, 0, 0x2001f, 0, 0);
    }
}

static void change(void) {
    HANDLE k = some_key();
    static struct { u32 title, type, length; u16 name[260]; } value;
    u32 got;
    switch (k ? any(14) : 13) {
        case 0: case 1: case 2: make_some(k, 0); break;
        case 3: case 4: case 5: case 6: set_some(k); break;
        case 7: case 8:
            if (NtEnumerateValueKey(k, any(6), 0, &value, sizeof value, &got)) break;
            String name = {(u16)value.length, (u16)value.length, value.name};
            NtDeleteValueKey(k, &name);
            break;
        case 9: NtDeleteKey(k); break;
        case 10: name = some_name(); NtRenameKey(k, &name); break;
        case 11: { u32 n = any(3); NtSetSecurityObject(k, 4, descriptors[n]); break; }
        case 12: {
            if (any(3)) { make_link(k); break; }
            HANDLE t = 0;
            if (NtCreateRegistryTransaction(&t, 0x1F003F, 0, 0)) break;
            for (u32 i = 1 + any(4); i; --i) make_some(k, t);
            if (any(4)) NtCommitRegistryTransaction(t, 0);
            NtClose(t);
            break;
        }
        default: hives();
    }
    if (k) NtClose(k);
}

void start(void) {
    const u16* line = GetCommandLineW();
    u16 last = line[length(line) - 1];
    if (last == 'd') ExitProcess(0);  // a child: what matters is over
    seed = last * 7919;
    String name = string(places[1]);
    Attributes a = {sizeof a, 0, &name, 0x40};
    HANDLE h = 0;
    u32 how;
    u32 s = NtCreateKey(&h, ALL, &a, 0, 0, 0, &how);
    say("key: %x, %s\n", s, how == 1 ? "new" : "there");
    for (u32 i = 0; i < 6; ++i) {
        for (u32 k = 0; k < 400; ++k) change();
        if (i % 2) Sleep(2500);  // the index has all of it now; the other times the rest is from the journal
        static u16 child[] = L"C:\\t\\index.exe child";
        Startup si = {sizeof si};
        ProcessInfo pi = {0};
        if (!CreateProcessW(0, child, 0, 0, 0, 0, 0, L"C:\\", &si, &pi)) say("no child\n");
        for (u32 k = 0; k < 100; ++k) change();  // while it starts
        WaitForSingleObject(pi.process, 60000);
        CloseHandle(pi.process);
        CloseHandle(pi.thread);
    }
    ExitProcess(0);
}
