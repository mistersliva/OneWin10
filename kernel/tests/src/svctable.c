// Waits until the services have settled, and prints how each is: those that run, those that start with the system
// but do not run, and the others.
//   svctable.exe [SECONDS [SERVICE]]   how long to wait at most (60), and which service must run before that is so
// link: kernelbase.dll sechost.dll ntdll.dll
#include "test.h"
IMPORT HANDLE OpenSCManagerW(const u16*, const u16*, u32);
IMPORT HANDLE OpenServiceW(HANDLE, const u16*, u32);
IMPORT int CloseServiceHandle(HANDLE);
IMPORT int EnumServicesStatusExW(HANDLE, u32, u32, u32, u8*, u32, u32*, u32*, u32*, const u16*);
IMPORT int QueryServiceConfigW(HANDLE, void*, u32, u32*);
IMPORT HANDLE OpenEventW(u32, int, const u16*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int CloseHandle(HANDLE);
IMPORT void Sleep(u32);
IMPORT const u16* GetCommandLineW(void);
IMPORT i32 NtQueryWnfStateData(const u64*, const void*, const void*, u32*, void*, u32*);

typedef struct { u32 type, state, controls, win32_exit, own_exit, checkpoint, hint, pid, flags; } Status;
typedef struct { const u16 *name, *display; Status s; } Entry;
typedef struct { u32 type, start, error; const u16 *path, *group; u32 tag; const u16 *depend, *account, *display; } Config;

static u8 list[256 * 1024];
static u8 config[8192];

static int is_set(const u16* event) {
    HANDLE h = OpenEventW(0x100000, 0, event);
    if (!h) return 0;
    int set = WaitForSingleObject(h, 0) == 0;
    CloseHandle(h);
    return set;
}

static int same(const u16* a, const u16* b) {
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}

#define PROVISIONED 0x0c900b29a3bc0875  // WNF_DEVM_PROVISIONING_COMPLETE
static int published(u64 name) {
    u32 stamp = 0, size = 16, data[4];
    return NtQueryWnfStateData(&name, 0, 0, &stamp, data, &size) == 0 && stamp;
}

static void state(const char* what, u64 name) {
    u32 stamp = 0, size = 16, data[4] = {0};
    i32 s = NtQueryWnfStateData(&name, 0, 0, &stamp, data, &size);
    say("%s: ", what);
    if (s || !stamp) say("not published\n");
    else say("%x\n", data[0]);
}

static void column(const u16* s, int width) {
    say("%S", s);
    for (; s && *s; ++s) --width;
    for (; width > 0; --width) say(" ");
}

// The group of services that a process holds: what follows "-k".
static const u16* group(const u16* path) {
    const u16* last = path;
    for (const u16* p = path; *p; ++p) {
        if (*p == '\\') last = p + 1;
        if (p[0] == '-' && p[1] == 'k' && p[2] == ' ') return p + 3;
    }
    return last;
}

void start(void) {
    u32 seconds = 0;
    const u16* line = GetCommandLineW();
    while (*line && *line != ' ') ++line;
    while (*line == ' ') ++line;
    for (; *line >= '0' && *line <= '9'; ++line) seconds = seconds * 10 + (*line - '0');
    while (*line == ' ') ++line;
    const u16* const last = line;  // of the services that are to come
    if (!seconds) seconds = 60;

    HANDLE scm = 0;
    const u32 begin = GetTickCount();
    u32 changed = begin, sum = 0, count = 0, ready = 0;
    // Settled: nothing is on its way, all automatic services had their turn, the phone is provisioned (which goes on
    // for a while without any service changing), and nothing happened for 5 seconds.
    while (GetTickCount() - begin < seconds * 1000) {
        Sleep(250);
        if (!scm && !(scm = OpenSCManagerW(0, 0, 4))) continue;
        u32 need, resume = 0, now = 0, pending = *last != 0;
        if (!EnumServicesStatusExW(scm, 0, 0x30, 3, list, sizeof list, &need, &count, &resume, 0)) continue;
        const Entry* e = (const Entry*)list;
        for (u32 i = 0; i < count; ++i) {
            now = now * 31 + e[i].s.state * 7 + e[i].s.pid;
            pending += e[i].s.state != 1 && e[i].s.state != 4 && e[i].s.state != 7;
            pending -= *last && e[i].s.state == 4 && same(e[i].name, last);
        }
        if (now != sum || pending || !published(PROVISIONED)) sum = now, changed = GetTickCount();
        const int all = is_set(L"Global\\SC_AutoStartComplete");
        if (all && !ready) ready = GetTickCount() - begin;
        if (all && GetTickCount() - changed > 5000) break;
    }
    if (!scm) {
        say("no service manager: error %d\n", GetLastError());
        ExitProcess(1);
    }
    static const char* const kStart[] = {"boot", "system", "auto", "demand", "disabled"};
    static const char* const kState[] = {"?", "STOPPED", "starting", "stopping", "RUNNING", "continuing", "pausing", "paused"};
    static const char* const kPart[] = {"running", "automatic services that do not run", "the others"};
    u32 running = 0, failed = 0;
    for (int pass = 0; pass < 3; ++pass) {
        say("--- %s\n", kPart[pass]);
        const Entry* e = (const Entry*)list;
        for (u32 i = 0; i < count; ++i) {
            u32 need;
            HANDLE h = OpenServiceW(scm, e[i].name, 1);
            Config* c = (Config*)config;
            const int known = h && QueryServiceConfigW(h, c, sizeof config, &need);
            if (h) CloseServiceHandle(h);
            const int runs = e[i].s.state != 1;
            if (pass != (runs ? 0 : known && c->start == 2 ? 1 : 2)) continue;
            running += runs, failed += pass == 1;
            column(e[i].name, 26);
            say("%s\t", kState[e[i].s.state & 7]);
            if (known) say("%s\t", kStart[c->start < 5 ? c->start : 3]);
            if (runs) say("%d\t", e[i].s.pid);
            else if (e[i].s.win32_exit == 1066) say("own error %x\t", e[i].s.own_exit);
            else say(e[i].s.win32_exit > 65535 ? "%x\t" : "%d\t", e[i].s.win32_exit);
            if (known) say("%S\t%S", group(c->path), c->account);
            say("\n");
        }
    }
    say("--- %d running, %d automatic ones not\n", running, failed);
    say("Global\\LSA_SUBSYSTEM_INITIALIZED: %s\n", is_set(L"Global\\LSA_SUBSYSTEM_INITIALIZED") ? "set" : "not set");
    say("Global\\SC_AutoStartPhase1Done: %s\n", is_set(L"Global\\SC_AutoStartPhase1Done") ? "set" : "not set");
    say("Global\\SC_AutoStartComplete: %s\n", ready ? "set" : "not set");
    state("WNF_OS_CRITICAL_BOOT_SERVICES_READY", 0x41c61d22a3bc5075);
    state("WNF_UMGR_SIHOST_READY", 0x13810338a3bc0835);
    state("WNF_DEVM_PROVISIONING_COMPLETE", PROVISIONED);
    say("NavigationServer Started: %s\n", is_set(L"NavigationServer Started") ? "set" : "not set");  // by sihost
    say("automatic services done after %d s, settled after %d s\n", ready / 1000, (GetTickCount() - begin) / 1000);
    ExitProcess(ready ? 0 : 1);
}
