// The touch screen as ISM.dll in dwm.exe reads it: registers for touch, is told of the device, asks for what ISM asks
// for, and prints the frames that come in. run.sh sends the lines while this runs. Ends when a finger touches at 9,9.
// link: kernelbase.dll minuser.dll hid.dll ntdll.dll
#include "test.h"

typedef struct { i32 x, y; } Point;
typedef struct {
    u64 unknown0;
    u16 pointer, unknown1[3];
    u32 type, id, frame, flags;
    HANDLE device, window;
    Point pixel, himetric, pixel_raw, himetric_raw;
    u32 time, history, data, keys;
    u64 counter;
    u32 button, pad, touch[2];
    i32 area[8];
    u32 orientation, pressure, unknown2[2];
} Contact;  // 0xA8 bytes
typedef struct {
    u64 unknown0[3];
    u32 count, unknown1[6], all_up, id, time;
    u64 counter, unknown2[2];
    Contact* contacts;
} Frame;  // 0x60 bytes
typedef struct { u32 what, pad; u64 monitor; u16 ids[4]; u64 room; } Properties;
typedef struct { u64 status, size; } IoStatus;

IMPORT u32 RIMRegisterForInput(u32, void*, u32, void*, HANDLE, HANDLE, HANDLE, void*, void*, HANDLE*);
IMPORT u32 RIMUnregisterForInput(HANDLE);
IMPORT u32 RIMOnPnpNotification(HANDLE);
IMPORT u32 RIMReadInput(HANDLE, void**, u32, HANDLE, HANDLE*, u32*, IoStatus*);
IMPORT u32 RIMGetDeviceProperties(HANDLE, HANDLE, void*);
IMPORT u32 RIMGetDevicePreparsedData(HANDLE, HANDLE, void*, u32*);
IMPORT u32 RIMGetPhysicalDeviceRect(HANDLE, HANDLE, i32*);
IMPORT u32 HidP_GetCaps(void*, u16*);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);

static HANDLE manager, touch_screen;
static int told;

static void on_device(HANDLE m, HANDLE device, u32 what, u32 kind, u32 unknown, u16 usage, u16 page, void* context) {
    say("told: event %d, kind %d, usage %x of page %x, context %x, manager %s\n", what, kind, usage, page, context,
        m == manager ? "right" : "WRONG");
    touch_screen = device;
    ++told;
}

static void look(void) {
    static u8 data[4096];
    static u16 caps[32], name[256];
    Properties p = {0};
    u32 size = 0, s = RIMGetDeviceProperties(manager, touch_screen, &p);
    say("properties: %x, type %d, on a monitor: %d\n", s, p.what, p.monitor != 0);
    struct { u32 what, pad, count, pad2; u16* name; } n = {4, 0, 256, 0, name};
    s = RIMGetDeviceProperties(manager, touch_screen, &n);
    say("name: %x %S\n", s, name);
    s = RIMGetDevicePreparsedData(manager, touch_screen, 0, &size);
    say("description: %x, %d bytes; ", s, size);
    s = RIMGetDevicePreparsedData(manager, touch_screen, data, &size);
    say("%x, ", s);
    s = HidP_GetCaps(data, caps);
    say("hid.dll: %x, usage %x of page %x\n", s, caps[0], caps[1]);
    i32 r[4] = {0};
    s = RIMGetPhysicalDeviceRect(manager, touch_screen, r);
    say("size: %x, %d x %d mm/100\n", s, r[2] - r[0], r[3] - r[1]);
    say("no such device: %x\n", RIMGetDeviceProperties(manager, manager, &p));
}

void start(void) {
    static u8 room[0x6F0];
    HANDLE devices = CreateEventW(0, 0, 0, 0), input = CreateEventW(0, 0, 0, 0), from = 0;
    u32 s = RIMRegisterForInput(0x10, 0, 0, 0, devices, CreateEventW(0, 0, 0, 0), CreateEventW(0, 0, 0, 0), (void*)0x77, on_device, &manager);
    say("register: %x, a device: %d\n", s, WaitForSingleObject(devices, 2000) == 0);
    say("notification: %x\n", RIMOnPnpNotification(manager));
    say("again: %x, told %d times\n", RIMOnPnpNotification(manager), told);
    look();

    u32 first = 0, before = 0, type = 0;
    for (int done = 0; !done;) {
        void* buffer = room;
        IoStatus io = {0};
        s = RIMReadInput(manager, &buffer, sizeof room, input, &from, &type, &io);
        if (s != 0x103) say("read: %x\n", s);
        s = RIMReadInput(manager, &buffer, sizeof room, input, &from, &type, &io);
        if (s) say("a second read: %x\n", s);
        if (WaitForSingleObject(input, 10000)) { say("nothing came\n"); break; }
        const Frame* f = buffer;
        if ((u32)io.status || io.size != sizeof *f + f->count * sizeof(Contact) || from != touch_screen || type != 0x10)
            say("WRONG: status %x, %d bytes, type %x\n", (u32)io.status, (u32)io.size, type);
        say("frame %d%s:", f->id - before, f->all_up ? ", all up" : "");  // 1 more than the last one
        before = f->id;
        for (u32 i = 0; i < f->count; ++i) {
            const Contact* k = &f->contacts[i];
            if (!first) first = k->id;
            say(" [%d %x %d,%d%s]", k->id - first, k->flags, k->pixel_raw.x, k->pixel_raw.y,
                k->type == 2 && k->pointer == k->id && k->device == from && k->counter == f->counter ? "" : " WRONG");
            done |= k->pixel_raw.x == 9 && k->pixel_raw.y == 9;
        }
        say("\n");
    }
    say("end: %x\n", RIMUnregisterForInput(manager));
    ExitProcess(0);
}
