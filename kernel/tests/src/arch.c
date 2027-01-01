// Which programs the system can run besides ARM64: ARM32. By this DeploymentExt.dll finds MDILBinder.exe in SysArm32.
// link: kernelbase.dll ntdll.dll
#include "test.h"
IMPORT i32 NtQuerySystemInformationEx(u32, const void*, u32, void*, u32, u32*);
IMPORT u32 GetSystemWow64DirectoryW(u16*, u32);

static void ask(const char* what, HANDLE process, u32 room) {
    u32 list[5] = {0xEEEEEEEE, 0xEEEEEEEE, 0xEEEEEEEE, 0xEEEEEEEE, 0xEEEEEEEE}, size = 0;
    i32 s = NtQuerySystemInformationEx(0xB5, &process, sizeof process, list, room, &size);
    say("%s: %x, %d bytes: %x %x %x\n", what, s, size, list[0], list[1], list[2]);
}

void start(void) {
    ask("this process", (HANDLE)-1, 20);
    ask("no process", 0, 20);
    ask("no handle", (HANDLE)0x7770, 20);
    ask("room for one", (HANDLE)-1, 8);
    u16 path[64];
    char text[64];
    u32 n = GetSystemWow64DirectoryW(path, 64);
    for (u32 i = 0; i <= n && i < 64; ++i) text[i] = (char)path[i];
    say("%d: %s\n", n, n && n < 64 ? text : "");
    ExitProcess(0);
}
