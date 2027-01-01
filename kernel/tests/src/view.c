// Views of a file whose pages VirtualProtect makes copy-on-write, as ESENT.dll does with its databases
// (COSFile::ErrMMCopy and ErrMMRevert): what is written there is the program's own and never comes to the file.
// link: kernelbase.dll
#include "test.h"

typedef struct { u64 status, information; u32 offset, high; HANDLE event; } Overlapped;
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int ReadFile(HANDLE, void*, u32, u32*, void*);
IMPORT int CloseHandle(HANDLE);
IMPORT int DeleteFileW(const u16*);
IMPORT HANDLE CreateFileMappingW(HANDLE, void*, u32, u32, u32, const u16*);
IMPORT void* MapViewOfFile(HANDLE, u32, u32, u32, u64);
IMPORT int VirtualProtect(void*, u64, u32, u32*);
IMPORT void* VirtualAlloc(void*, u64, u32, u32);
typedef struct { void *base, *allocation; u32 first; u16 partition; u64 size; u32 state, protect, type; } Region;
IMPORT u64 VirtualQuery(const void*, Region*, u64);
typedef struct { u32 size; u16 *reserved, *desktop, *title; u32 x[8]; u16 show, cb; void* r2; HANDLE in, out, err; } Startup;
typedef struct { HANDLE process, thread; u32 pid, tid; } ProcessInfo;
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, Startup*, ProcessInfo*);
IMPORT u16* GetCommandLineW(void);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT int SetEvent(HANDLE);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int TerminateProcess(HANDLE, u32);

enum { READONLY = 2, READWRITE = 4, WRITECOPY = 8, PAGE = 4096, AT = 17 * PAGE };
#define REVERT 0x80000000  // PAGE_REVERT_TO_FILE_MAP
#define NAME L"C:\\t\\view.dat"

static HANDLE file;
static char text[8][2];  // characters to print
static const char* ch(int i, char c) { text[i][0] = c; return text[i]; }
static char in_file(u32 at) {
    char c = '?';
    u32 n;
    Overlapped o = {0, 0, at};
    ReadFile(file, &c, 1, &n, &o);
    return c;
}
static u32 protect(void* p, u32 to) {  // what it was; 1000 and more: the error
    u32 old = 0;
    return VirtualProtect(p, PAGE, to, &old) ? old : 0x1000 + GetLastError();
}

static void to_file(u32 at, char c) {
    u32 n;
    Overlapped o = {0, 0, at};
    WriteFile(file, &c, 1, &n, &o);
}
static void show(const char* what, volatile char* at) {
    Region r = {0};
    VirtualQuery((void*)at, &r, sizeof r);
    say("%s: protection %x, was %x, %d page(s), type %x\n", what, r.protect, r.first, (u32)(r.size / PAGE), r.type);
}

// Another process has changed page 17 for itself: nobody sees it, neither while it runs nor after it was killed.
static void child(void) {
    HANDLE ready = CreateEventW(0, 0, 0, L"view-ready"), go = CreateEventW(0, 0, 0, L"view-go");
    file = CreateFileW(NAME, 0xC0000000, 3, 0, 3, 0, 0);
    volatile char* v = MapViewOfFile(CreateFileMappingW(file, 0, READONLY, 0, 0, 0), 4, 0, 0, 0);
    protect((void*)(v + AT), WRITECOPY);
    for (int i = 0; i < PAGE; ++i) v[AT + i] = '!';
    SetEvent(ready);
    WaitForSingleObject(go, 10000);
    say("the other process: its page %s, the changed neighbours %s%s\n", ch(0, v[AT]), ch(1, v[AT - PAGE]), ch(2, v[AT + PAGE]));
    SetEvent(ready);
    WaitForSingleObject(go, 10000);  // killed here
    say("not killed\n");
    ExitProcess(1);
}
static void two_processes(volatile char* view) {
    HANDLE ready = CreateEventW(0, 0, 0, L"view-ready"), go = CreateEventW(0, 0, 0, L"view-go");
    static u16 line[] = L"C:\\t\\view.exe child";
    Startup su = {sizeof su};
    ProcessInfo pi;
    if (!CreateProcessW(0, line, 0, 0, 1, 0, 0, 0, &su, &pi)) say("no second process: %d\n", GetLastError());
    WaitForSingleObject(ready, 10000);
    say("changed in another process: file %s, view %s\n", ch(0, in_file(AT)), ch(1, view[AT]));
    to_file(AT - PAGE, '1');
    to_file(AT + PAGE, '2');
    SetEvent(go);
    WaitForSingleObject(ready, 10000);
    TerminateProcess(pi.process, 5);
    WaitForSingleObject(pi.process, 10000);
    say("it was killed: file %s%s%s, view %s\n", ch(0, in_file(AT - PAGE)), ch(1, in_file(AT)), ch(2, in_file(AT + PAGE)), ch(3, view[AT]));
}

