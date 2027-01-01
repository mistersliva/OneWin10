// Devices that programs make themselves (SwDeviceCreate): what others find of them, and who hears that they come and go.
// "devices child" makes one and waits to be killed; that of "devices stayed" stays.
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

IMPORT void Sleep(u32);
IMPORT int CloseHandle(HANDLE);
IMPORT int DeviceIoControl(HANDLE, u32, const void*, u32, void*, u32, u32*, void*);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, void*, void*);
IMPORT int TerminateProcess(HANDLE, u32);
IMPORT const u16* GetCommandLineW(void);
IMPORT i32 SwDeviceCreate(const u16*, const u16*, const Create*, u32, const Property*, void*, void*, HANDLE*);
IMPORT i32 SwDeviceInterfaceRegister(HANDLE, const GUID*, const u16*, u32, const Property*, int, u16**);
IMPORT i32 SwDeviceInterfaceSetState(HANDLE, const u16*, int);
IMPORT i32 SwDevicePropertySet(HANDLE, u32, const Property*);
IMPORT void SwDeviceClose(HANDLE);
IMPORT i32 SwDeviceSetLifetime(HANDLE, i32);
IMPORT i32 SwDeviceGetLifetime(HANDLE, i32*);
IMPORT u32 CM_Get_Device_Interface_List_SizeW(u32*, const GUID*, const u16*, u32);
IMPORT u32 CM_Get_Device_Interface_ListW(const GUID*, const u16*, u16*, u32, u32);
IMPORT u32 CM_Get_Device_Interface_PropertyW(const u16*, const Key*, u32*, void*, u32*, u32);
IMPORT u32 CM_Set_Device_Interface_PropertyW(const u16*, const Key*, u32, const void*, u32, u32);
IMPORT u32 CM_Locate_DevNodeW(u32*, const u16*, u32);
IMPORT u32 CM_Get_DevNode_PropertyW(u32, const Key*, u32*, void*, u32*, u32);
IMPORT u32 CM_Register_Notification(const Filter*, void*, void*, HANDLE*);
IMPORT u32 CM_Unregister_Notification(HANDLE);
IMPORT i32 DevCreateObjectQuery(u32, u32, u32, const void*, u32, const void*, void*, void*, HANDLE*);
IMPORT void DevCloseObjectQuery(HANDLE);
IMPORT i32 DevGetObjects(u32, u32, u32, const void*, u32, const void*, u32*, const Object**);
IMPORT void DevFreeObjects(u32, const Object*);
IMPORT i32 NtCreateFile(HANDLE*, u32, const Attributes*, void*, void*, u32, u32, u32, u32, void*, u32);
IMPORT i32 NtQueryWnfStateData(const u64*, void*, void*, u32*, void*, u32*);

static const GUID kClass = {0x7c1d9b52, 0x3e0f, 0x4c4b, {0x9a, 0x11, 0x5d, 0x2e, 0x86, 0x0c, 0x41, 0xf3}};
static const GUID kOther = {0x7c1d9b53, 0x3e0f, 0x4c4b, {0x9a, 0x11, 0x5d, 0x2e, 0x86, 0x0c, 0x41, 0xf3}};
static const Key kMine = {{0x7c1d9b54, 0x3e0f, 0x4c4b, {0x9a, 0x11, 0x5d, 0x2e, 0x86, 0x0c, 0x41, 0xf3}}, 2};
static const Key kEnumerator = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 24};
static const Key kClassKey = {{0x026e516e, 0xb814, 0x414b, {0x83, 0xcd, 0x85, 0x6d, 0x6f, 0xef, 0x48, 0x22}}, 4};
static const Key kEnabled = {{0x026e516e, 0xb814, 0x414b, {0x83, 0xcd, 0x85, 0x6d, 0x6f, 0xef, 0x48, 0x22}}, 3};
static const Key kInstance = {{0x78c34fc8, 0x104a, 0x4aca, {0x9e, 0xa4, 0x52, 0x4d, 0x52, 0x99, 0x6e, 0x57}}, 256};

static volatile i32 g_came, g_went, g_made, g_device;
static volatile i32 g_added, g_changed, g_removed, g_complete, g_new_values;

