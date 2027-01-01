// Quirks: what Windows does the old way for a package, by the version it was tested with and by the compatibility
// database. What is expected follows from the entries of sysmain.sdb, read by an independent program.
// link: ntdll.dll kernelbase.dll
#include "test.h"
IMPORT u32 QuirkIsEnabledForPackage2(const u16*, HANDLE, u32, u64, u32*);

static void ask(const char* what, const u16* package, u32 quirk, u64 tested, u32 expected) {
    u32 on = 77, r = QuirkIsEnabledForPackage2(package, 0, quirk, tested, &on);
    if (r) say("%s: error %x\n", what, r);
    else say("%s: %s\n", what, on == expected ? "right" : on ? "on" : "off");
}

#define V(a, b, c, d) ((u64)(a) << 48 | (u64)(b) << 32 | (u64)(c) << 16 | (d))
enum { ErrorOverwrite = 0x60004, IgnoreMinimumSize = 0x50004, LegacyActionsMenu = 0x90006 };
#define MICROSOFT L"_8wekyb3d8bbwe"

void start(void) {
    ask("on before 10.0.10508", L"Contoso.App_1.0.0.0_arm64_" MICROSOFT, ErrorOverwrite, V(10, 0, 10240, 0), 1);
    ask("off from then on", L"Contoso.App_1.0.0.0_arm64_" MICROSOFT, ErrorOverwrite, V(10, 0, 15254, 0), 0);
    ask("on for a package in the database", L"Microsoft.Messaging_3.33.12001.0_arm_" MICROSOFT, ErrorOverwrite, V(10, 0, 15254, 0), 1);
    ask("not for that name of another publisher", L"Microsoft.Messaging_3.33.12001.0_arm__cw5n1h2txyewy", ErrorOverwrite, V(10, 0, 15254, 0), 0);
    ask("never on by itself", L"Contoso.App_1.0.0.0_arm64_" MICROSOFT, IgnoreMinimumSize, V(10, 0, 14393, 0), 0);
    ask("up to a version in the database", L"Microsoft.WindowsCalculator_10.1702.312.0_arm_" MICROSOFT, IgnoreMinimumSize, V(10, 0, 14393, 0), 1);
    ask("after that version", L"Microsoft.WindowsCalculator_10.1702.312.0_arm_" MICROSOFT, IgnoreMinimumSize, V(10, 0, 15063, 0), 0);
    ask("on for 6.3", L"Contoso.App_1.0.0.0_arm64_" MICROSOFT, LegacyActionsMenu, V(6, 3, 0, 0), 1);
    ask("off for 6.3 in the database", L"Microsoft.Windows.Photos_16.511.9932.0_arm_" MICROSOFT, LegacyActionsMenu, V(6, 3, 0, 0), 0);
    ExitProcess(0);
}
