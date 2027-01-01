// A full disk: what does not fit is refused, and so that nobody counts on it. A program that made a file longer has the
// room for it. A change of the registry that could not be kept is not made; the ones before it are all there after a start.
// link: ntdll.dll kernelbase.dll
#include "test.h"

typedef struct { u16 length, size; const u16* text; } String;
typedef struct { u32 size; HANDLE root; const String* name; u32 attributes; void *sd, *qos; } Attributes;
typedef struct { u32 cb; void *r, *desktop, *title; u32 x[8]; u16 show, cb2; void* r2; HANDLE in, out, err; } STARTUP;
typedef struct { HANDLE process, thread; u32 pid, tid; } STARTED;
typedef struct { i64 allocated, size; u32 links; u8 deleted, directory; } Standard;
IMPORT u32 NtOpenKey(HANDLE*, u32, Attributes*);
IMPORT u32 NtCreateKey(HANDLE*, u32, Attributes*, u32, const String*, u32, u32*);
IMPORT u32 NtOpenKeyTransacted(HANDLE*, u32, Attributes*, HANDLE);
IMPORT u32 NtDeleteKey(HANDLE);
IMPORT u32 NtSetValueKey(HANDLE, const String*, u32, u32, const void*, u32);
IMPORT u32 NtQueryValueKey(HANDLE, const String*, u32, void*, u32, u32*);
IMPORT u32 NtCreateRegistryTransaction(HANDLE*, u32, Attributes*, u32);
IMPORT u32 NtCommitRegistryTransaction(HANDLE, u32);
IMPORT u32 NtSetInformationFile(HANDLE, void*, const void*, u32, u32);
IMPORT u32 NtQueryInformationFile(HANDLE, void*, void*, u32, u32);
IMPORT u32 NtFsControlFile(HANDLE, HANDLE, void*, void*, void*, u32, void*, u32, void*, u32);
IMPORT u32 RtlNtStatusToDosError(u32);
IMPORT u32 NtClose(HANDLE);
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT HANDLE CreateFileMappingW(HANDLE, void*, u32, u32, u32, const u16*);
IMPORT void* MapViewOfFile(HANDLE, u32, u32, u32, u64);
IMPORT int UnmapViewOfFile(const void*);
IMPORT const u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);

#define KEY L"\\Registry\\Machine\\SOFTWARE\\Test-Full"
#define MB (1ll << 20)
enum { BIG = 256 << 10 };
static u8 g_data[BIG], g_back[BIG + 16];

static String string(const u16* s) { u16 n = 0; while (s[n]) ++n; String r = {(u16)(2 * n), (u16)(2 * n + 2), s}; return r; }
static HANDLE key(const u16* name, int make, HANDLE transaction) {
    String s = string(name);
    Attributes a = {sizeof a, 0, &s, 0x40};
    HANDLE h = 0;
    u32 how, r = make ? NtCreateKey(&h, 0x2000000, &a, 0, 0, 0, &how) : transaction ? NtOpenKeyTransacted(&h, 0x2000000, &a, transaction) : NtOpenKey(&h, 0x2000000, &a);
    if (r) say("the key: %x\n", r);
    return h;
}
static u32 set(HANDLE k, const u16* name, u32 n, u32 size) {
    String s = string(name);
    *(u32*)g_data = n;
    return NtSetValueKey(k, &s, 0, 3, g_data, size);
}
static u32 get(HANDLE k, const u16* name) {  // {index, type, size, data}
    String s = string(name);
    u32 size, r = NtQueryValueKey(k, &s, 2, g_back, sizeof g_back, &size);
    return r ? r : ((u32*)g_back)[3];
}
static u32 resize(HANDLE f, i64 size) { u64 iosb[2]; return NtSetInformationFile(f, iosb, &size, 8, 20); }
static Standard look(HANDLE f) { u64 iosb[2]; Standard s = {0}; NtQueryInformationFile(f, iosb, &s, sizeof s, 5); return s; }

