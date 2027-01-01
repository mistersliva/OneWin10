// Textures that processes share by a global handle (win32k/dxgk_share.cpp), as mshtml.dll does with its pages: who may
// open one, whether what its maker said of it comes back byte for byte, and how long it lives. The other process is
// ended by this one, or with "outside" by a signal, as Android does it.
// link: kernelbase.dll win32u.dll
#include "test.h"

typedef struct { u32 size; u16 *reserved, *desktop, *title; u32 x[8]; u16 show, cb; void* r2; HANDLE in, out, err; } Startup;
typedef struct { HANDLE process, thread; u32 pid, tid; } ProcessInfo;
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, Startup*, ProcessInfo*);
IMPORT u16* GetCommandLineW(void);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT int SetEvent(HANDLE);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int TerminateProcess(HANDLE, u32);
IMPORT void Sleep(u32);

typedef struct { u32 adapter, luid[2], sources, precise; } Adapter;
typedef struct { u32 count; Adapter* list; } Adapters;
typedef struct { u32 adapter, pad, flags, device; u64 more[8]; } NewDevice;
typedef struct { u32 allocation; void* memory; const void* data; u32 size, more[3]; } Part;  // D3DDDI_ALLOCATIONINFO
typedef struct {
    u32 device, resource, global;
    const void* runtime;
    u32 runtime_size;
    const void* driver;
    u32 driver_size, count;
    Part* parts;
    u32 flags;
    HANDLE trace;
} Create;
typedef struct { u32 device, global; void* runtime; u32 runtime_size, all, driver_size, count; } Query;
typedef struct { u32 allocation; u8* data; u32 size; u64 address, reserved[6]; } OpenPart;  // D3DDDI_OPENALLOCATIONINFO2
typedef struct {
    u32 device, global, count;
    OpenPart* parts;
    void* runtime;
    u32 runtime_size;
    void* driver;
    u32 driver_size;
    void* all;
    u32 all_size, resource;
} Open;
typedef struct { u32 device, resource; u8 window_manager; HANDLE process; u8 allow; } Configure;
typedef struct { u32 device, allocation, flags; volatile u32* memory; } Lock;
typedef struct { u32 device, resource; u32* allocations; u32 count; } Destroy;
typedef struct { u32 device, pad, type, flags; u64 by_type[8]; u32 global, pad2, sync; u64 more; } NewFence;
IMPORT u32 NtGdiDdDDIEnumAdapters2(Adapters*);
IMPORT u32 NtGdiDdDDICreateDevice(NewDevice*);
IMPORT u32 NtGdiDdDDICreateAllocation(Create*);
IMPORT u32 NtGdiDdDDIQueryResourceInfo(Query*);
IMPORT u32 NtGdiDdDDIOpenResource(Open*);
IMPORT u32 NtGdiDdDDIConfigureSharedResource(Configure*);
IMPORT u32 NtGdiDdDDILock2(Lock*);
IMPORT u32 NtGdiDdDDIDestroyAllocation(Destroy*);
IMPORT u32 NtGdiDdDDICreateSynchronizationObject(NewFence*);
IMPORT u32 NtGdiDdDDIOpenSynchronizationObject(u32*);
#define AT(type, field, at) _Static_assert(__builtin_offsetof(type, field) == at, "not as in Windows")
AT(Create, flags, 0x38); AT(Query, count, 0x1C); AT(Open, runtime, 0x18); AT(Open, all_size, 0x40); AT(Open, resource, 0x44);
AT(Configure, process, 0x10); AT(Configure, allow, 0x18); AT(NewFence, global, 0x50); AT(NewFence, sync, 0x58);
_Static_assert(sizeof(Part) == 0x28 && sizeof(OpenPart) == 0x50, "not as in Windows");

enum { RUNTIME = 21, DRIVER = 13, FIRST = 37, SECOND = 45, SHARED = 3, RESTRICTED = 0x13 };
static u32 device;
static HANDLE ready, go;
static u8 made[4][64], got[4][256];  // the runtime's data, the resource's, those of its two allocations

