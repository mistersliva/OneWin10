// A program that is linked with kernel32.dll and version.dll, as most code that was not made for phones is. They are in
// System32\forwarders only, where ntdll looks if the kernel tells it to (Control\OneCore\OCFW_Enabled, an image of a phone).
// link: forwarders/kernel32.dll forwarders/version.dll kernelbase.dll
#include "test.h"
IMPORT int lstrlenW(const u16*);                         // kernel32
IMPORT u32 GetFileVersionInfoSizeW(const u16*, u32*);    // version
IMPORT HANDLE GetModuleHandleW(const u16*);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT HANDLE LoadLibraryExW(const u16*, HANDLE, u32);

static void where(const u16* name) {
    u16 path[260] = {0};
    HANDLE m = LoadLibraryExW(name, 0, 0);
    if (!m) { say("%S: not there, %d\n", name, GetLastError()); return; }
    GetModuleFileNameW(m, path, 260);
    say("%S: %S\n", name, path);
}

void start(void) {
    say("a string of %d\n", lstrlenW(u"kernel32"));
    say("a version: %d\n", GetFileVersionInfoSizeW(u"C:\\Windows\\System32\\kernelbase.dll", 0) != 0);
    where(u"kernel32.dll");
    where(u"shell32.dll");
    where(u"gdi32.dll");  // in System32 as well, which comes first
    where(u"nosuch.dll");
    ExitProcess(0);
}
