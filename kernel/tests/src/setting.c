// What can be set for a process, a thread, a key, and what then is there for who asks; and that a class the kernel
// does not implement is refused.
// link: kernelbase.dll ntdll.dll win32u.dll
#include "test.h"

typedef struct { u32 cb; void *r, *desktop, *title; u32 x[8]; u16 show, cb2; void* r2; HANDLE in, out, err; } STARTUP;
typedef struct { HANDLE process, thread; u32 pid, tid; } STARTED;

IMPORT u32 SetErrorMode(u32);
IMPORT u32 GetErrorMode(void);
IMPORT int SetThreadPriority(HANDLE, int);
IMPORT int GetThreadPriority(HANDLE);
IMPORT int SetPriorityClass(HANDLE, u32);
IMPORT u32 GetPriorityClass(HANDLE);
IMPORT int SetProcessMitigationPolicy(u32, void*, u64);
IMPORT int GetProcessMitigationPolicy(HANDLE, u32, void*, u64);
IMPORT i32 SetThreadDescription(HANDLE, const u16*);
IMPORT i32 GetThreadDescription(HANDLE, u16**);
IMPORT int ProcessIdToSessionId(u32, u32*);
IMPORT u32 GetCurrentProcessId(void);
IMPORT const u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int GetExitCodeProcess(HANDLE, u32*);
IMPORT int CloseHandle(HANDLE);
IMPORT i32 RegOpenKeyExW(HANDLE, const u16*, u32, u32, HANDLE*);
IMPORT i32 RegSetValueExW(HANDLE, const u16*, u32, u32, const void*, u32);
IMPORT i32 RegQueryValueExW(HANDLE, const u16*, u32*, u32*, void*, u32*);
IMPORT i32 RegDeleteValueW(HANDLE, const u16*);
IMPORT i32 NtQueryDefaultLocale(u32, u32*);
IMPORT i32 NtSetDefaultLocale(u32, u32);
IMPORT i32 NtSetDefaultUILanguage(u32);
IMPORT u32 NtGdiGetCertificateSize(void*, u32, u32*);
IMPORT u64 NtUserLockCursor(u64);
IMPORT i32 NtSetInformationProcess(HANDLE, u32, void*, u32);
IMPORT i32 NtQueryInformationProcess(HANDLE, u32, void*, u32, u32*);
IMPORT i32 NtSetInformationThread(HANDLE, u32, void*, u32);
IMPORT i32 NtQueryInformationThread(HANDLE, u32, void*, u32, u32*);
IMPORT i32 NtSetInformationToken(HANDLE, u32, void*, u32);
IMPORT i32 NtOpenProcessToken(HANDLE, u32, HANDLE*);
IMPORT i32 NtSetInformationKey(HANDLE, u32, void*, u32);
IMPORT i32 NtQueryKey(HANDLE, u32, void*, u32, u32*);
IMPORT i32 NtSetInformationVirtualMemory(HANDLE, u32, u64, void*, void*, u32);
IMPORT i32 NtSetSystemInformation(u32, void*, u32);

#define ME ((HANDLE)-1)
#define THREAD ((HANDLE)-2)

static int g_failed;
static void expect(const char* what, u32 got, u32 want) {
    if (got == want) return;
    ++g_failed;
    say("FAILED %s: %x, not %x\n", what, got, want);
}
// The error mode that a child starts with: it ends with it.
static u32 child_mode(u32 flags) {
    u16 self[260], line[300];
    STARTUP s = {sizeof s};
    STARTED p;
    int n = 0;
    u32 code = ~0u;
    GetModuleFileNameW(0, self, 260);
    for (const u16* c = self; *c; ++c) line[n++] = *c;
    for (const u16* c = L" ?"; *c; ++c) line[n++] = *c;
    line[n] = 0;
    if (!CreateProcessW(self, line, 0, 0, 0, flags, 0, 0, &s, &p)) return ~0u;
    WaitForSingleObject(p.process, 10000);
    GetExitCodeProcess(p.process, &code);
    CloseHandle(p.process);
    CloseHandle(p.thread);
    return code;
}

