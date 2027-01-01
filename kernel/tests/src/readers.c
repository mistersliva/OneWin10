// Four readers of the touch screen at once, each with a manager of its own, while thousands of touches come: whoever hands
// them out and whoever asks for the next must take the kernel's locks in the same order, or all of Windows stands still.
// run.sh sends the lines. Each reader ends when a finger is at 9,9.
// link: kernelbase.dll minuser.dll ntdll.dll
#include "test.h"

typedef struct { u64 status, size; } IoStatus;

IMPORT u32 RIMRegisterForInput(u32, void*, u32, void*, HANDLE, HANDLE, HANDLE, void*, void*, HANDLE*);
IMPORT u32 RIMOnPnpNotification(HANDLE);
IMPORT u32 RIMReadInput(HANDLE, void**, u32, HANDLE, HANDLE*, u32*, IoStatus*);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT HANDLE CreateThread(void*, u64, u32 (*)(void*), void*, u32, u32*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);

static volatile u32 frames[4];

static void on_device(HANDLE m, HANDLE device, u32 what, u32 kind, u32 unknown, u16 usage, u16 page, void* context) {}

static u32 reader(void* which) {
    static u8 rooms[4][0x6F0];
    u8* room = rooms[(u64)which];
    HANDLE manager = 0, from = 0, devices = CreateEventW(0, 0, 0, 0), input = CreateEventW(0, 0, 0, 0);
    RIMRegisterForInput(0x10, 0, 0, 0, devices, CreateEventW(0, 0, 0, 0), CreateEventW(0, 0, 0, 0), 0, on_device, &manager);
    RIMOnPnpNotification(manager);
    for (;;) {
        void* buffer = room;
        IoStatus io = {0};
        u32 type = 0;
        RIMReadInput(manager, &buffer, sizeof rooms[0], input, &from, &type, &io);
        WaitForSingleObject(input, 0xFFFFFFFF);
        ++frames[(u64)which];
        const i32* pixel = (const i32*)(room + 0x60 + 0x30);  // of the first finger of the frame
        if (*(u32*)(room + 0x18) && pixel[0] == 9 && pixel[1] == 9) return 0;
    }
}

void start(void) {
    HANDLE threads[4];
    for (u64 i = 0; i < 4; ++i) threads[i] = CreateThread(0, 0, reader, (void*)i, 0, 0);
    for (int i = 0; i < 4; ++i) {
        if (WaitForSingleObject(threads[i], i ? 1000 : 20000)) say("reader %d STANDS STILL after %d frames\n", i, frames[i]);
        else say("reader %d has seen the last touch\n", i);
    }
    ExitProcess(0);
}
