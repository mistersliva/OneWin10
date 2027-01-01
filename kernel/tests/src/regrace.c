// The registry, changed by four processes at the same time: the same values are set, the same keys made and deleted. In
// the end all of them have to see the same. Each process has the registry in its own memory; the journal keeps them equal.
// link: ntdll.dll kernelbase.dll
#include "test.h"

typedef struct { u16 length, size; const u16* text; } String;
typedef struct { u32 size; HANDLE root; const String* name; u32 attributes; void *sd, *qos; } Attributes;
typedef struct { u32 size; u16 *reserved, *desktop, *title; u32 x[8]; u16 show, cb; void* r2; HANDLE in, out, err; } Startup;
typedef struct { HANDLE process, thread; u32 pid, tid; } ProcessInfo;
IMPORT u32 NtCreateKey(HANDLE*, u32, Attributes*, u32, const String*, u32, u32*);
IMPORT u32 NtOpenKey(HANDLE*, u32, Attributes*);
IMPORT u32 NtDeleteKey(HANDLE);
IMPORT u32 NtSetValueKey(HANDLE, const String*, u32, u32, const void*, u32);
IMPORT u32 NtQueryValueKey(HANDLE, const String*, u32, void*, u32, u32*);
IMPORT u32 NtClose(HANDLE);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT HANDLE CreateSemaphoreW(void*, i32, i32, const u16*);
IMPORT int ReleaseSemaphore(HANDLE, i32, i32*);
IMPORT int SetEvent(HANDLE);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, Startup*, ProcessInfo*);
IMPORT int GetExitCodeProcess(HANDLE, u32*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT u16* GetCommandLineW(void);

#define ALL 0x2000000
#define COUNT 4
#define KEYS 8
#define ROUNDS 3000
static String string(const u16* s) { u16 n = 0; while (s[n]) ++n; String r = {(u16)(2 * n), (u16)(2 * n + 2), s}; return r; }

static HANDLE key(HANDLE root, const u16* name, int make) {
    String s = string(name);
    Attributes a = {sizeof a, root, &s, 0x40};
    HANDLE h = 0;
    u32 none, r = make ? NtCreateKey(&h, ALL, &a, 0, 0, 0, &none) : NtOpenKey(&h, ALL, &a);
    return r ? 0 : h;
}

void start(void) {
    const u16* line = GetCommandLineW();
    while (line[1]) ++line;
    HANDLE ready = CreateSemaphoreW(0, 0, COUNT, L"regrace-ready"), go = CreateEventW(0, 1, 0, L"regrace-go");
    HANDLE done = CreateSemaphoreW(0, 0, COUNT, L"regrace-done"), look = CreateEventW(0, 1, 0, L"regrace-look");
    HANDLE root = key(0, L"\\REGISTRY\\MACHINE\\SOFTWARE\\Test-Race", 1);
    String value = string(L"Value");
    struct { u32 index, type, size, data[4]; } v;
    if (*line >= '1' && *line <= '0' + COUNT) {
        u32 me = *line - '0', got, hash = 2166136261u;
        ReleaseSemaphore(ready, 1, 0);
        WaitForSingleObject(go, 10000);
        for (u32 i = 0; i < ROUNDS; ++i) {
            u16 name[] = {'S', (u16)('0' + i % KEYS), 0}, other[] = {'D', (u16)('0' + i % 3), 0};
            HANDLE k = key(root, name, 1);
            u32 now = me << 16 | i;
            NtSetValueKey(k, &value, 0, 4, &now, 4);
            NtClose(k);
            HANDLE d = key(root, other, 1);
            if (d && i % 2) NtDeleteKey(d);
            NtClose(d);
        }
        ReleaseSemaphore(done, 1, 0);
        WaitForSingleObject(look, 60000);
        for (u32 i = 0; i < KEYS + 3; ++i) {
            u16 name[] = {i < KEYS ? 'S' : 'D', (u16)('0' + i % KEYS), 0};
            HANDLE k = key(root, name, 0);
            v.data[0] = k ? 1 : 0;
            if (k) NtQueryValueKey(k, &value, 2, &v, sizeof v, &got), NtClose(k);
            hash = (hash ^ v.data[0]) * 16777619u;
        }
        ExitProcess(hash);
    }
    ProcessInfo p[COUNT + 1];
    static u16 child[] = L"C:\\t\\regrace.exe N";
    Startup si = {sizeof si};
    u32 codes[COUNT], same = 1;
    for (u32 i = 0; i < COUNT; ++i) {
        child[sizeof child / 2 - 2] = (u16)('1' + i);
        if (!CreateProcessW(0, child, 0, 0, 0, 0, 0, L"C:\\", &si, &p[i])) say("no child\n");
    }
    for (u32 i = 0; i < COUNT; ++i) WaitForSingleObject(ready, 20000);
    SetEvent(go);
    u32 late = 0;
    for (u32 i = 0; i < COUNT; ++i) late |= WaitForSingleObject(done, late ? 0 : 20000);  // one that has crashed never says so
    SetEvent(look);
    for (u32 i = 0; i < COUNT; ++i) {
        WaitForSingleObject(p[i].process, 10000);
        GetExitCodeProcess(p[i].process, &codes[i]);
        same &= codes[i] == codes[0];
    }
    say("all are done: %s\n", late ? "no" : "yes");
    say("all see the same: %s\n", same && codes[0] != 0xC0000005 ? "yes" : "no");
    if (!same) say("%x %x %x %x\n", codes[0], codes[1], codes[2], codes[3]);
    ExitProcess(0);
}
