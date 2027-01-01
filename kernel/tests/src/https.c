// Whole https requests with WinHTTP, one after the other and from several threads: schannel.dll, and lsass.exe behind it,
// which does the handshakes. The server is tests/https.py, on port N of 127.0.0.1. Built for ARM64 and, as
// arm32/https32.c, for ARM32.
// The 64-bit winhttp.dll asks the connection manager first, the service Wcmsvc, and sends nothing without it (error 1753).
// This drive has it switched off, so that build runs as the system and starts it.
// link: kernelbase.dll winhttp.dll sechost.dll
#include "test.h"
typedef __UINTPTR_TYPE__ uptr;
IMPORT HANDLE WinHttpOpen(const u16*, u32, const u16*, const u16*, u32);
IMPORT HANDLE WinHttpConnect(HANDLE, const u16*, u16, u32);
IMPORT HANDLE WinHttpOpenRequest(HANDLE, const u16*, const u16*, const u16*, const u16*, const u16**, u32);
IMPORT int WinHttpSetOption(HANDLE, u32, void*, u32);
IMPORT int WinHttpSendRequest(HANDLE, const u16*, u32, void*, u32, u32, uptr);
IMPORT int WinHttpReceiveResponse(HANDLE, void*);
IMPORT int WinHttpReadData(HANDLE, void*, u32, u32*);
IMPORT int WinHttpCloseHandle(HANDLE);
IMPORT u16* GetCommandLineW(void);
IMPORT HANDLE CreateThread(void*, uptr, u32 (*)(void*), void*, u32, u32*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int GetExitCodeThread(HANDLE, u32*);
IMPORT void Sleep(u32);
IMPORT HANDLE OpenSCManagerW(const u16*, const u16*, u32);
IMPORT HANDLE OpenServiceW(HANDLE, const u16*, u32);
IMPORT int ChangeServiceConfigW(HANDLE, u32, u32, u32, const u16*, const u16*, u32*, const u16*, const u16*, const u16*, const u16*);
IMPORT int StartServiceW(HANDLE, u32, const u16**);

enum { ASK = 20000, ANSWER = 100000, ROUNDS = 200, THREADS = 4 };
static HANDLE g_session;
static u16 g_port;

// 0: all of the answer came, and it was right. Otherwise the error, or 1.
static u32 request(u32 n, int trust) {
    static const u16 path[] = L"/100000";
    static u8 all[THREADS + 1][ASK];
    u8 body[1024], *asked = all[n / 1000];
    u32 sum = 0, error = 0, got = 0, total = 0;
    for (u32 i = 0; i < ASK; ++i) sum += asked[i] = (u8)(i * n);
    HANDLE c = WinHttpConnect(g_session, L"127.0.0.1", g_port, 0);
    HANDLE r = WinHttpOpenRequest(c, L"POST", path, 0, 0, 0, 0x800000);
    u32 any = 0x3300;  // the certificate may be from anybody, for another name and another time
    if (trust) WinHttpSetOption(r, 31, &any, sizeof any);
    if (!WinHttpSendRequest(r, 0, 0, asked, ASK, ASK, 0) || !WinHttpReceiveResponse(r, 0)) error = GetLastError();
    while (!error) {
        if (!WinHttpReadData(r, body, sizeof body, &got)) error = GetLastError();
        if (!got || error) break;
        for (u32 i = 0; i < got; ++i, ++total)
            if (body[i] != (u8)(total * 7 + (total >> 8) + sum)) error = 1;
    }
    if (!error && total != ANSWER) error = 1;
    WinHttpCloseHandle(r), WinHttpCloseHandle(c);
    return error;
}
static u32 many(void* thread) {
    const u32 t = (u32)(uptr)thread, count = t ? ROUNDS / THREADS : ROUNDS;
    u32 right = 0;
    for (u32 i = 0; i < count; ++i) {
        const u32 e = request(t * 1000 + i, 1);
        if (!e) ++right;
        else if (i - right < 3) say("request %d of thread %d: error %d\n", i, t, e);
    }
    return right;
}

void start(void) {
    const u16* line = GetCommandLineW();
    while (*line) ++line;
    for (u32 ten = 1; line[-1] >= '0' && line[-1] <= '9'; ten *= 10) g_port += (*--line - '0') * ten;
    if (sizeof(void*) == 8) {
        HANDLE service = 0;
        for (int i = 0; i < 600 && !(service = OpenServiceW(OpenSCManagerW(0, 0, 1), L"Wcmsvc", 0x12)); ++i) Sleep(100);
        ChangeServiceConfigW(service, ~0u, 3, ~0u, 0, 0, 0, 0, 0, 0, 0);
        for (int i = 0; i < 300 && !StartServiceW(service, 0, 0) && GetLastError() != 1056; ++i) Sleep(100);  // 1056: it runs
    }
    u32 e;
    for (int i = 0; i < 60; ++i, Sleep(1000)) {  // while Windows starts: no RPC server, or none for this yet
        g_session = WinHttpOpen(L"pocketnt-test", 1, 0, 0, 0);
        if ((e = request(0, 0)) != 1722 && e != 1753) break;
        WinHttpCloseHandle(g_session);
    }
    say("without trust in the certificate: error %d\n", e);
    say("one after the other: %d of %d\n", many(0), ROUNDS);
    HANDLE t[THREADS];
    u32 right = 0, n;
    for (u32 i = 0; i < THREADS; ++i) t[i] = CreateThread(0, 0, many, (void*)(uptr)(i + 1), 0, 0);
    for (u32 i = 0; i < THREADS; ++i) WaitForSingleObject(t[i], 0xFFFFFFFF), n = 0, GetExitCodeThread(t[i], &n), right += n;
    say("from %d threads: %d of %d\n", THREADS, right, ROUNDS);
    WinHttpCloseHandle(g_session);
    ExitProcess(0);
}
