// conprog.exe, started with a word that says what it is to do. Its exit code is the answer.
#pragma once
#include "test.h"

IMPORT i32 CreateProcessW(const u16*, u16*, void*, void*, i32, u32, void*, const u16*, void*, void*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT i32 GetExitCodeProcess(HANDLE, u32*);

enum { DETACHED = 8, NEW_CONSOLE = 0x10, NO_WINDOW = 0x08000000 };

static u32 run(const u16* args, u32 flags) {
    static const u16 self[] = L"C:\\t\\conprog.exe ";
    u16 line[64];
    int n = 0;
    for (const u16* p = self; *p; ++p) line[n++] = *p;
    for (const u16* p = args; *p; ++p) line[n++] = *p;
    line[n] = 0;
    u64 startup[13] = {0}, info[3] = {0};
    *(u32*)startup = sizeof startup;
    if (!CreateProcessW(0, line, 0, 0, 0, flags, 0, 0, startup, info)) return 0x80000000 | GetLastError();
    if (WaitForSingleObject((HANDLE)info[0], 10000)) return 0xDEAD;
    u32 code = 0;
    GetExitCodeProcess((HANDLE)info[0], &code);
    return code;
}
