// Hives that programs load: a new one, what is in it after it was unloaded, in another process and in another
// session. "hive again" is that other session. "hive 3", "hive 4" and "hive 5" are sessions that load it each at another
// key and end without unloading it, as when they are killed: each finds what the one before has set.
// link: ntdll.dll kernelbase.dll
#include "test.h"

typedef struct { u16 length, size; const u16* text; } String;
typedef struct { u32 size; HANDLE root; const String* name; u32 attributes; void *sd, *qos; } Attributes;
typedef struct { u32 size; u16 *reserved, *desktop, *title; u32 x[8]; u16 show, cb; void* r2; HANDLE in, out, err; } Startup;
typedef struct { HANDLE process, thread; u32 pid, tid; } ProcessInfo;
IMPORT u32 NtLoadKeyEx(Attributes*, Attributes*, u32, HANDLE, HANDLE, u32, HANDLE*, void*);
IMPORT u32 NtUnloadKey(Attributes*);
IMPORT u32 NtOpenKey(HANDLE*, u32, Attributes*);
IMPORT u32 NtSetValueKey(HANDLE, const String*, u32, u32, const void*, u32);
IMPORT u32 NtQueryValueKey(HANDLE, const String*, u32, void*, u32, u32*);
IMPORT u32 NtClose(HANDLE);
IMPORT u32 RegLoadAppKeyW(const u16*, HANDLE*, u32, u32, u32);
IMPORT int DeleteFileW(const u16*);
IMPORT u32 GetFileAttributesW(const u16*);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, Startup*, ProcessInfo*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT u16* GetCommandLineW(void);

#define ONE L"\\REGISTRY\\USER\\Test-One"
#define TWO L"\\REGISTRY\\USER\\Test-Two"
#define FILE L"\\??\\C:\\t\\test.dat"
static u64 length(const u16* s) { u64 n = 0; while (s[n]) ++n; return n; }
static String string(const u16* s) { String r = {(u16)(2 * length(s)), (u16)(2 * length(s) + 2), s}; return r; }

static u32 load(const u16* key, const u16* file, HANDLE* root) {
    String k = string(key), f = string(file);
    Attributes a = {sizeof a, 0, &k, 0x40}, b = {sizeof b, 0, &f, 0x40};
    return NtLoadKeyEx(&a, &b, root ? 0x800 : 0, 0, 0, 0x2001f, root, 0);
}
static u32 unload(const u16* key) {
    String k = string(key);
    Attributes a = {sizeof a, 0, &k, 0x40};
    return NtUnloadKey(&a);
}
static u32 value(HANDLE key, u32* v) {
    String name = string(L"Number");
    struct { u32 title, type, size, data; } info = {0};
    u32 n, s = NtQueryValueKey(key, &name, 2, &info, sizeof info, &n);
    *v = info.data;
    return s;
}
static void show(const char* what, const u16* key) {
    String k = string(key);
    Attributes a = {sizeof a, 0, &k, 0x40};
    HANDLE h;
    u32 v = 0, s = NtOpenKey(&h, 0x20019, &a);
    if (!s) s = value(h, &v), NtClose(h);
    say("%s: %x, %d\n", what, s, v);
}

void start(void) {
    const u16* line = GetCommandLineW();
    u16 last = line[length(line) - 1];
    if (last == 'd') {  // child
        show("in another process", ONE);
        ExitProcess(0);
    }
    if (last == 'n') {  // again
        show("not loaded", TWO);
        say("load: %x\n", load(TWO, FILE, 0));
        show("in another session", TWO);
        say("unload: %x\n", unload(TWO));
        ExitProcess(0);
    }
    if (last >= '3' && last <= '9') {
        static u16 key[] = L"\\REGISTRY\\USER\\Test-N";
        key[length(key) - 1] = last;
        HANDLE root = 0;
        say("load: %x\n", load(key, FILE, &root));
        show("of the session before", key);
        String name = string(L"Number");
        u32 v = last - '0';
        say("set %d: %x\n", v, NtSetValueKey(root, &name, 0, 4, &v, 4));
        ExitProcess(0);
    }
    DeleteFileW(L"C:\\t\\test.dat");
    HANDLE root = 0;
    say("load a new one: %x\n", load(ONE, FILE, &root));
    show("nothing of an earlier one", ONE);
    say("its file: %s\n", GetFileAttributesW(L"C:\\t\\test.dat") == ~0u ? "none" : "there");
    String name = string(L"Number");
    u32 v = 42;
    say("set: %x\n", NtSetValueKey(root, &name, 0, 4, &v, 4));
    NtClose(root);
    static u16 child[] = L"C:\\t\\hive.exe child";
    Startup si = {sizeof si};
    ProcessInfo pi = {0};
    if (CreateProcessW(0, child, 0, 0, 1, 0, 0, L"C:\\", &si, &pi)) WaitForSingleObject(pi.process, 10000);
    say("load it there again: %x\n", load(ONE, FILE, 0));
    say("load it elsewhere: %x\n", load(TWO, FILE, 0));
    say("load something else there: %x\n", load(ONE, L"\\??\\C:\\t\\other.dat", 0));
    say("unload: %x\n", unload(ONE));
    show("unloaded", ONE);
    say("unload what is no hive: %x\n", unload(L"\\REGISTRY\\MACHINE\\SOFTWARE\\Microsoft"));
    say("load it elsewhere: %x\n", load(TWO, FILE, 0));
    show("there", TWO);
    HANDLE app = 0, twice = 0;
    DeleteFileW(L"C:\\t\\settings.dat");
    say("an app's settings: %d\n", RegLoadAppKeyW(L"C:\\t\\settings.dat", &app, 0x2001f, 0, 0));
    v = 7;
    say("set: %x\n", NtSetValueKey(app, &name, 0, 4, &v, 4));
    v = 0;
    say("the same again: %d", RegLoadAppKeyW(L"C:\\t\\settings.dat", &twice, 0x2001f, 0, 0));
    say(", %x", value(twice, &v));
    say(", %d\n", v);
    ExitProcess(0);
}
