// The place where a window takes its input, as the shell makes one for a program's view and the input system asks for it.
// link: kernelbase.dll win32u.dll
#include "test.h"

typedef struct { u32 kind, pad; u64 window, route[5]; } Queue;
typedef struct { u32 size, view; Queue of[4]; } NewSink;  // touch, mouse, pen, others; the later form has a fifth

IMPORT u32 NtUserRegisterSessionPort(HANDLE);
IMPORT u32 NtUserUnregisterSessionPort(void);
IMPORT u32 NtCreateImplicitCompositionInputSink(const NewSink*, HANDLE*);
IMPORT u32 NtQueryCompositionInputQueueAndTransform(HANDLE, u32 which, Queue*, float* matrix);
IMPORT u32 NtQueryCompositionInputIsImplicit(HANDLE, u32*);
IMPORT int CloseHandle(HANDLE);

void start(void) {
    // A number that every process knows has the top bit, and the shell widens it with its sign. An ordinary one stays.
    static const u64 windows[] = {0xffffffff80008003, 0x80008003, 0x10002, 0};
    say("window manager: %d\n", NtUserRegisterSessionPort(0) != 0);
    for (int i = 0; i < 4; ++i) {
        NewSink n = {sizeof n, 7};
        for (int k = 0; k < 4; ++k) n.of[k].kind = windows[i] ? 3 : 0, n.of[k].window = windows[i], n.of[k].route[0] = 0x100000002 + k;
        HANDLE h = 0;
        u32 implicit = 2;
        say("%p: %x", windows[i], NtCreateImplicitCompositionInputSink(&n, &h));
        say(", implicit %x", NtQueryCompositionInputIsImplicit(h, &implicit));
        say(" %d", implicit != 0);
        for (u32 which = 1; which <= 4; ++which) {
            Queue q = {9};
            float m[16] = {0};
            say("; %x", NtQueryCompositionInputQueueAndTransform(h, which, &q, m));
            int same = m[0] == 1 && m[5] == 1 && m[10] == 1 && m[15] == 1 && !m[12];
            say(" kind %d%s", q.kind, same ? "" : " turned");
            if (q.kind) say(" window %p route %p", q.window, q.route[0]);  // without a kind the driver leaves them open
        }
        say("\n");
        CloseHandle(h);
    }
    say("done: %d\n", NtUserUnregisterSessionPort() != 0);
    ExitProcess(0);
}
