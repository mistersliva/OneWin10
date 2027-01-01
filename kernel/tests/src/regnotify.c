// NtNotifyChangeKey: who waits hears of a change of the kind asked for, by this process or another, once for each call;
// what changes between two calls is there at the next one; closing or deleting the key ends the wait.
// link: kernelbase.dll ntdll.dll
#include "test.h"

typedef struct { u16 length, size; const u16* text; } String;
typedef struct { u32 length; HANDLE root; String* name; u32 attributes; void *sd, *qos; } Attributes;
typedef struct { u32 status, pad; u64 information; } Status;
typedef struct { u32 size; u16 *reserved, *desktop, *title; u32 a[8]; u16 b[2]; void* c; HANDLE in, out, error; } STARTUP;
typedef struct { HANDLE process, thread; u32 pid, tid; } STARTED;

IMPORT i32 NtCreateKey(HANDLE*, u32, Attributes*, u32, String*, u32, u32*);
IMPORT i32 NtOpenKeyTransacted(HANDLE*, u32, Attributes*, HANDLE);
IMPORT i32 NtDeleteKey(HANDLE);
IMPORT i32 NtRenameKey(HANDLE, String*);
IMPORT i32 NtSetValueKey(HANDLE, String*, u32, u32, const void*, u32);
IMPORT i32 NtQueryValueKey(HANDLE, String*, u32, void*, u32, u32*);
IMPORT i32 NtDeleteValueKey(HANDLE, String*);
IMPORT i32 NtSetSecurityObject(HANDLE, u32, void*);
IMPORT i32 NtNotifyChangeKey(HANDLE, HANDLE, void*, void*, Status*, u32, u8, void*, u32, u8);
IMPORT i32 NtNotifyChangeMultipleKeys(HANDLE, u32, Attributes*, HANDLE, void*, void*, Status*, u32, u8, void*, u32, u8);
IMPORT i32 NtCreateRegistryTransaction(HANDLE*, u32, void*, u32);
IMPORT i32 NtCommitRegistryTransaction(HANDLE, u32);
IMPORT i32 NtClose(HANDLE);
IMPORT int DuplicateHandle(HANDLE, HANDLE, HANDLE, HANDLE*, u32, int, u32);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT int SetEvent(HANDLE);
IMPORT HANDLE CreateThread(void*, u64, u32 (*)(void*), void*, u32, u32*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT u32 SleepEx(u32, int);
IMPORT void Sleep(u32);
IMPORT u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT int TerminateProcess(HANDLE, u32);

enum { NAME = 1, VALUE = 4, SECURITY = 8, OUTLIVES = 0x10000000, ALL = 0x2000000, VOLATILE = 1, CHANGES = 1000 };
#define SELF ((HANDLE)-1)

static HANDLE g_event, g_key;
static Status g_status;

static String text(const u16* s) {
    String t = {0, 0, s};
    while (s[t.length / 2]) t.length += 2;
    t.size = t.length + 2;
    return t;
}

static HANDLE open(HANDLE root, const u16* name) {
    String n = text(name);
    Attributes a = {sizeof a, root, &n, 0x40};
    HANDLE h = 0;
    u32 how;
    i32 s = NtCreateKey(&h, ALL, &a, 0, 0, VOLATILE, &how);
    if (s) say("key %S: %x\n", name, s);
    return h;
}

static void set(HANDLE key, u32 v) {
    String n = text(L"value");
    i32 s = NtSetValueKey(key, &n, 0, 4, &v, 4);
    if (s) say("set: %x\n", s);
}

static u32 get(HANDLE key) {
    struct { u32 title, type, size, data; } v = {0};
    String n = text(L"value");
    u32 size;
    return NtQueryValueKey(key, &n, 2, &v, sizeof v, &size) ? 0 : v.data;
}

static i32 wait_for(HANDLE key, u32 filter, u8 tree) {
    g_status.status = 0;
    return NtNotifyChangeKey(key, g_event, 0, 0, &g_status, filter, tree, 0, 0, 1);
}

// Whether the event is set, and what the status block says.
static void heard(const char* what) {
    u32 r = WaitForSingleObject(g_event, 0);
    say("%s: %s, %x\n", what, r ? "no" : "yes", g_status.status);
}

static u32 later(void* what) {
    Sleep(50);
    if (what) set(g_key, 100);
    else NtDeleteKey(g_key);
    return 0;
}

static void apc(void* context, Status* s, u32 unused) { say("APC with %d, %x, %d\n", (u32)(u64)context, s->status, unused); }

static u32 waits_and_ends(void* filter) {
    say("asked by a thread that ends: %x\n", wait_for(g_key, VALUE | (u32)(u64)filter, 0));
    return 0;
}

static void in_thread(u32 filter) {
    HANDLE t = CreateThread(0, 0, waits_and_ends, (void*)(u64)filter, 0, 0);
    WaitForSingleObject(t, 5000);
    Sleep(20);
}

static STARTED child(const u16* what) {
    u16 self[260], line[32];
    u32 n = 0;
    for (const u16* s = L"regnotify "; *s;) line[n++] = *s++;
    while (*what) line[n++] = *what++;
    line[n] = 0;
    STARTUP s = {sizeof s};
    STARTED p = {0};
    GetModuleFileNameW(0, self, 260);
    if (!CreateProcessW(self, line, 0, 0, 0, 0, 0, 0, &s, &p)) say("CreateProcess: error %d\n", GetLastError());
    return p;
}

#define ROOT L"\\REGISTRY\\MACHINE\\SOFTWARE\\pnt-notify"

// What the other process does.
static void other(u16 what) {
    HANDLE key = open(0, ROOT);
    if (what == 'v') set(key, 7);
    if (what == 'd') {
        HANDLE sub = open(open(key, L"deep"), L"er");
        set(sub, get(sub) + 1);
    }
    if (what == 'k') NtDeleteKey(open(key, L"goes"));
    if (what == 'm') for (u32 i = 1; i <= CHANGES; ++i) set(key, 1000 + i);
    if (what == 'w') {  // waits until it is killed
        HANDLE all = CreateEventW(0, 1, 0, L"pnt-notify-ready");
        i32 s = NtNotifyChangeKey(key, g_event, 0, 0, &g_status, 15, 1, 0, 0, 1);
        if (s != 0x103) say("the one to be killed: %x\n", s);
        SetEvent(all);
        Sleep(60000);
    }
    ExitProcess(0);
}

static void by_other(const char* what, const u16* arg) {
    STARTED p = child(arg);
    WaitForSingleObject(p.process, 20000);
    u32 r = WaitForSingleObject(g_event, 5000);  // the other one does not wait until we have heard
    say("%s: %s, %x\n", what, r ? "no" : "yes", g_status.status);
}

void start(void) {
    u16* l = GetCommandLineW();
    u32 n = 0;
    while (l[n]) ++n;
    g_event = CreateEventW(0, 0, 0, 0);
    if (n > 2 && l[n - 2] == ' ') other(l[n - 1]);

    HANDLE key = open(0, ROOT), sub = open(key, L"sub"), two;
    String value = text(L"value"), name;
    i32 s;

    // Which changes.
    set(key, 1);
    say("a value is asked for: %x\n", wait_for(key, VALUE, 0));
    set(key, 1);
    heard("the same value again");
    HANDLE more = open(key, L"more");
    heard("a new key in it");
    set(sub, 1);
    heard("a value below");
    set(key, 2);
    heard("another value");
    set(key, 3);
    heard("one more, and nobody waits");
    say("the next call: %x, ", wait_for(key, VALUE, 0));
    heard("at once");
    wait_for(key, VALUE, 0);
    heard("the one after");
    NtDeleteValueKey(key, &value);
    heard("the value is deleted");

    HANDLE names = open(0, ROOT);
    wait_for(names, NAME, 0);
    set(names, 4);
    heard("names: a value");
    HANDLE deep = open(sub, L"deep");
    heard("names: a key below");
    NtDeleteKey(more);
    heard("names: a key is deleted");
    wait_for(names, NAME, 0);
    name = text(L"renamed");
    NtRenameKey(sub, &name);
    heard("names: a key is renamed");

    HANDLE tree = open(0, ROOT);
    wait_for(tree, NAME | VALUE | SECURITY, 1);
    set(deep, 1);
    heard("the tree: a value two below, in what was renamed");
    wait_for(tree, NAME, 0);
    HANDLE deeper = open(deep, L"deeper");
    heard("the tree: a key below, whatever the second call asked for");
    wait_for(tree, NAME, 0);
    static u8 sd[20] = {1, 0, 4, 0x80};  // self-relative, with a DACL that is not there: everybody may do everything
    s = NtSetSecurityObject(deeper, 4, sd);
    heard("the tree: a descriptor");
    if (s) say("NtSetSecurityObject: %x\n", s);

    // The end of a wait.
    DuplicateHandle(SELF, tree, SELF, &two, 0, 0, 2);
    wait_for(tree, NAME, 0);
    WaitForSingleObject(g_event, 0);
    NtClose(tree);
    heard("one of two handles is closed");
    NtClose(two);
    heard("the other is closed");
    wait_for(deeper, VALUE, 0);
    NtDeleteKey(deeper);
    heard("the key is deleted");
    say("and asked again: %x\n", wait_for(deeper, VALUE, 0));

    // Ways to wait.
    g_key = open(0, ROOT);
    CreateThread(0, 0, later, (void*)1, 0, 0);
    s = NtNotifyChangeKey(g_key, 0, 0, 0, &g_status, VALUE, 0, 0, 0, 0);
    say("a call that waits: %x, %x\n", s, g_status.status);
    say("with an APC: %x\n", NtNotifyChangeKey(g_key, 0, apc, (void*)42, &g_status, VALUE, 0, 0, 0, 1));
    set(g_key, 5);
    say("asleep: %x\n", SleepEx(1000, 1));
    in_thread(0);
    heard("that thread has ended");
    in_thread(OUTLIVES);
    heard("one that outlives it");
    set(g_key, 6);
    heard("then a change");
    say("that without an event: %x, with an APC: %x, a wrong filter: %x\n",
        NtNotifyChangeKey(g_key, 0, 0, 0, 0, VALUE | OUTLIVES, 0, 0, 0, 1), NtNotifyChangeKey(g_key, g_event, apc, 0, 0, VALUE | OUTLIVES, 0, 0, 0, 1),
        NtNotifyChangeKey(g_key, g_event, 0, 0, &g_status, 16, 0, 0, 0, 1));

    // Two keys.
    String user = text(L"\\REGISTRY\\USER\\.DEFAULT\\pnt-notify");
    HANDLE theirs = open(0, user.text);
    Attributes a = {sizeof a, 0, &user, 0x40};
    HANDLE both = open(0, ROOT);
    say("two keys: %x\n", NtNotifyChangeMultipleKeys(both, 1, &a, g_event, 0, 0, &g_status, VALUE, 0, 0, 0, 1));
    set(theirs, 1);
    heard("a value in the other");
    set(theirs, 2);
    say("again: %x\n", NtNotifyChangeMultipleKeys(both, 1, &a, g_event, 0, 0, &g_status, VALUE, 0, 0, 0, 1));
    set(both, 8);
    heard("a value in the first");
    NtDeleteKey(theirs);

    // A transaction counts when it is over.
    HANDLE t, inside;
    String root = text(ROOT);
    Attributes at = {sizeof at, 0, &root, 0x40};
    NtCreateRegistryTransaction(&t, 0x1F003F, 0, 0);
    NtOpenKeyTransacted(&inside, ALL, &at, t);
    wait_for(key, VALUE, 0);
    WaitForSingleObject(g_event, 0);  // what has changed since the last call
    wait_for(key, VALUE, 0);
    set(inside, 9);
    heard("in a transaction");
    NtCommitRegistryTransaction(t, 0);
    heard("it is committed");

    // Others.
    STARTED killed = child(L"w");
    HANDLE ready = CreateEventW(0, 1, 0, L"pnt-notify-ready");
    if (WaitForSingleObject(ready, 10000)) say("the one to be killed does not start\n");
    TerminateProcess(killed.process, 1);
    WaitForSingleObject(killed.process, 5000);
    wait_for(key, VALUE, 0);
    by_other("another process sets a value", L"v");
    HANDLE all = open(0, ROOT), goes = open(key, L"goes");
    wait_for(all, VALUE, 1);
    by_other("... two below", L"d");
    wait_for(all, VALUE, 1);
    by_other("... again", L"d");
    wait_for(goes, VALUE, 0);
    by_other("... deletes the key", L"k");
    s = wait_for(key, VALUE, 0);
    STARTED many = child(L"m");
    u32 calls = 0, last = 0;
    while (last != 1000 + CHANGES && calls <= CHANGES) {
        if (WaitForSingleObject(g_event, 10000)) { say("nothing comes any more after %d calls, the value is %d\n", calls, last); break; }
        ++calls;
        wait_for(key, VALUE, 0);
        last = get(key);
    }
    say("%d changes: the last value is seen, after %s\n", CHANGES, calls <= CHANGES ? "at most as many calls" : "too many calls");
    WaitForSingleObject(many.process, 5000);

    NtDeleteKey(deep), NtDeleteKey(sub);
    deep = open(key, L"deep");
    NtDeleteKey(open(deep, L"er")), NtDeleteKey(deep);
    say("cleaned up: %x\n", NtDeleteKey(key));
    ExitProcess(0);
}
