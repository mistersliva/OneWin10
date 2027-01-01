// Devices that come and go while others look: four processes make some, switch their interfaces and close them, all the
// time, and are killed at random; one listens, two threads ask and register. Nothing of the dead may be left, and who
// listened before has to hear afterwards.
// Each of the four also listens 20 times: with those of the dead that would soon be more than the session has room for.
// link: kernelbase.dll cfgmgr32.dll ntdll.dll
#include "test.h"

typedef struct { GUID set; u32 id; } Key;
typedef struct { Key key; u32 store; const u16* language; u32 type, size; const void* data; } Property;
typedef struct { u32 op; Property with; } Condition;
typedef struct { u32 type; const u16* id; u32 count; const Property* properties; } Object;
typedef struct { u32 size; const u16 *id, *hardware, *compatible; const GUID* container; u32 can; const u16 *description, *location; const void* sd; } Create;
typedef struct { u32 size, flags, type, reserved; union { GUID cls; u16 id[200]; }; } Filter;
typedef struct { u16 length, room; const u16* text; } Text;
typedef struct { u32 length; HANDLE root; const Text* name; u32 attributes; void *sd, *qos; } Attributes;
typedef struct { HANDLE process, thread; u32 pid, tid; } Child;

IMPORT void Sleep(u32);
IMPORT u64 GetTickCount64(void);
IMPORT int CloseHandle(HANDLE);
IMPORT int DeviceIoControl(HANDLE, u32, const void*, u32, void*, u32, u32*, void*);
IMPORT HANDLE CreateThread(void*, u64, u32 (*)(void*), void*, u32, u32*);
IMPORT HANDLE CreateSemaphoreW(void*, i32, i32, const u16*);
IMPORT int ReleaseSemaphore(HANDLE, i32, i32*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, void*, Child*);
IMPORT int TerminateProcess(HANDLE, u32);
IMPORT const u16* GetCommandLineW(void);
IMPORT i32 SwDeviceCreate(const u16*, const u16*, const Create*, u32, const Property*, void*, void*, HANDLE*);
IMPORT i32 SwDeviceInterfaceRegister(HANDLE, const GUID*, const u16*, u32, const Property*, int, u16**);
IMPORT i32 SwDeviceInterfaceSetState(HANDLE, const u16*, int);
IMPORT void SwDeviceClose(HANDLE);
IMPORT void SwMemFree(void*);
IMPORT u32 CM_Get_Device_Interface_ListW(const GUID*, const u16*, u16*, u32, u32);
IMPORT u32 CM_Register_Notification(const Filter*, void*, void*, HANDLE*);
IMPORT u32 CM_Unregister_Notification(HANDLE);
IMPORT i32 DevCreateObjectQuery(u32, u32, u32, const void*, u32, const void*, void*, void*, HANDLE*);
IMPORT void DevCloseObjectQuery(HANDLE);
IMPORT i32 DevGetObjects(u32, u32, u32, const void*, u32, const void*, u32*, const Object**);
IMPORT void DevFreeObjects(u32, const Object*);
IMPORT i32 NtCreateFile(HANDLE*, u32, const Attributes*, void*, void*, u32, u32, u32, u32, void*, u32);
IMPORT i32 NtQueryWnfStateNameInformation(const u64*, u32, const void*, u32*, u32);

static const GUID kClass = {0x7c1d9b55, 0x3e0f, 0x4c4b, {0x9a, 0x11, 0x5d, 0x2e, 0x86, 0x0c, 0x41, 0xf3}};
static const Condition kOfClass[] = {{2, {{{0x026e516e, 0xb814, 0x414b, {0x83, 0xcd, 0x85, 0x6d, 0x6f, 0xef, 0x48, 0x22}}, 4}, 0, 0, 0xD, 16, &kClass}}};

static volatile i32 g_came, g_added, g_made, g_stop, g_asked, g_wrong, g_states, g_left;

static u32 heard(HANDLE of, void* context, u32 what, const Filter* data, u32 size) {
    if (what == 0) __atomic_fetch_add(&g_came, 1, 5);
    return 0;
}
static void result(HANDLE query, void* context, const u32* data) {
    if (data[0] == 1) __atomic_fetch_add(&g_added, 1, 5);
}
static void made(HANDLE device, i32 e, void* context, const u16* id) { __atomic_store_n(&g_made, e ? -1 : 1, 5); }

static HANDLE make(const u16* id) {
    const Create c = {sizeof c, id, 0, 0, 0, 0, 0, 0, 0};
    HANDLE d = 0;
    g_made = 0;
    if (SwDeviceCreate(u"PNTRACE", u"HTREE\\ROOT\\0", &c, 0, 0, (void*)made, 0, &d)) return 0;
    for (int i = 0; i < 5000 && !g_made; ++i) Sleep(1);
    if (g_made == 1) return d;
    SwDeviceClose(d);
    return 0;
}

static void child(u32 me) {
    HANDLE bad = CreateSemaphoreW(0, 0, 100000, u"devrace-bad"), of;
    const Filter f = {sizeof f, 0, 0, 0, .cls = kClass};
    for (int i = 0; i < 20; ++i)
        if (CM_Register_Notification(&f, 0, (void*)heard, &of)) ReleaseSemaphore(bad, 1, 0);
    for (u32 r = me * 7919 + (u32)GetTickCount64();; r = r * 1664525 + 1013904223) {
        const u16 id[] = {'R', (u16)me, (u16)('a' + (r >> 20) % 3), 0};
        HANDLE d = make(id);  // not if a dead one's is still there
        if (!d) continue;
        u16* path = 0;
        if (SwDeviceInterfaceRegister(d, &kClass, 0, 0, 0, r >> 16 & 1, &path)) ReleaseSemaphore(bad, 1, 0);
        for (u32 i = r >> 24 & 7; path && i; --i)
            if (SwDeviceInterfaceSetState(d, path, i & 1)) ReleaseSemaphore(bad, 1, 0);
        SwMemFree(path);
        SwDeviceClose(d);
    }
}

