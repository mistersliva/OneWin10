// A registry key that is a link leads all processes to the same place, not only the one that made it. A user's
// Software\Classes is one: what services write there belongs into the user's hive UsrClass.dat.
// link: ntdll.dll kernelbase.dll
#include "test.h"

typedef struct { u16 length, size; const u16* text; } String;
typedef struct { u32 size; HANDLE root; const String* name; u32 attributes; void *sd, *qos; } Attributes;
typedef struct { u32 cb; void *r, *desktop, *title; u32 x[8]; u16 show, cb2; void* r2; HANDLE in, out, err; } STARTUP;
typedef struct { HANDLE process, thread; u32 pid, tid; } STARTED;
IMPORT u32 NtOpenKey(HANDLE*, u32, Attributes*);
IMPORT u32 NtCreateKey(HANDLE*, u32, Attributes*, u32, const String*, u32, u32*);
IMPORT u32 NtDeleteKey(HANDLE);
IMPORT u32 NtSetValueKey(HANDLE, const String*, u32, u32, const void*, u32);
IMPORT u32 NtQueryValueKey(HANDLE, const String*, u32, void*, u32, u32*);
IMPORT const u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);

#define TOP L"\\Registry\\Machine\\SOFTWARE\\Test-Link"
enum { ALL = 0x2000000, VOLATILE = 1, LINK = 2, OPEN_LINK = 0x100 };

static String string(const u16* s) { u16 n = 0; while (s[n]) ++n; String r = {(u16)(2 * n), (u16)(2 * n + 2), s}; return r; }

static u32 last;  // 1 made, 2 was there, or an error
static HANDLE key(const u16* name, int make, u32 options, u32 attributes) {
    String s = string(name);
    Attributes a = {sizeof a, 0, &s, 0x40 | attributes};
    HANDLE h = 0;
    u32 how = 2;
    last = make ? NtCreateKey(&h, ALL, &a, 0, 0, options, &how) : NtOpenKey(&h, ALL, &a);
    if (!last) last = how;
    return h;
}
static u32 set(HANDLE k, const u16* name, u32 v) { String s = string(name); return NtSetValueKey(k, &s, 0, 4, &v, 4); }
static u32 get(HANDLE k, const u16* name) {
    String s = string(name);
    struct { u32 index, type, size, data[8]; } v;
    u32 size, r = NtQueryValueKey(k, &s, 2, &v, sizeof v, &size);
    return r ? r : v.data[0];
}
static void outside(void) {
    u16 self[260], line[] = L"link ?";
    STARTUP s = {sizeof s};
    STARTED p;
    GetModuleFileNameW(0, self, 260);
    if (!CreateProcessW(self, line, 0, 0, 1, 0, 0, 0, &s, &p)) say("no process\n");
    else WaitForSingleObject(p.process, 10000);
}

void start(void) {
    const u16* line = GetCommandLineW();
    while (line[1]) ++line;
    if (*line == '?') {
        HANDLE k = key(TOP L"\\link", 0, 0, 0);
        say("  outside, by the link: %x, value %x\n", last, get(k, L"value"));
        k = key(TOP L"\\link\\outside", 1, 0, 0);
        say("  outside, a key made in it: %x, a value: %x\n", last, set(k, L"value", 7));
        ExitProcess(0);
    }
    static const u16 to[] = TOP L"\\target";
    String value = string(L"SymbolicLinkValue");
    key(TOP, 1, 0, 0);
    HANDLE target = key(TOP L"\\target", 1, 0, 0);
    set(target, L"value", 5);
    HANDLE link = key(TOP L"\\link", 1, VOLATILE | LINK, 0);
    say("link: %x, leads: %x\n", last, NtSetValueKey(link, &value, 0, 6, to, sizeof to - 2));
    outside();
    HANDLE made = key(TOP L"\\target\\outside", 0, 0, 0);
    say("where it leads: %x, value %x\n", last, get(made, L"value"));
    key(TOP L"\\link\\outside", 0, 0, 0);
    say("by the link: %x\n", last);

    u32 r = NtDeleteKey(made);
    r |= NtDeleteKey(key(TOP L"\\link", 0, 0, OPEN_LINK));
    key(TOP L"\\target", 0, 0, 0);
    say("without the link: the target %x, ", last);
    key(TOP L"\\link", 0, 0, 0);
    say("the link %x\n", last);
    r |= NtDeleteKey(target);
    r |= NtDeleteKey(key(TOP, 0, 0, 0));
    say("cleared: %x\n", r);
    ExitProcess(0);
}