void start(void) {
    static char page[PAGE];
    u32 n;
    const u16* line = GetCommandLineW();
    while (*line) ++line;
    if (line[-1] == 'd') child();
    file = CreateFileW(NAME, 0xC0000000, 3, 0, 2, 0, 0);
    for (int i = 0; i < 20; ++i) {
        memset(page, 'a' + i, sizeof page);
        WriteFile(file, page, sizeof page, &n, 0);
    }
    HANDLE s = CreateFileMappingW(file, 0, READONLY, 0, 0, 0);
    volatile char* v = MapViewOfFile(s, 4, 0, 65536, 0);  // from its page 16 on
    volatile char* w = MapViewOfFile(s, 4, 0, 0, 0);
    volatile char* p = v + PAGE;
    say("pages %s%s%s%s, file %s\n", ch(0, v[0]), ch(1, p[0]), ch(2, p[PAGE]), ch(3, p[2 * PAGE]), ch(4, in_file(AT)));

    say("copy-on-write, was %x\n", protect((void*)p, WRITECOPY));
    show("not written yet", p);
    p[0] = 'X';
    say("written: %s%s, neighbours %s%s, another view %s, file %s\n", ch(0, p[0]), ch(1, p[1]), ch(2, v[0]), ch(3, p[PAGE]),
        ch(4, w[AT]), ch(5, in_file(AT)));
    show("now", p);
    protect((void*)p, READONLY);
    show("read only", p);
    say("read only: %s\n", ch(0, p[0]));
    protect((void*)p, WRITECOPY);
    say("copy-on-write again: %s\n", ch(0, p[0]));
    p[1] = 'Y';
    say("written: %s%s%s, file %s\n", ch(0, p[0]), ch(1, p[1]), ch(2, p[2]), ch(3, in_file(AT + 1)));

    to_file(AT, 'F');
    say("file changed: our copy %s, another view %s\n", ch(0, p[0]), ch(1, w[AT]));
    say("back to the file: %d\n", protect((void*)p, REVERT | WRITECOPY) < 0x1000);
    say("reverted: %s%s\n", ch(0, p[0]), ch(1, p[1]));
    protect((void*)p, WRITECOPY);
    p[0] = 'Z';
    say("written: %s, file %s\n", ch(0, p[0]), ch(1, in_file(AT)));
    say("back to the file, read only: %d", protect((void*)p, REVERT | READONLY) < 0x1000);
    say(", %s\n", ch(0, p[0]));

    void* m = VirtualAlloc(0, PAGE, 0x3000, READWRITE);
    say("memory without a file has none to go back to: %d\n", protect(m, REVERT | READONLY) >= 0x1000);

    HANDLE sw = CreateFileMappingW(file, 0, READWRITE, 0, 0, 0);
    volatile char* z = MapViewOfFile(sw, 2, 0, 0, PAGE);
    z[0] = 'S';
    say("a view for writing reaches the file: %s\n", ch(0, in_file(0)));

    // Copy-on-write in a view for writing, and back: only the page that was written is no longer the file's.
    z = MapViewOfFile(sw, 2, 0, 0, 4 * PAGE);
    VirtualProtect((void*)z, 4 * PAGE, WRITECOPY, &n);
    z[PAGE] = 'P';
    show("four pages, the second one written", z);
    show("the second", z + PAGE);
    show("the third", z + 2 * PAGE);
    VirtualProtect((void*)z, 4 * PAGE, READWRITE, &n);
    z[1] = '1', z[PAGE + 1] = '2', z[2 * PAGE + 1] = '3', z[3 * PAGE + 1] = '4';
    say("read-write again, all written: file %s%s%s%s\n", ch(0, in_file(1)), ch(1, in_file(PAGE + 1)), ch(2, in_file(2 * PAGE + 1)),
        ch(3, in_file(3 * PAGE + 1)));
    say("the second page: view %s%s\n", ch(0, z[PAGE]), ch(1, z[PAGE + 1]));

    // A view that was made copy-on-write.
    HANDLE sc = CreateFileMappingW(file, 0, WRITECOPY, 0, 0, 0);
    volatile char* c = MapViewOfFile(sc, 1, 0, 0, 0);
    c[5 * PAGE] = 'C';
    to_file(6 * PAGE, '6');
    say("a copy-on-write view: %s, file %s, its next page follows the file: %s\n", ch(0, c[5 * PAGE]), ch(1, in_file(5 * PAGE)), ch(2, c[6 * PAGE]));

    // The same for a view that can be run.
    HANDLE run = CreateFileW(NAME, 0xE0000000, 3, 0, 3, 0, 0);
    volatile char* x = MapViewOfFile(CreateFileMappingW(run, 0, 0x20, 0, 0, 0), 0x24, 0, 0, 0);
    say("a view to run, copy-on-write, was %x", protect((void*)(x + 7 * PAGE), 0x80));
    x[7 * PAGE] = 'R';
    say(": %s, file %s\n", ch(0, x[7 * PAGE]), ch(1, in_file(7 * PAGE)));
    show("now", x + 7 * PAGE);
    CloseHandle(run);

    two_processes(w);
    CloseHandle(file);
    DeleteFileW(NAME);
    ExitProcess(0);
}