static void made(HANDLE device, i32 result, void* context, const u16* id) {
    say("  made: %x %S\n", result, id);
    __atomic_store_n(&g_made, 1, 5);
}
static u32 heard(HANDLE of, void* context, u32 what, const Filter* data, u32 size) {
    if (what == 0) __atomic_fetch_add(&g_came, 1, 5);
    else if (what == 1) __atomic_fetch_add(&g_went, 1, 5);
    else __atomic_fetch_or(&g_device, 1 << what, 5);
    return 0;
}
static void result(HANDLE query, void* context, const u32* data) {
    if (data[0] == 0) __atomic_store_n(&g_complete, 1, 5);
    else __atomic_fetch_add(data[0] == 1 ? &g_added : data[0] == 2 ? &g_changed : &g_removed, 1, 5);
}
static void of_devices(HANDLE query, void* context, const u32* data) {
    if (data[0] == 2) __atomic_fetch_add(&g_new_values, 1, 5);
}
// Until it has the value, 5 s at most, and then a little longer: it must not go past it.
static i32 settle(volatile i32* n, i32 want) {
    for (int i = 0; i < 250 && *n < want; ++i) Sleep(20);
    Sleep(100);
    return *n;
}
static HANDLE make(const u16* id) {
    static const u32 number = 7;
    const Property p = {kMine, 0, 0, 7, 4, &number};
    const Create c = {sizeof c, id, u"TEST\\device\0", 0, 0, 0, u"A device for the test", 0, 0};
    HANDLE device = 0;
    g_made = 0;
    const i32 e = SwDeviceCreate(u"PNTTEST", u"HTREE\\ROOT\\0", &c, 1, &p, (void*)made, 0, &device);
    if (e) { say("  not made: %x\n", e); return 0; }
    settle(&g_made, 1);
    return device;
}
static void list(const char* when) {
    u32 n = 0;
    u16 names[512] = {0};
    CM_Get_Device_Interface_List_SizeW(&n, &kClass, 0, 0);
    const u32 e = CM_Get_Device_Interface_ListW(&kClass, 0, names, 512, 0);
    say("  list %s: %d, %d characters, %S\n", when, e, n, names);
}
static void ask(const char* what, u32 type, const Condition* c, u32 n) {
    u32 found = 99;
    const Object* all = 0;
    const Key want[2] = {kMine, kInstance};
    struct { Key key; u32 store; const u16* language; } keys[2] = {{want[0]}, {want[1]}};
    const i32 e = DevGetObjects(type, 0, 2, keys, n, c, &found, &all);
    say("  %s: %x, %d", what, e, found);
    if (!e && found) {
        say(", %S", all[0].id);
        if (all[0].count == 2 && all[0].properties[0].type == 7) say(", %d", *(const u32*)all[0].properties[0].data);
        if (all[0].count == 2 && all[0].properties[1].type == 0x12) say(", %S", all[0].properties[1].data);
    }
    say("\n");
    DevFreeObjects(found, all);
}

// What the session's lock is held for has its limits.
static void limits(void) {
    static Condition many[129];
    static struct { Key key; u32 store; const u16* language; } keys[129];
    const u32 four = 4;
    for (u32 i = 0; i < 129; ++i) many[i] = (Condition){0x10002, {kMine, 0, 0, 7, 4, &four}}, keys[i].key = kMine, keys[i].key.id = 100 + i;
    u32 found = 0;
    const Object* all = 0;
    say("limits: 128 conditions %x", DevGetObjects(3, 0, 128, keys, 128, many, &found, &all));
    say(", %d found; ", found);
    DevFreeObjects(found, all);
    say("129 conditions %x, ", DevGetObjects(3, 0, 0, 0, 129, many, &found, &all));
    say("129 properties %x\n", DevGetObjects(3, 0, 129, keys, 0, 0, &found, &all));
    static HANDLE h[80];
    const Filter f = {sizeof f, 0, 0, 0, .cls = kOther};
    u32 n = 0, c = 0;
    while (n < 80 && !(c = CM_Register_Notification(&f, 0, (void*)heard, &h[n]))) ++n;
    say("  one process may listen %d times more, then: %d; ", n, c);
    while (n) c |= CM_Unregister_Notification(h[--n]);
    c = CM_Register_Notification(&f, 0, (void*)heard, &h[0]);
    say("and after they have ended: %d %d\n", c, CM_Unregister_Notification(h[0]));
}

