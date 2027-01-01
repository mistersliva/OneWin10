// Console programs that a program without a console starts, as services do. A phone has no conhost.exe: csrss.exe has the
// console there (conkbd.dll), and nobody sees it. Bits of what a program finds: 1 there is a console, 2 the standard output
// is one, 4 one can write to it; 100: it has run.
// subsystem: windows
// link: kernelbase.dll
#include "conprog.h"

void start(void) {
    say("no flags: %x\n", run(L"c", 0));
    say("a new console: %x\n", run(L"c", NEW_CONSOLE));
    say("no window: %x\n", run(L"c", NO_WINDOW));
    say("detached: %x\n", run(L"c", DETACHED));
    say("the child of a program with a console: %x\n", run(L"g", 0));
    const u32 r = run(L"a", DETACHED);
    say("one without a console: %x; that of its parent, which has none: error %d; its own: %x; a second one: error %d\n", r >> 24,
        r >> 16 & 0xFF, r >> 8 & 0xFF, r & 0xFF);
    say("one that ends with 103: %x\n", run(L"p", DETACHED));
    ExitProcess(0);
}