static void describe(void) {
    for (int k = 0; k < 4; ++k)
        for (int i = 0; i < 64; ++i) made[k][i] = (u8)(k * 64 + i + 1);
    // What the kernel reads of an allocation: kind, width, height, depth, format, pitch, size, mips. The rest stays odd.
    static const u32 what[8] = {1, 16, 16, 1, 87, 64, 4096, 1};
    memcpy(made[2], what, sizeof what);
    memcpy(made[3], what, sizeof what);
}
static u32 create(u32 flags, u32* resource, u32* allocation) {
    Part parts[2] = {{0, 0, made[2], FIRST}, {0, 0, made[3], SECOND}};
    Create c = {device, 0, 0, made[0], RUNTIME, made[1], DRIVER, 2, parts, flags};
    u32 s = NtGdiDdDDICreateAllocation(&c);
    if (s) say("not made: %x\n", s);
    if (resource) *resource = c.resource;
    *allocation = parts[0].allocation;
    return c.global;
}
static int same(const u8* a, const u8* b, u32 n) {
    while (n && *a == *b) ++a, ++b, --n;
    return !n;
}
static u32 open_it(u32 global, u32 count, u32 runtime, u32 all, Open* o, OpenPart* parts) {
    memset(got, 0xEE, sizeof got);
    Open open = {device, global, count, parts, got[0], runtime, got[1], DRIVER, got[2], all};
    u32 s = NtGdiDdDDIOpenResource(&open);
    if (o) *o = open;
    return s;
}
static volatile u32* memory_of(u32 allocation) {
    static u32 none[2];
    Lock l = {device, allocation};
    u32 s = NtGdiDdDDILock2(&l);
    if (s) say("no memory: %x\n", s);
    return s ? none : l.memory;
}
static void query(const char* when, u32 global) {
    Query q = {device, global};
    say("%s: %x\n", when, NtGdiDdDDIQueryResourceInfo(&q));
}
static void destroy(u32 resource) {
    Destroy d = {device, resource};
    u32 s = NtGdiDdDDIDestroyAllocation(&d);
    if (s) say("not destroyed: %x\n", s);
}
static void start_device(void) {
    Adapter list[4];
    Adapters a = {4, list};
    u32 s = NtGdiDdDDIEnumAdapters2(&a);
    NewDevice d = {list[0].adapter};
    if (s || (s = NtGdiDdDDICreateDevice(&d))) say("no device: %x\n", s);
    device = d.device;
    describe();
}

static u32 number(const u16* t) {
    u32 v = 0;
    for (; *t; ++t) v = v * 16 + (*t <= '9' ? *t - '0' : *t - 'a' + 10);
    return v;
}
static void wait_ready(void) {
    if (WaitForSingleObject(ready, 10000)) say("the other process does not answer\n");
}
static ProcessInfo second(char what, u32 global) {
    static u16 line[64];
    const u16* name = L"C:\\t\\shared.exe ";
    int n = 0;
    while (*name) line[n++] = *name++;
    line[n++] = (u16)what;
    for (int i = 28; i >= 0; i -= 4) line[n++] = L"0123456789abcdef"[global >> i & 15];
    line[n] = 0;
    Startup su = {sizeof su};
    ProcessInfo pi = {0};
    if (!CreateProcessW(0, line, 0, 0, 1, 0, 0, 0, &su, &pi)) say("no second process: %d\n", GetLastError());
    wait_ready();
    return pi;
}
static int outside;  // somebody else kills, with a signal (tests/killer.sh)
static void kill(ProcessInfo* pi) {
    if (outside) say("busy %d\n", pi->pid / 8);  // its Linux process
    else TerminateProcess(pi->process, 5);
    if (WaitForSingleObject(pi->process, 10000)) say("nobody has killed it\n");
}
static void next(void) {
    SetEvent(go);
    wait_ready();
}

// The other process. o: opens what it was told of, now and after each go. m: makes one itself and says its handle in the
// memory of the one it was told of. It is killed while it waits.
static void other(u16 what, u32 global) {
    Open o;
    OpenPart parts[2] = {{0}};
    if (what == 'm') {
        u32 allocation, mine = create(SHARED, 0, &allocation);
        memory_of(allocation)[0] = 0xB0B;
        if (!open_it(global, 2, RUNTIME, FIRST + SECOND, &o, parts)) memory_of(parts[0].allocation)[1] = mine;
        SetEvent(ready);
        WaitForSingleObject(go, 20000);
    }
    for (int i = 0; what == 'o' && i < 4; ++i) {
        u32 s = open_it(global, 2, RUNTIME, FIRST + SECOND, &o, parts);
        say("  the other process: %x", s);
        if (!s) {
            volatile u32* m = memory_of(parts[0].allocation);
            int all = same(got[0], made[0], RUNTIME) && same(got[1], made[1], DRIVER) && same(got[2], made[2], FIRST) && same(got[2] + FIRST, made[3], SECOND);
            say(", the maker's data %s, memory %x", all ? "the same" : "DIFFERENT", m[0]);
            m[0] = 0xCAFE;
        }
        say("\n");
        SetEvent(ready);
        WaitForSingleObject(go, 20000);
    }
    say("  the other process was not killed\n");
    ExitProcess(1);
}

