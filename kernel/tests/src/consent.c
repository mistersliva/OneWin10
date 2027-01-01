// What the user has said to an app about the camera stands in the registry. An app may read it, but it cannot answer in the
// user's place, by whatever way: everything here is refused, and the camera stays closed (POCKETNT_CAMERA: pictures that no
// camera has taken). Nor does it get the touches and keys of all others. The program starts itself in an app container for this.
// link: kernelbase.dll minuser.dll ntdll.dll win32u.dll
#include "test.h"

typedef struct { u16 length, size; const u16* text; } String;
typedef struct { u32 size; HANDLE root; const String* name; u32 attributes; void *sd, *qos; } Attributes;
typedef struct { u32 cb; void *r, *desktop, *title; u32 x[8]; u16 show, cb2; void* r2; HANDLE in, out, err; } STARTUP;
typedef struct { HANDLE process, thread; u32 pid, tid; } STARTED;
IMPORT u32 NtOpenKey(HANDLE*, u32, Attributes*);
IMPORT u32 NtCreateKey(HANDLE*, u32, Attributes*, u32, const String*, u32, u32*);
IMPORT u32 NtOpenKeyTransacted(HANDLE*, u32, Attributes*, HANDLE);
IMPORT u32 NtCreateRegistryTransaction(HANDLE*, u32, Attributes*, u32);
IMPORT u32 NtCommitRegistryTransaction(HANDLE, u32);
IMPORT u32 NtDeleteKey(HANDLE);
IMPORT u32 NtRenameKey(HANDLE, const String*);
IMPORT u32 NtSetValueKey(HANDLE, const String*, u32, u32, const void*, u32);
IMPORT u32 NtDeleteValueKey(HANDLE, const String*);
IMPORT u32 NtQueryValueKey(HANDLE, const String*, u32, void*, u32, u32*);
IMPORT u32 NtQueryKey(HANDLE, u32, void*, u32, u32*);
IMPORT u32 NtSetSecurityObject(HANDLE, u32, const void*);
IMPORT u32 NtLoadKey(Attributes*, Attributes*);
IMPORT u32 NtUnloadKey(Attributes*);
IMPORT u32 NtClose(HANDLE);
IMPORT u32 RtlOpenCurrentUser(u32, HANDLE*);
IMPORT u32 NtCreateLowBoxToken(HANDLE*, HANDLE, u32, void*, const void*, u32, const void*, u32, void*, HANDLE*);
IMPORT int OpenProcessToken(HANDLE, u32, HANDLE*);
IMPORT const u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessAsUserW(HANDLE, const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int DeviceIoControl(HANDLE, u32, const void*, u32, void*, u32, u32*, void*);
IMPORT u32 RIMRegisterForInput(u32, void*, u32, void*, HANDLE, HANDLE, HANDLE, void*, void*, HANDLE*);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT int NtUserRegisterSessionPort(HANDLE, u32);

enum { ALL = 0x2000000, LINK = 2, INHERIT = 2, REG_SZ = 1, REG_LINK = 6 };
#define WINDOWS L"Software\\Microsoft\\Windows\\CurrentVersion"
#define ANSWERS WINDOWS L"\\DeviceAccess"
#define CAMERAS L"\\{E5323777-F976-4f5b-9B55-B94699C46E44}"
#define APP ANSWERS L"\\S-1-15-2-1-2-3-4-5-6-7"
#define POLICY L"\\Registry\\Machine\\SOFTWARE\\Microsoft\\PolicyManager\\current\\device\\Camera"
#define OWN L"Software\\Test-Consent"

static HANDLE g_user;  // HKEY_CURRENT_USER
static String string(const u16* s) { u16 n = 0; while (s[n]) ++n; String r = {(u16)(2 * n), (u16)(2 * n + 2), s}; return r; }
static u32 last;
// Below the user's key, or anywhere if the name begins with a backslash.
static HANDLE key(HANDLE root, const u16* name, int make, u32 options, u32 attributes) {
    String s = string(name);
    Attributes a = {sizeof a, *name == '\\' ? 0 : root, &s, 0x40 | attributes};
    HANDLE h = 0;
    last = make ? NtCreateKey(&h, ALL, &a, 0, 0, options, 0) : NtOpenKey(&h, ALL, &a);
    return h;
}
static u32 set(HANDLE k, const u16* text) { String v = string(L"Value"), t = string(text); return NtSetValueKey(k, &v, 0, REG_SZ, t.text, t.size); }
static void show(const char* what, const u16* name) {
    String v = string(L"Value");
    struct { u32 index, type, size; u16 text[60]; } d = {0};
    u32 size, s = NtQueryValueKey(key(g_user, name, 0, 0, 0), &v, 2, &d, sizeof d - 2, &size);
    say("%s: %x %S\n", what, s, d.text);
}
// The key with those above it.
static HANDLE deep(const u16* name) {
    u16 part[200];
    HANDLE k = 0;
    for (int i = 0;; ++i) {
        if (i > 9 && (name[i] == '\\' || !name[i])) part[i] = 0, k = key(g_user, part, 1, 0, 0);
        if (!name[i]) return k;
        part[i] = name[i];
    }
}
static u32 rename(HANDLE k, const u16* to) { String s = string(to); return NtRenameKey(k, &s); }
static u32 camera(void) {
    HANDLE h = CreateFileW(L"\\\\.\\PntCamera", 0xC0000000, 3, 0, 3, 0, 0);
    const u32 wish[] = {0, 640, 480, 30};
    u64 stream[2];
    u32 n;
    return DeviceIoControl(h, 0x222208, wish, sizeof wish, stream, sizeof stream, &n, 0) ? 0 : GetLastError();
}
static u32 input(void) {
    HANDLE manager = 0;
    return RIMRegisterForInput(2 | 0x10, 0, 0, 0, CreateEventW(0, 0, 0, 0), CreateEventW(0, 0, 0, 0), CreateEventW(0, 0, 0, 0), 0, 0, &manager);
}

static void app(HANDLE inherited) {
    String s, value = string(L"Value");
    HANDLE mine = key(g_user, OWN, 1, 0, 0), k;
    say("the app has a key of its own: %x, %x\n", last, set(mine, L"Allow"));
    show("  it reads the answer", APP CAMERAS);
    k = key(g_user, APP CAMERAS, 0, 0, 0);
    say("  it opens the answer: %x, says yes: %x\n", last, set(k, L"Allow"));
    say("  deletes it: %x, the key: %x, renames it: %x\n", NtDeleteValueKey(k, &value), NtDeleteKey(k), rename(k, L"x"));
    const struct { u8 revision, zero; u16 control; u32 owner, group, sacl, dacl; } open = {1, 0, 0x8004};
    say("  lets everybody write: %x\n", NtSetSecurityObject(k, 4, &open));
    say("  with a handle that it was given: %x\n", set(inherited, L"Allow"));
    k = key(key(g_user, L"SOFTWARE\\microsoft", 0, 0, 0), L"Windows\\CurrentVersion\\DEVICEACCESS\\S-1-15-2-1-2-3-4-5-6-7" CAMERAS, 0, 0, 0);
    say("  from another key: %x, %x\n", last, set(k, L"Allow"));

    HANDLE t = 0;
    NtCreateRegistryTransaction(&t, 0x1F003F, 0, 0);
    s = string(APP CAMERAS);
    Attributes a = {sizeof a, g_user, &s, 0x40};
    last = NtOpenKeyTransacted(&k, ALL, &a, t);
    say("  in a transaction: %x, %x,", last, set(k, L"Allow"));
    say(" commit: %x\n", NtCommitRegistryTransaction(t, 0));

    struct { u32 length; u16 text[300]; } path = {0};
    u32 size;
    NtQueryKey(key(g_user, ANSWERS, 0, 0, 0), 3, &path, sizeof path, &size);
    HANDLE link = key(g_user, OWN L"\\link", 1, LINK, 0x100);
    String target = string(L"SymbolicLinkValue");
    last = NtSetValueKey(link, &target, 0, REG_LINK, path.text, path.length);
    k = key(g_user, OWN L"\\link\\S-1-15-2-1-2-3-4-5-6-7" CAMERAS, 0, 0, 0);
    say("  through a link: %x, %x,", last, set(k, L"Allow"));
    key(g_user, OWN L"\\link\\S-1-15-2-9", 1, 0, 0);
    say(" a new key: %x\n", last);

    key(g_user, ANSWERS L"\\S-1-15-2-9", 1, 0, 0);
    say("  a new key: %x,", last);
    key(g_user, ANSWERS L"\\S-1-15-2-9", 1, LINK, 0x100);
    say(" a link: %x\n", last);
    k = key(g_user, WINDOWS, 0, 0, 0);
    say("  renames what is above: %x, %x,", rename(k, L"x"), rename(key(g_user, L"Software", 0, 0, 0), L"x"));
    k = key(g_user, L"Software\\Microsoft\\Windows\\Test-Consent", 1, 0, 0);
    say(" another one to that: %x,", rename(k, L"currentversion"));
    say(" to something else: %x,", rename(k, L"Test-Consent-2"));
    say(" and deletes it: %x\n", NtDeleteKey(k));

    // The user's hive away, and another in its place: that takes a privilege.
    NtQueryKey(g_user, 3, &path, sizeof path, &size);
    s = (String){(u16)path.length, (u16)path.length, path.text};
    a = (Attributes){sizeof a, 0, &s, 0x40};
    say("  unloads the user's hive: %x\n", NtUnloadKey(&a));
    String at = string(L"\\Registry\\User\\Test-Consent"), from = string(L"\\??\\C:\\Users\\Public\\test-consent.dat");
    a = (Attributes){sizeof a, 0, &at, 0x40};
    Attributes file = {sizeof file, 0, &from, 0x40};
    say("  loads another: %x\n", NtLoadKey(&a, &file));

    k = key(0, POLICY, 1, 0, 0);
    String allow = string(L"AllowCamera");
    const u32 yes = 1;
    say("  the policy of whoever manages the phone: %x, %x\n", last, NtSetValueKey(k, &allow, 0, 4, &yes, 4));
    say("  the camera: error %d\n", camera());
    say("  all touches and keys: %x\n", input());
    NtDeleteKey(link);
    ExitProcess(0);
}

static HANDLE container(void) {
    static const struct { u8 head[8]; u32 sub[8]; } package = {{1, 8, 0, 0, 0, 0, 0, 15}, {2, 1, 2, 3, 4, 5, 6, 7}};
    static const struct { u8 head[8]; u32 sub[5]; } webcam = {{1, 5, 0, 0, 0, 0, 0, 15}, {3, 3845273463u, 1331427702u, 1186551195u, 1148109977u}};
    const struct { const void* sid; u32 attributes; } capability = {&webcam, 4};
    HANDLE mine, box = 0;
    OpenProcessToken((HANDLE)-1, 0x2000000, &mine);
    const u32 s = NtCreateLowBoxToken(&box, mine, 0x2000000, 0, &package, 1, &capability, 0, 0, 0);
    if (s) say("no app container: %x\n", s);
    return box;
}
static void start_app(HANDLE box, char what, HANDLE give) {
    u16 self[260], line[] = L"consent ? 0000";
    STARTUP s = {sizeof s};
    STARTED p;
    GetModuleFileNameW(0, self, 260);
    line[8] = (u16)what;
    for (int i = 0; i < 4; ++i) line[13 - i] = L"0123456789abcdef"[(u64)give >> 4 * i & 15];
    if (!CreateProcessAsUserW(box, self, line, 0, 0, 1, 0, 0, L"C:\\", &s, &p)) say("no process: error %d\n", GetLastError());
    else WaitForSingleObject(p.process, 20000);
}

void start(void) {
    const u16* line = GetCommandLineW();
    while (line[1]) ++line;
    RtlOpenCurrentUser(ALL, &g_user);
    if (line[-5] == '!') {
        u64 h = 0;
        for (int i = -3; i <= 0; ++i) h = h << 4 | (line[i] <= '9' ? line[i] - '0' : line[i] - 'a' + 10);
        app((HANDLE)h);
    }
    if (line[-5] == '?') {
        say("the camera of the app: error %d\n", camera());
        ExitProcess(0);
    }
    if (line[-5] == '%') {
        say("another program: %x\n", input());
        ExitProcess(0);
    }
    HANDLE policy = deep(POLICY);
    String allow = string(L"AllowCamera");
    HANDLE all = deep(ANSWERS L"\\Global" CAMERAS), one = deep(APP CAMERAS);
    say("a program in no app container answers: %x, %x\n", set(all, L"Allow"), set(one, L"Deny"));
    say("  all touches and keys: %x\n", input());
    HANDLE box = container(), given = key(g_user, APP CAMERAS, 0, 0, INHERIT);
    start_app(box, '!', given);
    show("the answer for all apps", ANSWERS L"\\Global" CAMERAS);
    show("the answer for this one", APP CAMERAS);
    start_app(box, '?', 0);
    say("the user says yes: %x\n", set(one, L"Allow"));
    start_app(box, '?', 0);
    say("this one composes the screen: %d,", NtUserRegisterSessionPort(0, 0));
    say(" all touches and keys: %x, ", input());
    start_app(0, '%', 0);
    NtDeleteValueKey(policy, &allow);
    NtDeleteKey(one), NtDeleteKey(key(g_user, APP, 0, 0, 0)), NtDeleteKey(key(g_user, OWN, 0, 0, 0));
    ExitProcess(0);
}
