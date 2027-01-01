// The states of the Windows Notification Facility: those made to stay are there after a restart, with what they hold, and
// their names are not given to others.
// link: kernelbase.dll ntdll.dll
#include "test.h"

IMPORT i32 NtCreateWnfStateName(u64*, u32, u32, u8, void*, u32, void*);
IMPORT i32 NtUpdateWnfStateData(const u64*, const void*, u32, void*, void*, u32, u32);
IMPORT i32 NtQueryWnfStateData(const u64*, void*, void*, u32*, void*, u32*);
IMPORT i32 NtDeleteWnfStateData(const u64*, void*);
IMPORT i32 NtDeleteWnfStateName(const u64*);
IMPORT i32 RegCreateKeyExW(HANDLE, const u16*, u32, void*, u32, u32, void*, HANDLE*, u32*);
IMPORT i32 RegSetValueExW(HANDLE, const u16*, u32, u32, const void*, u32);
IMPORT i32 RegQueryValueExW(HANDLE, const u16*, u32*, u32*, void*, u32*);
IMPORT i32 RegDeleteValueW(HANDLE, const u16*);
IMPORT const u16* GetCommandLineW(void);

enum { PERMANENT = 1, TEMPORARY = 3, KEEP = 1 };
// One that Windows brings, and whose data stays: WNF_..., a value in Control\Notifications of the image.
static const u64 kWellKnown = 0x0D83063EA3BC2475ull;

static void show(const char* what, u64 name) {
    u32 stamp = 0, data = 0, size = sizeof data;
    i32 s = NtQueryWnfStateData(&name, 0, 0, &stamp, &data, &size);
    say("  %s: %x, %d bytes, %x, change %d\n", what, s, size, data, stamp);
}
static void publish(u64 name, u32 v) { NtUpdateWnfStateData(&name, &v, 4, 0, 0, 0, 0); }

void start(void) {
    HANDLE key;
    u64 kept[2] = {0};  // names that stay: with its data, and without
    u32 n = sizeof kept, how;
    const u16* line = GetCommandLineW();
    int after = 0;
    for (; *line; ++line) after |= line[0] == ' ' && line[1] == 'a';
    RegCreateKeyExW((HANDLE)(u64)0x80000002, L"SOFTWARE\\StatesTest", 0, 0, 0, 0xF013F, 0, &key, &how);
    if (!after) {
        say("made: %x", NtCreateWnfStateName(&kept[0], PERMANENT, 0, KEEP, 0, 4, 0));
        say(", %x\n", NtCreateWnfStateName(&kept[1], PERMANENT, 0, 0, 0, 4, 0));
        publish(kept[0], 0x11), publish(kept[0], 0x22), publish(kept[1], 0x33), publish(kWellKnown, 0x44);
        show("with its data", kept[0]);
        show("without", kept[1]);
        show("one of Windows", kWellKnown);
        RegSetValueExW(key, L"Names", 0, 3, kept, sizeof kept);
        ExitProcess(0);
    }
    RegQueryValueExW(key, L"Names", 0, 0, kept, &n);
    say("after a restart\n");
    show("with its data", kept[0]);
    show("without", kept[1]);
    show("one of Windows", kWellKnown);
    int same = 0;
    for (int i = 0; i < 100; ++i) {
        u64 one = 0;
        NtCreateWnfStateName(&one, i & 1 ? PERMANENT : TEMPORARY, 0, KEEP, 0, 4, 0);
        for (int k = 0; k < 2; ++k) same += ((one ^ kept[k]) >> 11) == 0;
        NtDeleteWnfStateName(&one);
    }
    say("  given to others: %d of 100\n", same);
    say("  cleared: %x", NtDeleteWnfStateData(&kept[0], 0));
    say(", removed: %x, %x\n", NtDeleteWnfStateName(&kept[0]), NtDeleteWnfStateName(&kept[1]));
    show("then", kept[0]);
    NtDeleteWnfStateData(&kWellKnown, 0);
    RegDeleteValueW(key, L"Names");
    ExitProcess(0);
}