static void files(void) {
    HANDLE f = CreateFileW(L"C:\\t\\full.tmp", 0xC0010000, 0, 0, 2, 0x4000000, 0);  // gone with its handle
    say("longer: %x, ", resize(f, 8 * MB));
    Standard s = look(f);
    u64 iosb[2];
    // What a sparse file has is what the disk has given it: none of this was ever written.
    say("size %d MB, sparse: %x, ", (u32)(s.size / MB), NtFsControlFile(f, 0, 0, 0, iosb, 0x900C4, 0, 0, 0, 0));
    say("has its room: %d, ", look(f).allocated >= s.size);
    u8 no = 0;
    say("no longer sparse: %x\n", NtFsControlFile(f, 0, 0, 0, iosb, 0x900C4, &no, 1, 0, 0));
    u32 r = resize(f, 1ll << 42);
    s = look(f);
    say("more than there is: %x (error %d), size %d MB\n", r, RtlNtStatusToDosError(r), (u32)(s.size / MB));
    HANDLE section = CreateFileMappingW(f, 0, 4, 0x400, 0, 0);
    say("a section of it: %d, error %d\n", section != 0, section ? 0 : GetLastError());
    section = CreateFileMappingW(f, 0, 4, 0, 16 * MB, 0);
    u8* view = MapViewOfFile(section, 2, 0, 0, 0);
    s = look(f);
    say("a section makes it longer: size %d MB\n", (u32)(s.size / MB));
    view[16 * MB - 1] = 1;
    NtClose(section);
    say("shorter, with a view: %x\n", resize(f, MB));
    UnmapViewOfFile(view);
    say("without: %x\n", resize(f, MB));
    say("sparse: %x, ", NtFsControlFile(f, 0, 0, 0, iosb, 0x900C4, 0, 0, 0, 0));
    r = resize(f, 1ll << 40);
    s = look(f);
    say("longer: %x, size %d MB, has its room: %d\n", r, (u32)(s.size / MB), s.allocated >= s.size);
    NtClose(f);
}

static void outside(void) {
    u16 self[260], line[] = L"full ?";
    STARTUP s = {sizeof s};
    STARTED p;
    GetModuleFileNameW(0, self, 260);
    if (!CreateProcessW(self, line, 0, 0, 1, 0, 0, 0, &s, &p)) say("no process\n");
    else WaitForSingleObject(p.process, 10000);
}

void start(void) {
    const u16* line = GetCommandLineW();
    while (line[1]) ++line;
    if (*line == '?') {  // another process: are they the same?
        HANDLE k = key(KEY, 0, 0);
        u32 last = get(k, L"last"), big = get(k, L"big");
        say("  outside: the last one is there: %d, small %x\n", last == big, get(k, L"small"));
        ExitProcess(0);
    }
    if (*line == 'r') {  // after a start, with room again
        HANDLE k = key(KEY, 0, 0);
        u32 last = get(k, L"last"), big = get(k, L"big");
        say("after a start: the last one is there: %d, small %x\n", last == big, get(k, L"small"));
        say("written: %x\n", set(k, L"small", 2, 4));
        say("cleared: %x\n", NtDeleteKey(k));
        ExitProcess(0);
    }
    files();

    HANDLE k = key(KEY, 1, 0), t;
    u32 n = 0, r = 0;
    set(k, L"small", 1, 4);
    while (n < 1000 && !(r = set(k, L"big", n + 1, BIG)) && !(r = set(k, L"last", n + 1, 4))) ++n;
    if (get(k, L"big") != n || n < 50) say("%d written, but the last one is %d\n", n, get(k, L"big"));
    say("the registry's journal is full: %x (error %d)\n", r, RtlNtStatusToDosError(r));
    for (u32 i = 0; i < 20000 && !(r = set(k, L"other", i, 4)); ++i) {}  // another value each time: the same is not written
    say("small ones too: %x\n", r);
    say("in a transaction: %x, ", NtCreateRegistryTransaction(&t, 0x1F003F, 0, 0));
    HANDLE in = key(KEY, 0, t);
    r = set(in, L"small", 7, 4);
    say("%x, committed: %x\n", r, NtCommitRegistryTransaction(t, 0));
    say("here: small %x\n", get(k, L"small"));
    outside();
    ExitProcess(0);
}