// The requests themselves, so that nothing fetches in between.
static u32 fetch(HANDLE h, u32 room) {
    static u32 b[256];
    u32 done = 0;
    if (!DeviceIoControl(h, 0x470804, 0, 0, b, room, &done, 0)) { say("  room for %d: error %d\n", room, GetLastError()); return 0; }
    say("  room for %d: %d bytes, %d of them", room, done, b[0]);
    for (u32 i = 0, at = 1; i < b[0]; ++i, at += b[at] / 4) say(", %S", (u16*)(b + at + 13));
    say("\n");
    return done;
}
static u32 waiting(u64 state) {
    u32 stamp = 0, bytes = 0, size = 4;
    NtQueryWnfStateData(&state, 0, 0, &stamp, &bytes, &size);
    say("  the state says %d bytes, change %d\n", size ? bytes : 0, stamp);
    return bytes;
}
static void requests(void) {
    static const u16 path[] = u"\\Device\\DeviceApi\\CMNotify";
    const Text name = {sizeof path - 2, sizeof path, path};
    const Attributes at = {sizeof at, 0, &name, 0, 0, 0};
    u64 iosb[2], state = 0;
    HANDLE h = 0;
    i32 e = NtCreateFile(&h, 0x80000000 | 0x100000, &at, iosb, 0, 0, 0, 1, 0x20, 0, 0);
    static u8 in[0x3A8];
    Filter* f = (Filter*)(in + 0x208);
    f->size = 0x1A0, f->cls = kClass;
    u32 done = 0;
    const int ok = DeviceIoControl(h, 0x470800, in, sizeof in, &state, 8, &done, 0);
    say("requests: open %x, register %d, %d bytes, a state %s\n", e, ok, done, state ? "with a name" : "without a name");
    fetch(h, 256);  // nothing yet
    HANDLE d = make(u"Two");
    u16* one = 0;
    SwDeviceInterfaceRegister(d, &kClass, u"a", 0, 0, 1, &one);
    const u32 first = waiting(state);
    SwDeviceInterfaceRegister(d, &kClass, u"b", 0, 0, 1, &one);
    SwDeviceInterfaceRegister(d, &kOther, u"c", 0, 0, 1, &one);  // not of the class
    waiting(state);
    fetch(h, 64);
    fetch(h, first);
    waiting(state);
    fetch(h, 1024);
    fetch(h, 1024);
    say("  unknown request: %d\n", DeviceIoControl(h, 0x470820, 0, 0, 0, 0, &done, 0));
    say("  end: %d\n", DeviceIoControl(h, 0x47080C, 0, 0, 0, 0, &done, 0));
    SwDeviceClose(d);
    waiting(state);
    CloseHandle(h);
}

