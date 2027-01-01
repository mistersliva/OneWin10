// Registry transactions: what is done in one is there for other processes after the commit and not before; and nothing is
// left of it after a rollback, or when it is closed without either. The program starts itself to look from outside.
// link: ntdll.dll kernelbase.dll
#include "test.h"

typedef struct { u16 length, size; const u16* text; } String;
typedef struct { u32 size; HANDLE root; const String* name; u32 attributes; void *sd, *qos; } Attributes;
typedef struct { u32 cb; void *r, *desktop, *title; u32 x[8]; u16 show, cb2; void* r2; HANDLE in, out, err; } STARTUP;
typedef struct { HANDLE process, thread; u32 pid, tid; } STARTED;
IMPORT u32 NtOpenKey(HANDLE*, u32, Attributes*);
IMPORT u32 NtCreateKey(HANDLE*, u32, Attributes*, u32, const String*, u32, u32*);
IMPORT u32 NtOpenKeyTransacted(HANDLE*, u32, Attributes*, HANDLE);
IMPORT u32 NtCreateKeyTransacted(HANDLE*, u32, Attributes*, u32, const String*, u32, HANDLE, u32*);
IMPORT u32 NtDeleteKey(HANDLE);
IMPORT u32 NtRenameKey(HANDLE, const String*);
IMPORT u32 NtSetValueKey(HANDLE, const String*, u32, u32, const void*, u32);
IMPORT u32 NtDeleteValueKey(HANDLE, const String*);
IMPORT u32 NtQueryValueKey(HANDLE, const String*, u32, void*, u32, u32*);
IMPORT u32 NtCreateRegistryTransaction(HANDLE*, u32, Attributes*, u32);
IMPORT u32 NtCommitRegistryTransaction(HANDLE, u32);
IMPORT u32 NtRollbackRegistryTransaction(HANDLE, u32);
IMPORT u32 NtClose(HANDLE);
IMPORT const u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int GetExitCodeProcess(HANDLE, u32*);

#define TEST L"\\Registry\\Machine\\SOFTWARE\\Test-Transaction"
#define ALL 0x2000000

static String string(const u16* s) { u16 n = 0; while (s[n]) ++n; String r = {(u16)(2 * n), (u16)(2 * n + 2), s}; return r; }

static u32 last;  // the status of the last open(): 1 made, 2 was there, or an error
static HANDLE open(const u16* name, HANDLE transaction, int create) {
    String s = string(name);
    Attributes a = {sizeof a, 0, &s, 0x40, 0, 0};
    HANDLE h = 0;
    u32 how = 2;
    last = create ? transaction ? NtCreateKeyTransacted(&h, ALL, &a, 0, 0, 0, transaction, &how) : NtCreateKey(&h, ALL, &a, 0, 0, 0, &how)
                  : transaction ? NtOpenKeyTransacted(&h, ALL, &a, transaction) : NtOpenKey(&h, ALL, &a);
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
static HANDLE begin(void) {
    HANDLE t = 0;
    u32 s = NtCreateRegistryTransaction(&t, 0x1F003F, 0, 0);
    if (s) say("no transaction: %x\n", s);
    return t;
}

// What there is: the keys made, old and new, and the values of old. In this process, or in one that is started.
static void look(const char* when) {
    HANDLE made = open(TEST L"\\made", 0, 0), old, renamed;
    say("%s: made %x", when, last);
    if (made) say(" (value %x)", get(made, L"value"));
    old = open(TEST L"\\old", 0, 0);
    say(", old %x", last);
    if (old) say(" (kept %x, changed %x, deleted %x, new %x)", get(old, L"kept"), get(old, L"changed"), get(old, L"deleted"), get(old, L"new"));
    renamed = open(TEST L"\\renamed", 0, 0);
    say(", renamed %x", last);
    NtClose(open(TEST L"\\gone", 0, 0));
    say(", gone %x\n", last);
    if (made) NtClose(made);
    if (old) NtClose(old);
    if (renamed) NtClose(renamed);
}
static void look_from_outside(void) {
    u16 self[260], line[300];
    STARTUP s = {sizeof s};
    STARTED p;
    int n = 0;
    GetModuleFileNameW(0, self, 260);
    for (const u16* c = self; *c; ++c) line[n++] = *c;
    for (const u16* c = L" ?"; *c; ++c) line[n++] = *c;
    line[n] = 0;
    if (!CreateProcessW(self, line, 0, 0, 1, 0, 0, 0, &s, &p)) { say("no process\n"); return; }
    WaitForSingleObject(p.process, 10000);
}

// Everything that can be changed, in the transaction t.
static void change(HANDLE t) {
    String name = string(L"renamed"), deleted = string(L"deleted");
    HANDLE made = open(TEST L"\\made", t, 1), old = open(TEST L"\\old", t, 0), other = open(TEST L"\\other", t, 0), gone = open(TEST L"\\gone", t, 0);
    u32 a = set(made, L"value", 1), b = set(old, L"changed", 0x22), c = set(old, L"changed", 0x23), d = set(old, L"new", 4);
    u32 e = NtDeleteValueKey(old, &deleted), f = NtRenameKey(other, &name), g = NtDeleteKey(gone);
    if (a | b | c | d | e | f | g) say("not changed: %x %x %x %x %x %x %x\n", a, b, c, d, e, f, g);
    NtClose(made), NtClose(old), NtClose(other), NtClose(gone);
}

void start(void) {
    const u16* line = GetCommandLineW();
    while (line[1]) ++line;
    if (*line == '?') {
        look("  outside");
        ExitProcess(0);
    }
    HANDLE top = open(TEST, 0, 1), k = open(TEST L"\\old", 0, 1), t;
    set(k, L"kept", 1), set(k, L"changed", 2), set(k, L"deleted", 3);
    NtClose(k);
    NtClose(open(TEST L"\\other", 0, 1));
    NtClose(open(TEST L"\\gone", 0, 1));
    look("before");

    t = begin();
    change(t);
    look_from_outside();
    say("rolled back: %x\n", NtRollbackRegistryTransaction(t, 0));
    look("after it");
    look_from_outside();

    // As the push platform does it: whether the key is new it finds out in a transaction that it takes back.
    for (int i = 0; i < 2; ++i) {
        HANDLE again = begin();
        k = open(TEST L"\\made", again, 1);
        say("made in a transaction: %d\n", last);
        NtClose(k);
        NtRollbackRegistryTransaction(again, 0);
        NtClose(again);
    }
    say("a second end: %x, a commit: %x, with a flag: %x\n", NtRollbackRegistryTransaction(t, 0), NtCommitRegistryTransaction(t, 0),
        NtRollbackRegistryTransaction(t, 1));
    open(TEST L"\\made", t, 1);
    say("a key in it: %x\n", last);
    NtClose(t);

    t = begin();
    change(t);
    k = open(TEST L"\\old", t, 0);
    NtClose(t);
    look("closed");
    say("a value then: %x\n", set(k, L"new", 5));
    NtClose(k);

    t = begin();
    change(t);
    say("committed: %x\n", NtCommitRegistryTransaction(t, 0));
    look("after it");
    look_from_outside();
    NtClose(t);

    static const u16* const all[] = {TEST L"\\made", TEST L"\\old", TEST L"\\renamed", TEST L"\\other", TEST L"\\gone"};
    for (int i = 0; i < 5; ++i)
        if ((k = open(all[i], 0, 0))) NtDeleteKey(k), NtClose(k);
    say("cleared: %x\n", NtDeleteKey(top));
    ExitProcess(0);
}