void start(void) {
    const u16* line = GetCommandLineW();
    u32 v, n;
    while (line[1]) ++line;
    if (*line == '?') ExitProcess(GetErrorMode());

    // The error mode
    expect("error mode at the start", GetErrorMode(), 0);
    expect("before", SetErrorMode(0x8001), 0);
    expect("error mode", GetErrorMode(), 0x8001);
    expect("a child's", child_mode(0), 0x8001);
    expect("a child's with the default one", child_mode(0x04000000), 0);
    say("error mode\n");

    // Priorities
    expect("priority", GetThreadPriority(THREAD), 0);
    SetThreadPriority(THREAD, 2);
    expect("raised", GetThreadPriority(THREAD), 2);
    NtQueryInformationThread(THREAD, 0x19, &v, 4, 0);
    expect("actual", v, 10);
    expect("class", GetPriorityClass(ME), 0x20);
    SetPriorityClass(ME, 0x4000);
    expect("below normal", GetPriorityClass(ME), 0x4000);
    NtQueryInformationThread(THREAD, 0x19, &v, 4, 0);
    expect("actual then", v, 8);
    v = 1;
    expect("pages", NtSetInformationThread(THREAD, 0x18, &v, 4), 0);
    NtQueryInformationThread(THREAD, 0x18, &v, 4, 0);
    expect("page priority", v, 1);
    v = 9;
    expect("no such page priority", NtSetInformationThread(THREAD, 0x18, &v, 4), 0xC000000D);
    // Those of the process for its files and pages: the resource manager sets them for what runs in the background.
    for (u32 cls = 0x21; cls <= 0x27; cls += 6) {
        const u32 usual = cls == 0x21 ? 2 : 5;
        expect("the usual one", NtQueryInformationProcess(ME, cls, &v, 4, 0) ? ~0u : v, usual);
        v = 1;
        expect("a low one", NtSetInformationProcess(ME, cls, &v, 4), 0);
        v = 6;
        expect("no such one", NtSetInformationProcess(ME, cls, &v, 4), 0xC000000D);
        expect("not four bytes", NtSetInformationProcess(ME, cls, &v, 2), 0xC0000004);
        expect("the low one", NtQueryInformationProcess(ME, cls, &v, 4, 0) ? ~0u : v, 1);
        v = usual;
        NtSetInformationProcess(ME, cls, &v, 4);
    }
    say("priorities\n");

    // What else is kept
    u16* name = 0;
    SetThreadDescription(THREAD, L"the first");
    GetThreadDescription(THREAD, &name);
    expect("name", name && name[0] == 't' && name[8] == 't' && !name[9], 1);
    v = 1;
    expect("policy", SetProcessMitigationPolicy(6 /* extension points */, &v, 4), 1);
    v = 0;
    GetProcessMitigationPolicy(ME, 6, &v, 4);
    expect("policy then", v, 1);
    expect("its session", ProcessIdToSessionId(GetCurrentProcessId(), &v) ? v : ~0u, *(u32*)0x7FFE02D8ull /* the one of the screen */);
    expect("a phone, with one user", *(u32*)0x7FFE02D0ull, 0x10110);  // SuiteMask
    HANDLE key = 0;
    RegOpenKeyExW((HANDLE)(u64)0x80000002, L"SOFTWARE", 0, 0x20119 /* read, 64 bits */, &key);
    NtQueryKey(key, 7, &v, 4, &n);
    say("name, policy, session; tags of a key %x\n", v);

    // The region and the language: kept in the user's settings, and there for everybody who asks
    u32 mine = 0, systems = 0;
    u16 text[16] = {0};
    NtQueryDefaultLocale(1, &mine);
    NtQueryDefaultLocale(0, &systems);
    expect("the user's locale", NtSetDefaultLocale(1, 0x804), 0);
    NtQueryDefaultLocale(1, &v);
    expect("the user's locale then", v, 0x804);
    NtQueryDefaultLocale(0, &v);
    expect("the system's stays", v, systems);
    RegOpenKeyExW((HANDLE)(u64)0x80000001, L"Control Panel\\International", 0, 0x20119, &key);
    n = sizeof text;
    expect("in the registry", RegQueryValueExW(key, L"Locale", 0, 0, text, &n), 0);
    expect("in the registry then", n == 18 && text[4] == '0' && text[5] == '8' && text[7] == '4', 1);
    NtSetDefaultLocale(1, mine);
    expect("the system's locale 0", NtSetDefaultLocale(0, 0), 0xC000000D);
    expect("the desktop's key", RegOpenKeyExW((HANDLE)(u64)0x80000001, L"Control Panel\\Desktop", 0, 0xF003F, &key), 0);
    expect("a language for later", RegSetValueExW(key, L"PreferredUILanguagesPending", 0, 7, L"de-DE\0", 14), 0);
    expect("now", NtSetDefaultUILanguage(0), 0);
    n = sizeof text;
    expect("the language", RegQueryValueExW(key, L"PreferredUILanguages", 0, 0, text, &n), 0);
    expect("the language then", n == 14 && text[0] == 'd' && text[3] == 'D', 1);
    expect("nothing for later", RegQueryValueExW(key, L"PreferredUILanguagesPending", 0, 0, text, &n), 2);
    RegDeleteValueW(key, L"PreferredUILanguages");
    say("locale and language\n");

    // What is not implemented, or of the wrong size
    struct { u64 a[8]; } b = {{0}};
    HANDLE token = 0;
    NtOpenProcessToken(ME, 0xF01FF, &token);
    expect("process class 3", NtSetInformationProcess(ME, 3, &b, 8), 0xC0000003);
    expect("process class 60", NtSetInformationProcess(ME, 0x60, &b, 8), 0xC0000003);
    expect("process class c", NtSetInformationProcess(ME, 0xC, &b, 8), 0xC0000004);
    expect("no process", NtSetInformationProcess((HANDLE)(u64)0x7F0, 0xC, &b, 4), 0xC0000008);
    v = 0;
    expect("no exception for a bad handle", NtSetInformationProcess(ME, 0x47, &v, 4), 0);
    v = 1;
    expect("an exception for a bad handle", NtSetInformationProcess(ME, 0x47, &v, 4), 0xC0000003);
    expect("thread class 6", NtSetInformationThread(THREAD, 6, &b, 8), 0xC0000003);
    expect("thread class 3", NtSetInformationThread(THREAD, 3, &b, 8), 0xC0000004);
    expect("no thread", NtSetInformationThread((HANDLE)(u64)0x7F0, 3, &b, 4), 0xC0000008);
    b.a[0] = (u64)token;
    expect("impersonation with a primary token", NtSetInformationThread(THREAD, 5, &b, 8), 0xC00000A8);
    expect("token class 1", NtSetInformationToken(token, 1, &b, 8), 0xC0000003);
    expect("key class 4", NtSetInformationKey(key, 4, &b, 4), 0xC0000003);
    expect("memory class 9", NtSetInformationVirtualMemory(ME, 9, 0, 0, &b, 4), 0xC0000003);
    expect("system class 1", NtSetSystemInformation(1, &b, 8), 0xC0000003);
    say("refused\n");
    // Services of win32k that are not implemented: an NTSTATUS, and a BOOL with its error. Once they are, take others.
    expect("a service with a status", NtGdiGetCertificateSize(0, 0, &v), 0xC0000002);
    expect("a service with a BOOL", NtUserLockCursor(0), 0);
    expect("its error", GetLastError(), 120);
    say("refused by win32k\n");
    say(g_failed ? "%u failed\n" : "all right\n", g_failed);
    ExitProcess(g_failed);
}
