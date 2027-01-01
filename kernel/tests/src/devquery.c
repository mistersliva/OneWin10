// Queries for devices (DevCreateObjectQuery, DevGetObjects). There is nothing to find, but whoever asks is told that this
// is all, and can go on.
// link: kernelbase.dll cfgmgr32.dll
#include "test.h"

IMPORT void Sleep(u32);
IMPORT i32 DevCreateObjectQuery(u32, u32, u32, const void*, u32, const void*, void*, void*, HANDLE*);
IMPORT void DevCloseObjectQuery(HANDLE);
IMPORT i32 DevGetObjects(u32, u32, u32, const void*, u32, const void*, u32*, const void**);
IMPORT void DevFreeObjects(u32, const void*);

static volatile i32 g_events, g_state = -1, g_objects;

static void result(HANDLE query, void* context, const u32* data) {
    if (data[0] == 0) g_state = (i32)data[2];
    else __atomic_fetch_add(&g_objects, 1, 5);
    __atomic_fetch_add(&g_events, 1, 5);
}

void start(void) {
    for (u32 updates = 0; updates < 2; ++updates) {  // DevQueryFlagUpdateResults: stay, and tell what changes
        HANDLE query = 0;
        g_events = 0, g_state = -1;
        const i32 e = DevCreateObjectQuery(3, updates, 0, 0, 0, 0, (void*)result, 0, &query);  // devices
        for (int i = 0; i < 100 && !g_events; ++i) Sleep(20);
        Sleep(300);
        say("a query%s: %x, state %d, objects %d, events %d\n", updates ? " with updates" : "", e, g_state, g_objects, g_events);
        DevCloseObjectQuery(query);
        say("  closed\n");
    }
    u32 n = 99;
    const void* all = 0;
    const i32 e = DevGetObjects(3, 0, 0, 0, 0, 0, &n, &all);
    say("all at once: %x, %d objects\n", e, n);
    DevFreeObjects(n, all);
    ExitProcess(0);
}
