// Console programs for console.c: what they find, and what those find that they start.
// link: kernelbase.dll
#include "conprog.h"

IMPORT u16* GetCommandLineW(void);
IMPORT u32 GetConsoleOutputCP(void);
IMPORT i32 GetConsoleMode(HANDLE, u32*);
IMPORT i32 WriteConsoleW(HANDLE, const void*, u32, u32*, void*);
IMPORT i32 AllocConsole(void);
IMPORT i32 FreeConsole(void);
IMPORT i32 AttachConsole(u32);

// What a program finds, in bits: 1 there is a console, 2 the standard output is one, 4 one can write to it
static u32 found(void) {
    u32 bits = GetConsoleOutputCP() ? 1 : 0, mode, done = 0;
    HANDLE out = GetStdHandle((u32)-11);
    if (GetConsoleMode(out, &mode)) bits |= 2;
    if (WriteConsoleW(out, L"hello\r\n", 7, &done, 0) && done == 7) bits |= 4;
    return bits;
}

static u32 word(void) {
    const u16* p = GetCommandLineW();
    u32 last = 0;
    for (; *p; ++p) if (p[0] == ' ' && p[1]) last = p[1];
    return last;
}

void start(void) {
    switch (word()) {
        case 'c': ExitProcess(0x100 | found());  // a program with a console, or not
        case 'g': ExitProcess(run(L"c", 0));     // one whose child takes over its console
        case 'p': ExitProcess(0x103);            // STATUS_PENDING, STILL_ACTIVE: it has ended all the same
        case 'a': {                              // one that has none and gets itself one, twice
            const u32 before = found(), parent = AttachConsole((u32)-1) ? 0xFF : GetLastError();
            const u32 got = AllocConsole() ? found() : GetLastError(), again = AllocConsole() ? 0xFF : GetLastError();
            FreeConsole();
            ExitProcess(before << 24 | parent << 16 | got << 8 | again);
        }
    }
    ExitProcess(1);
}