static u32 ask(void* arg) {
    static u16 names[4096];
    while (!g_stop) {
        u32 n = 0;
        const Object* all = 0;
        if (DevGetObjects(1, 0, 0, 0, 1, kOfClass, &n, &all) || n > 4) __atomic_fetch_add(&g_wrong, 1, 5);
        else DevFreeObjects(n, all);
        if (CM_Get_Device_Interface_ListW(&kClass, 0, names, 4096, 0)) __atomic_fetch_add(&g_wrong, 1, 5);
        __atomic_fetch_add(&g_asked, 1, 5);
    }
    return 0;
}

// The state of a subscription goes with it, also when somebody publishes it at that moment.
static u32 subscribe(void* arg) {
    static const u16 path[] = u"\\Device\\DeviceApi\\CMNotify";
    const Text name = {sizeof path - 2, sizeof path, path};
    const Attributes at = {sizeof at, 0, &name, 0, 0, 0};
    static u8 in[0x3A8];
    Filter* f = (Filter*)(in + 0x208);
    f->size = 0x1A0, f->cls = kClass;
    static u64 states[4096];
    u32 n = 0;
    while (!g_stop && n < 4096) {
        u64 iosb[2], state = 0;
        HANDLE h = 0;
        u32 done = 0;
        if (NtCreateFile(&h, 0x80000000 | 0x100000, &at, iosb, 0, 0, 0, 1, 0x20, 0, 0) || !DeviceIoControl(h, 0x470800, in, sizeof in, &state, 8, &done, 0)) {
            __atomic_fetch_add(&g_wrong, 1, 5);
        } else {
            Sleep(n & 3);
            states[n++] = state;
        }
        CloseHandle(h);
    }
    Sleep(300);
    for (u32 i = 0; i < n; ++i) {
        u32 there = 0;
        NtQueryWnfStateNameInformation(&states[i], 0, 0, &there, 4);
        if (there) __atomic_fetch_add(&g_left, 1, 5);
    }
    g_states = (i32)n;
    return 0;
}

static Child begin(u32 i) {
    u16 line[] = u"C:\\t\\devrace.exe 0";
    line[sizeof line / 2 - 2] = (u16)('0' + i);
    u32 startup[26] = {104};
    Child c = {0};
    if (!CreateProcessW(0, line, 0, 0, 0, 0, 0, 0, startup, &c)) say("no child\n");
    return c;
}
static void end(Child c) {
    TerminateProcess(c.process, 3);
    if (WaitForSingleObject(c.process, 10000)) say("a child does not end\n");
    CloseHandle(c.process), CloseHandle(c.thread);
}

void start(void) {
    const u16* line = GetCommandLineW();
    while (line[1]) ++line;
    if (*line >= '0' && *line <= '3') child(*line);

    HANDLE bad = CreateSemaphoreW(0, 0, 100000, u"devrace-bad"), of = 0, query = 0;
    const Filter f = {sizeof f, 0, 0, 0, .cls = kClass};
    say("listen: %d, ", CM_Register_Notification(&f, 0, (void*)heard, &of));
    say("query: %x\n", DevCreateObjectQuery(1, 1, 0, 0, 1, kOfClass, (void*)result, 0, &query));
    Child c[4];
    for (u32 i = 0; i < 4; ++i) c[i] = begin(i);
    HANDLE t[2] = {CreateThread(0, 0, ask, 0, 0, 0), CreateThread(0, 0, subscribe, 0, 0, 0)};
    u32 killed = 0, r = (u32)GetTickCount64();
    for (; killed < 40; ++killed) {
        r = r * 1664525 + 1013904223;
        Sleep(100 + (r >> 16) % 100);
        const u32 i = r >> 28 & 3;
        end(c[i]);
        c[i] = begin(i);
    }
    for (u32 i = 0; i < 4; ++i) end(c[i]);
    g_stop = 1;
    for (int i = 0; i < 2; ++i)
        if (WaitForSingleObject(t[i], 20000)) say("a thread does not end\n");
    u32 refused = 0;
    while (!WaitForSingleObject(bad, 0)) ++refused;
    say("%d killed; heard of some: %s, asked often: %s, registered often: %s\n", killed, g_came > 10 && g_added > 10 ? "yes" : "no", g_asked > 100 ? "yes" : "no",
        g_states > 100 ? "yes" : "no");
    say("wrong answers %d, refused to the children %d, states left %d of those\n", g_wrong, refused, g_left);

    Sleep(500);
    static u16 names[512];
    u32 n = 99;
    const Object* all = 0;
    const i32 e = DevGetObjects(1, 0, 0, 0, 1, kOfClass, &n, &all);
    say("left: list %d \"%S\", query %x %d\n", CM_Get_Device_Interface_ListW(&kClass, 0, names, 512, 0), names, e, n);
    g_came = g_added = 0;
    HANDLE d = make(u"Last");
    SwDeviceInterfaceRegister(d, &kClass, 0, 0, 0, 1, 0);
    for (int i = 0; i < 250 && !(g_came && g_added); ++i) Sleep(20);
    Sleep(100);
    say("one more device: came %d, query added %d\n", g_came, g_added);
    SwDeviceClose(d);
    DevCloseObjectQuery(query);
    say("end: %d\n", CM_Unregister_Notification(of));
    ExitProcess(0);
}
