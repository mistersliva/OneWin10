// Asks for a file that nobody may open, by ARGUMENT 1 processes and in ARGUMENT 2 (up to 4000) ways each. Every one of them is
// a line of the list of who is refused a file; run.sh looks at what the log's limits have left of it.
// link: ntdll.dll kernelbase.dll
#include "test.h"

typedef struct { u8 revision, pad; u16 control; const void *owner, *group; void *sacl, *dacl; } Descriptor;
typedef struct { u32 size; void* descriptor; i32 inherit; } Attributes;
typedef struct { u32 size; u32 pad; u64 a[12]; } Startup;
typedef struct { HANDLE process, thread; u32 pid, tid; } ProcessInfo;
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT i32 DeleteFileW(const u16*);
IMPORT i32 CloseHandle(HANDLE);
IMPORT u16* GetCommandLineW(void);
IMPORT i32 CreateProcessW(const u16*, u16*, void*, void*, i32, u32, void*, const u16*, Startup*, ProcessInfo*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT i32 GetExitCodeProcess(HANDLE, u32*);

static const u16 g_path[] = L"C:\\t\\loglimit.txt";

static u32 number(const u16** at) {
    u32 n = 0;
    while (**at && (**at < '0' || **at > '9')) ++*at;
    for (; **at >= '0' && **at <= '9'; ++*at) n = n * 10 + (**at - '0');
    return n;
}

// The two lowest bits are what the owner may do in any case, so from 4 on each is refused.
static u32 ask(u32 ways) {
    static const u32 bits[] = {0x20000, 0x40000, 1, 2, 4, 8, 0x10, 0x20, 0x40, 0x100, 0x10000, 0x80000};
    u32 opened = 0;
    for (u32 i = 4; i < ways + 4; ++i) {
        u32 access = 0;
        for (u32 k = 0; k < 12; ++k) access |= i >> k & 1 ? bits[k] : 0;
        HANDLE h = CreateFileW(g_path, access, 7, 0, 3, 0, 0);
        if (h != (HANDLE)-1) ++opened, CloseHandle(h);
    }
    return opened;
}

void start(void) {
    const u16* at = GetCommandLineW();
    u32 processes = number(&at), ways = number(&at), opened = 0;
    if (!processes) ExitProcess(ask(ways));  // one of them

    static u8 nobody[8] = {2, 0, 8};
    Descriptor sd = {1, 0, 4, 0, 0, 0, nobody};
    Attributes a = {sizeof a, &sd, 0};
    DeleteFileW(g_path);
    HANDLE h = CreateFileW(g_path, 0x40000000, 7, &a, 2, 0, 0);
    if (h == (HANDLE)-1) say("no file: %d\n", GetLastError());
    CloseHandle(h);
    ProcessInfo p[8];
    for (u32 i = 0; i < processes && i < 8; ++i) {
        u16 line[40] = L"C:\\t\\loglimit.exe 0 ";
        u32 n = 20;
        for (u32 unit = 1000; unit; unit /= 10) line[n++] = (u16)('0' + ways / unit % 10);
        Startup si = {sizeof si};
        if (!CreateProcessW(0, line, 0, 0, 0, 0, 0, L"C:\\", &si, &p[i])) say("no process: %d\n", GetLastError());
    }
    for (u32 i = 0; i < processes && i < 8; ++i) {
        u32 code = 0;
        WaitForSingleObject(p[i].process, 60000), GetExitCodeProcess(p[i].process, &code);
        opened += code;
    }
    say("%d of %d opened\n", opened, processes * ways);
    if (!DeleteFileW(g_path)) say("still there: %d\n", GetLastError());
    ExitProcess(0);
}