void start(void) {
    ready = CreateEventW(0, 0, 0, L"shared-ready"), go = CreateEventW(0, 0, 0, L"shared-go");
    start_device();
    const u16 *begin = GetCommandLineW(), *line = begin;
    while (*line) ++line;
    if (line - begin > 9 && line[-10] == ' ') other(line[-9], number(line - 8));
    outside = line - begin > 8 && line[-8] == ' ';

    u32 resource, allocation, global = create(RESTRICTED, &resource, &allocation);
    say("a global handle ends in %x, its generation is %s\n", global & 0x3F, global >> 30 ? "not 0" : "0");
    u8 untouched[32];
    memset(untouched, 0x77, sizeof untouched);
    Query q = {device, global, untouched, 5};
    u32 s = NtGdiDdDDIQueryResourceInfo(&q);
    say("asked: %x, runtime %d, all allocations %d, resource %d, %d allocations; the buffer %s\n", s, q.runtime_size, q.all, q.driver_size,
        q.count, untouched[0] == 0x77 ? "is not touched" : "WAS WRITTEN");
    query("a handle that nobody has", global + 0x40000);
    query("none at all", 0);

    Open o;
    OpenPart parts[2] = {{0}};
    say("one allocation too few %x", open_it(global, 1, RUNTIME, FIRST + SECOND, 0, parts));
    say(", too much runtime data %x", open_it(global, 2, RUNTIME + 1, FIRST + SECOND, 0, parts));
    say(", too little room %x\n", open_it(global, 2, RUNTIME, FIRST + SECOND - 1, 0, parts));
    s = open_it(global, 2, RUNTIME, 200, &o, parts);
    say("opened by its maker: %x, %d bytes used\n", s, o.all_size);
    say("runtime %d, resource %d, first %d, second right behind it %d, nothing after it %d\n", same(got[0], made[0], RUNTIME) && got[0][RUNTIME] == 0xEE,
        same(got[1], made[1], DRIVER) && got[1][DRIVER] == 0xEE, same(got[2], made[2], FIRST), same(got[2] + FIRST, made[3], SECOND),
        got[2][FIRST + SECOND] == 0xEE);
    say("their sizes %d %d, the pointers fit %d\n", parts[0].size, parts[1].size, parts[0].data == got[2] && parts[1].data == got[2] + FIRST);
    volatile u32* memory = memory_of(allocation);
    memory[0] = 0xBEEF;
    say("the same memory: %x\n", memory_of(parts[0].allocation)[0]);
    destroy(o.resource);

    say("restricted, and the other process is not named:\n");
    ProcessInfo pi = second('o', global);
    Configure c = {device, resource, 0, pi.process, 1};
    say("named: %x\n", NtGdiDdDDIConfigureSharedResource(&c));
    next();
    say("written by the other: %x\n", memory[0]);
    c.allow = 0;
    say("withdrawn: %x\n", NtGdiDdDDIConfigureSharedResource(&c));
    next();
    c.window_manager = 1, c.allow = 1;
    say("the window manager named: %x, which the other process is not:\n", NtGdiDdDDIConfigureSharedResource(&c));
    next();

    destroy(resource);
    query("closed by its maker, but the other has it open", global);
    kill(&pi);
    // The end of a process and the end of what it had are told by two different ones; the second can come a moment later.
    Query last = {device, global};
    int waited = 0;
    while (!NtGdiDdDDIQueryResourceInfo(&last) && waited < 1000) Sleep(1), ++waited;
    query("the other was killed", global);

    global = create(SHARED, &resource, &allocation);
    memory = memory_of(allocation);
    memory[0] = 0xF00D;
    say("not restricted:\n");
    pi = second('o', global);
    c = (Configure){device, resource, 0, pi.process, 1};
    say("it has no list to be named in: %x\n", NtGdiDdDDIConfigureSharedResource(&c));
    kill(&pi);

    pi = second('m', global);
    u32 theirs = memory[1];
    s = open_it(theirs, 2, RUNTIME, FIRST + SECOND, &o, parts);
    say("made by the other process: %x\n", s);
    kill(&pi);
    say("that was killed, its memory has %x\n", s ? 0 : memory_of(parts[0].allocation)[0]);
    query("still there", theirs);
    if (!s) destroy(o.resource);
    query("closed here, too", theirs);

    NewFence f = {device, 0, 3, 1};
    s = NtGdiDdDDICreateSynchronizationObject(&f);
    u32 fence[18] = {f.global};
    say("a fence: %x, has a handle %d", s, f.global != 0);
    s = NtGdiDdDDIOpenSynchronizationObject(fence);
    say(", opened %x %d\n", s, fence[1] != 0);
    query("it is no texture", f.global);
    fence[0] = global;
    say("nor the texture a fence: %x\n", NtGdiDdDDIOpenSynchronizationObject(fence));
    ExitProcess(0);
}
