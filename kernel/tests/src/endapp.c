// endapp.exe SECONDS: a tool for tests of the shell by hand. Ends the processes that C:\t\endapp.in names, a line for each:
// "terminate NAME.exe" as another program does it, "crash NAME.exe" by taking the right to run code from the pages where its threads wait for windows and input.
// link: kernelbase.dll ntdll.dll minuser.dll
#include "test.h"

IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int ReadFile(HANDLE, void*, u32, u32*, void*);
IMPORT int CloseHandle(HANDLE);
IMPORT void Sleep(u32);
IMPORT const char* GetCommandLineA(void);
IMPORT HANDLE OpenProcess(u32, int, u32);
IMPORT int TerminateProcess(HANDLE, u32);
IMPORT int VirtualProtectEx(HANDLE, void*, u64, u32, u32*);
extern void *const __imp_GetMessageW, *const __imp_PeekMessageW, *const __imp_MsgWaitForMultipleObjectsEx;  // the DLL's, not our stubs
IMPORT i32 NtQuerySystemInformation(u32, void*, u32, u32*);

static u8 g_all[1 << 20];

static u32 find(const char* name, u32 n) {  // the last one of this name
    u32 pid = 0, got;
    if (NtQuerySystemInformation(5, g_all, sizeof g_all, &got) < 0) return 0;
    for (u8* p = g_all;; p += *(u32*)p) {
        const u16 length = *(u16*)(p + 0x38);
        const u16* s = *(u16**)(p + 0x40);
        u32 i = 0;
        while (i < n && i * 2 < length && (s[i] | 32) == (name[i] | 32)) ++i;
        if (i == n && length == n * 2) pid = *(u32*)(p + 0x50);
        if (!*(u32*)p) return pid;
    }
}

static void end(const char* line, u32 n) {
    u32 at = 0;
    while (at < n && line[at] != ' ') ++at;
    if (at == n) return;
    const u32 pid = find(line + at + 1, n - at - 1);
    HANDLE p = pid ? OpenProcess(0x1FFFFF, 0, pid) : 0;
    u32 ok = 0;
    if (p && line[0] == 't') ok = (u32)TerminateProcess(p, 1);
    if (p && line[0] == 'c') {  // the code of a DLL is at the same place in every process
        u32 old;
        void* const waits[] = {__imp_GetMessageW, __imp_PeekMessageW, __imp_MsgWaitForMultipleObjectsEx};
        for (int i = 0; i < 3; ++i) ok |= (u32)VirtualProtectEx(p, waits[i], 4, 2, &old);
        if (!ok) say("error %d ", GetLastError());
    }
    put(line, n);
    say(": process %d, %s\n", pid, ok ? "done" : "FAILED");
    if (p) CloseHandle(p);
}

void start(void) {
    static char text[4096];
    u32 seconds = 0, seen = 0, got;
    for (const char* s = GetCommandLineA(); *s; ++s) seconds = *s >= '0' && *s <= '9' ? seconds * 10 + (u32)(*s - '0') : 0;
    for (const u32 begin = GetTickCount(); GetTickCount() - begin < seconds * 1000; Sleep(200)) {
        HANDLE f = CreateFileW(L"C:\\t\\endapp.in", 0x80000000, 7, 0, 3, 0, 0);
        if (f == (HANDLE)-1) continue;
        if (!ReadFile(f, text, sizeof text, &got, 0)) got = 0;
        CloseHandle(f);
        if (got < seen) seen = 0;
        for (u32 i = seen; i < got; ++i)
            if (text[i] == '\n') end(text + seen, i - seen), seen = i + 1;
    }
    ExitProcess(0);
}
