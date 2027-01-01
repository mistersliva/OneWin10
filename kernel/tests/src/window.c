// A window: its class, its messages, a timer, its end.
// link: kernelbase.dll minuser.dll
#include "test.h"

typedef i64 (*Proc)(HANDLE, u32, u64, i64);
typedef struct { u32 size, style; Proc proc; i32 extra, window_extra; HANDLE instance, icon, cursor, brush; const u16 *menu, *name; HANDLE small; } Class;
typedef struct { HANDLE window; u32 message; u64 wp; i64 lp; u32 time; i32 x, y; } Message;

IMPORT u16 RegisterClassExW(const Class*);
IMPORT HANDLE CreateWindowExW(u32, const u16*, const u16*, u32, i32, i32, i32, i32, HANDLE, HANDLE, HANDLE, void*);
IMPORT i64 DefWindowProcW(HANDLE, u32, u64, i64);
IMPORT int ShowWindow(HANDLE, int);
IMPORT int GetMessageW(Message*, HANDLE, u32, u32);
IMPORT i64 DispatchMessageW(const Message*);
IMPORT int PostMessageW(HANDLE, u32, u64, i64);
IMPORT void PostQuitMessage(int);
IMPORT u64 SetTimer(HANDLE, u64, u32, void*);
IMPORT int DestroyWindow(HANDLE);
IMPORT int GetWindowRect(HANDLE, i32*);
IMPORT int GetSystemMetrics(int);
IMPORT i64 SendMessageW(HANDLE, u32, u64, i64);

static i64 proc(HANDLE w, u32 m, u64 wp, i64 lp) {
    say("  message %x (%x)\n", m, (u32)wp);
    if (m == 0x401) return 42;
    if (m == 0x113) DestroyWindow(w);  // the timer
    if (m == 2) PostQuitMessage(7);
    return DefWindowProcW(w, m, wp, lp);
}

void start(void) {
    say("screen: %d x %d\n", GetSystemMetrics(0), GetSystemMetrics(1));
    Class k = {sizeof k, 0, proc};
    k.name = L"Test";
    say("class: %s", RegisterClassExW(&k) ? "registered\n" : "failed, ");
    HANDLE w = CreateWindowExW(0, L"Test", L"A window", 0x10CF0000, 10, 20, 300, 200, 0, 0, 0, 0);
    say("window: %s, error %d\n", w ? "made" : "none", w ? 0 : GetLastError());
    if (!w) ExitProcess(1);
    i32 r[4] = {0};
    GetWindowRect(w, r);
    say("rectangle: %d %d %d %d\n", r[0], r[1], r[2], r[3]);
    say("sent: %d\n", (i32)SendMessageW(w, 0x401, 0, 0));
    ShowWindow(w, 5);
    PostMessageW(w, 0x402, 5, 0);
    SetTimer(w, 1, 100, 0);
    Message m;
    int got;
    while ((got = GetMessageW(&m, 0, 0, 0)) > 0) DispatchMessageW(&m);
    say("the end: %d, %d\n", got, (i32)m.wp);
    ExitProcess(0);
}
