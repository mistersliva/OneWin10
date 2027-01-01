// The phone's keyboard and its buttons, as ISM.dll in dwm.exe reads them: every press of a key, the repetitions while it is
// held, and its release, once each; and of the buttons which are held, from their HID reports. With "late": a reader that
// comes when more has happened than is kept. run.sh sends the lines.
// link: hid.dll kernelbase.dll minuser.dll ntdll.dll
#include "test.h"

typedef struct { u16 unit, scan, flags, reserved; u32 extra; } Key;  // KEYBOARD_INPUT_DATA
typedef struct { u64 status, size; } IoStatus;

IMPORT u32 RIMRegisterForInput(u32, void*, u32, void*, HANDLE, HANDLE, HANDLE, void*, void*, HANDLE*);
IMPORT u32 RIMUnregisterForInput(HANDLE);
IMPORT u32 RIMOnPnpNotification(HANDLE);
IMPORT u32 RIMReadInput(HANDLE, void**, u32, HANDLE, HANDLE*, u32*, IoStatus*);
IMPORT u32 RIMGetDevicePreparsedData(HANDLE, HANDLE, void*, u32*);
IMPORT u32 HidP_GetCaps(void*, u16*);
IMPORT u32 HidP_GetUsages(u32, u16, u16, u16*, u32*, void*, void*, u32);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT void Sleep(u32);
IMPORT const u16* GetCommandLineW(void);

static HANDLE manager, keyboard, buttons, input;
static u8 room[0x78], description[0x200];
static u16 caps[32];  // HIDP_CAPS: usage, page, bytes of a report, ...

static void on_device(HANDLE m, HANDLE device, u32 what, u32 kind, u32 unknown, u16 usage, u16 page, void* context) {
    say("told: event %d, kind %d, usage %x of page %x\n", what, kind, usage, page);
    if (kind == 1) keyboard = device;
    else buttons = device;
}

static void show(HANDLE from, u32 type, u32 bytes) {
    if (from == keyboard && type == 2 && bytes && bytes % sizeof(Key) == 0) {
        for (const Key* k = (const Key*)room; bytes; ++k, bytes -= sizeof(Key)) say(" %s%x%s", k->flags & 2 ? "e0-" : "", k->scan, k->flags & 1 ? "^" : "");
        return;
    }
    if (from != buttons || type != 0x20 || !bytes || bytes % caps[2]) {
        say("WRONG: %d bytes, type %x\n", bytes, type);
        return;
    }
    for (u32 at = 0; at < bytes; at += caps[2]) {
        u16 usages[20];
        u32 count = 20, s = HidP_GetUsages(0, 0xC, 0, usages, &count, description, room + at, caps[2]);
        if (s != 0x110000) say("usages: %x\n", s);
        say(" [");
        for (u32 i = 0; i < count; ++i) say(i ? " %x" : "%x", usages[i]);
        say("]");
    }
}

// Until nothing comes for `patience` ms.
static void read_keys(u32 patience) {
    for (;;) {
        void* buffer = room;
        IoStatus io = {0};
        HANDLE from = 0;
        u32 type = 0, s = RIMReadInput(manager, &buffer, sizeof room, input, &from, &type, &io);
        if (s != 0x103) say("read: %x\n", s);
        if (WaitForSingleObject(input, patience)) {  // the read goes on waiting
            say("\n");
            return;
        }
        if ((u32)io.status) say("WRONG: status %x\n", (u32)io.status);
        show(from, type, (u32)io.size);
    }
}

void start(void) {
    const u16* line = GetCommandLineW();
    while (line[1]) ++line;
    const int late = line[0] == 'e' && line[-1] == 't';  // "late"
    static const u16 usages[] = {5, 0xD, 1, 0xC};        // a touchpad, which there is not, and the buttons, each with its page
    HANDLE devices = CreateEventW(0, 0, 0, 0);
    input = CreateEventW(0, 0, 0, 0);
    u32 s = RIMRegisterForInput(2 | 0x20, 0, 2, usages, devices, CreateEventW(0, 0, 0, 0), CreateEventW(0, 0, 0, 0), 0, on_device, &manager);
    say("register: %x, a device: %d\n", s, WaitForSingleObject(devices, 2000) == 0);
    say("notification: %x\n", RIMOnPnpNotification(manager));
    u32 size = 0;
    s = RIMGetDevicePreparsedData(manager, buttons, 0, &size);
    say("description: %x, %d bytes", s, size);
    s = RIMGetDevicePreparsedData(manager, buttons, description, &size);
    say(", %x", s);
    s = HidP_GetCaps(description, caps);
    say("; caps %x: usage %x of page %x, reports of %d bytes\n", s, caps[0], caps[1], caps[2]);
    if (late) Sleep(6000);
    read_keys(4000);
    say("end: %x\n", RIMUnregisterForInput(manager));
    ExitProcess(0);
}