void start(void) {
    const u16* line = GetCommandLineW();
    u32 n = 0;
    while (line[n]) ++n;
    if (n > 5 && line[n - 1] == 'd') {
        const int stays = line[n - 2] == 'e';
        HANDLE d = make(stays ? u"Stayed" : u"Child");
        if (stays) SwDeviceSetLifetime(d, 1);
        SwDeviceInterfaceRegister(d, &kClass, 0, 0, 0, 1, 0);
        Sleep(30000);
        ExitProcess(0);
    }
    requests();

    Filter f = {sizeof f, 0, 0, 0, .cls = kClass}, of_device = {sizeof f, 0, 2, 0, .id = u"SWD\\PNTTEST\\One"}, none = {sizeof f, 0, 0, 0, .cls = kOther};
    HANDLE of_class = 0, of_one = 0, of_other = 0, query = 0;
    say("listen: %d", CM_Register_Notification(&f, 0, (void*)heard, &of_class));
    say(" %d", CM_Register_Notification(&of_device, 0, (void*)heard, &of_one));
    say(" %d\n", CM_Register_Notification(&none, 0, (void*)heard, &of_other));
    const Condition mine[] = {{2, {kClassKey, 0, 0, 0xD, 16, &kClass}}};
    const i32 q = DevCreateObjectQuery(1, 1, 0, 0, 1, mine, (void*)result, 0, &query);
    settle(&g_complete, 1);
    say("a query that stays: %x, complete %d, found %d\n", q, g_complete, g_added);

    HANDLE d = make(u"One");
    if (!d) ExitProcess(1);
    settle(&g_device, 1 << 8);
    say("  heard of the device: %x\n", g_device);
    list("before");
    u16* path = 0;
    const u32 seven = 7;
    const Property p = {kMine, 0, 0, 7, 4, &seven};
    i32 e = SwDeviceInterfaceRegister(d, &kClass, u"part", 1, &p, 1, &path);
    say("  interface: %x %S\n", e, path);
    say("  came %d, went %d; query: %d added\n", settle(&g_came, 1), g_went, settle(&g_added, 1));
    list("after");

    u8 data[256];
    u32 type = 0, size = sizeof data;
    u32 c = CM_Get_Device_Interface_PropertyW(path, &kMine, &type, data, &size, 0);
    say("  property: %d, type %x, %d bytes, %d\n", c, type, size, *(u32*)data);
    size = 0;
    c = CM_Get_Device_Interface_PropertyW(path, &kInstance, &type, 0, &size, 0);
    say("  one without room: %d, type %x, needs %d\n", c, type, size);
    const u32 eight = 8;
    c = CM_Set_Device_Interface_PropertyW(path, &kMine, 7, &eight, 4, 0);
    say("  set: %d; query: %d changed\n", c, settle(&g_changed, 1));
    Key unknown = kMine;
    unknown.id = 99;
    size = sizeof data;
    say("  one that is not there: %d\n", CM_Get_Device_Interface_PropertyW(path, &unknown, &type, data, &size, 0));
    u32 node = 0;
    c = CM_Locate_DevNodeW(&node, u"swd\\pnttest\\one", 0);
    size = sizeof data;
    e = (i32)CM_Get_DevNode_PropertyW(node, &kEnumerator, &type, data, &size, 0);
    say("  the device by its name: %d, enumerator %d %S\n", c, e, data);

    const u8 yes = 0xFF;
    const Condition two[] = {{2, {kClassKey, 0, 0, 0xD, 16, &kClass}}, {2, {kEnabled, 0, 0, 0x11, 1, &yes}}};
    ask("interfaces of the class", 1, two, 2);
    const Condition unlike[] = {{2, {kClassKey, 0, 0, 0xD, 16, &kClass}}, {0x10002, {kEnabled, 0, 0, 0x11, 1, &yes}}};
    ask("those not enabled", 1, unlike, 2);
    const Condition device[] = {{0x20002, {kEnumerator, 0, 0, 0x12, 8, u"swd"}}};
    ask("devices, without regard to case", 3, device, 1);
    const Condition either[] = {{0x300000}, {2, {kEnumerator, 0, 0, 0x12, 8, u"no!"}}, {9, {kEnumerator, 0, 0, 0x12, 6, u"SW"}}, {0x400000}, {1, {kMine}}};
    ask("one of two, and a property", 3, either, 5);
    const Condition big[] = {{3, {kMine, 0, 0, 7, 4, &eight}}};
    ask("a number that is too large", 3, big, 1);

    e = SwDeviceInterfaceSetState(d, path, 0);
    say("disabled: %x, went %d; ", e, settle(&g_went, 1));
    say("query: %d changed\n", settle(&g_changed, 2));
    list("now");
    HANDLE again = 0;
    const Create same = {sizeof same, u"one", 0, 0, 0, 0, 0, 0, 0};
    e = SwDeviceCreate(u"PNTTEST", u"HTREE\\ROOT\\0", &same, 0, 0, (void*)made, 0, &again);
    say("the same device again: %s\n", e ? "refused" : "made");
    if (!e) Sleep(300), SwDeviceClose(again);
    SwDeviceInterfaceSetState(d, path, 1);
    settle(&g_came, 2);
    SwDeviceClose(d);
    say("closed: went %d; query: %d removed; ", settle(&g_went, 2), settle(&g_removed, 1));
    say("of the device %x\n", settle(&g_device, 1 << 9));

    // Another process' device: heard of here, and gone when that is killed, if it does not have the lifetime of its parent.
    for (int stays = 0; stays < 2; ++stays) {
        u16 self[300];
        memcpy(self, line, n * 2 + 2);
        memcpy(self + n, stays ? u" stayed" : u" child", stays ? 16 : 14);
        u32 startup[26] = {104};
        struct { HANDLE process, thread; u32 pid, tid; } child;
        g_came = g_went = 0;
        if (CreateProcessW(0, self, 0, 0, 1, 0, 0, 0, startup, &child)) {
            say("a child's device: came %d", settle(&g_came, 1));
            TerminateProcess(child.process, 3);
            say(", killed: went %d\n", stays ? (Sleep(500), g_went) : settle(&g_went, 1));
        }
        list("then");
    }
    HANDLE values = 0;
    const u32 seven_again = 7;
    const Condition sevens[] = {{2, {kMine, 0, 0, 7, 4, &seven_again}}};
    DevCreateObjectQuery(3, 1, 0, 0, 1, sevens, (void*)of_devices, 0, &values);
    Sleep(300);
    d = make(u"Stayed");
    i32 lifetime = 9;
    e = SwDeviceGetLifetime(d, &lifetime);
    say("taken up: lifetime %x %d, a query hears of its properties: %d\n", e, lifetime, settle(&g_new_values, 1));
    if (values) DevCloseObjectQuery(values);
    e = SwDeviceInterfaceSetState(d, u"\\\\?\\SWD#PNTTEST#Stayed#{7c1d9b52-3e0f-4c4b-9a11-5d2e860c41f3}", 0);
    say("  its interface disabled %x, went %d\n", e, settle(&g_went, 1));
    SwDeviceSetLifetime(d, 0);
    SwDeviceClose(d);
    u32 none_there = 0;
    say("closed: %d\n", CM_Locate_DevNodeW(&none_there, u"SWD\\PNTTEST\\Stayed", 0));
    limits();
    if (query) DevCloseObjectQuery(query);
    say("end: %d %d %d\n", CM_Unregister_Notification(of_class), CM_Unregister_Notification(of_one), CM_Unregister_Notification(of_other));
    ExitProcess(0);
}
