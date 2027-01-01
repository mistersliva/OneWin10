// link: kernelbase.dll ntdll.dll
// The device of the filtering engine (src/nt/wfp.cpp): it keeps what it is given and refuses what it does not know.
// The filters are written here as bfe.dll encodes them; that the layout is right shows the engine itself, in boot.
#include "test.h"

typedef struct { u16 len, max; const u16* s; } USTR;
typedef struct { u32 size; HANDLE root; const USTR* name; u32 attributes; void *sd, *qos; } OA;
typedef struct { u64 status, info; } IOSB;

IMPORT u32 NtOpenFile(HANDLE*, u32, const OA*, IOSB*, u32, u32);
IMPORT u32 NtDeviceIoControlFile(HANDLE, HANDLE, void*, void*, IOSB*, u32, const void*, u32, void*, u32);
IMPORT u32 NtClose(HANDLE);

enum { ADD_INDEX = 0x128004, DELETE_INDEX = 0x128008, BATCH = 0x128018, ADD_CALLOUT = 0x12801C, REMOVE_CALLOUT = 0x128020,
       COMMIT = 0x128030, ABORT = 0x128034, FIND_CALLOUT = 0x124044, STATISTICS = 0x128038 };
enum { BLOCK = 0x1001, PERMIT = 0x1002, LAYERS = 0x66 };

static HANDLE engine;
static HANDLE open_device(const u16* s) {
    u32 n = 0;
    while (s[n]) ++n;
    USTR name = {(u16)(2 * n), (u16)(2 * n + 2), s};
    OA oa = {sizeof oa, 0, &name, 0x40, 0, 0};
    IOSB io;
    HANDLE h = 0;
    const u32 st = NtOpenFile(&h, 0xC0100000, &oa, &io, 3, 0x20);
    say("open %S: %x\n", s, st);
    return h;
}
static u32 ask(HANDLE h, u32 code, const void* in, u32 in_len, void* out, u32 out_len, u64* info) {
    IOSB io = {0, 0};
    const u32 st = NtDeviceIoControlFile(h, 0, 0, 0, &io, code, in, in_len, out, out_len);
    if (info) *info = io.info;
    return st;
}

// What NdrMesTypeEncode2 writes: pointers are 4 bytes, and what they point to comes after what they are in.
static u8 enc[1024];
static u32 at;
static void align(u32 to) { while (at % to) enc[at++] = 0; }
static void w16(u32 v) { align(2); enc[at++] = (u8)v; enc[at++] = (u8)(v >> 8); }
static void w32(u32 v) { align(4); for (int i = 0; i < 4; ++i) enc[at++] = (u8)(v >> 8 * i); }
static void w64(u64 v) { align(8); w32((u32)v); w32((u32)(v >> 32)); }

typedef struct { u64 id; u32 layer, action; } FILTER;
static void encode(const FILTER* add, u32 adds, const FILTER* rem, u32 rems) {
    u32 ref = 0x20000;
    at = 0;
    w32(0x00081001), w32(0xCCCCCCCC), w32(0), w32(0);
    w32(ref), w32(~0u), w32(adds), w16(0);
    w32(adds ? ref += 4 : 0), w32(adds ? ref += 4 : 0), w32(rems), w32(rems ? ref += 4 : 0);
    if (adds) {
        w32(adds);
        for (u32 i = 0; i < adds; ++i) w32(0x11111111), w32(2), w32(3), w32(i), w32(add[i].layer), w32(0);
        w32(adds);
        for (u32 i = 0; i < adds; ++i) w32(ref += 4);
        for (u32 i = 0; i < adds; ++i) {
            w64(add[i].id), w32(4), w32(4), w32(ref += 4), w16(2), w16(0), w32(0), w32(0), w32(add[i].action), w32(0), w64(0), w32(0);
            w64(1000 + i);  // the weight
        }
    }
    if (rems) {
        w32(rems), align(8);
        for (u32 i = 0; i < rems; ++i) w32(rem[i].layer), w32(0), w64(rem[i].id);
    }
    enc[1] = 0x10, enc[0] = 1, enc[2] = 8, enc[3] = 0;
    const u32 len = at - 16;
    for (int i = 0; i < 4; ++i) enc[8 + i] = (u8)(len >> 8 * i);
}
static void batch(const char* what, const FILTER* add, u32 adds, const FILTER* rem, u32 rems) {
    encode(add, adds, rem, rems);
    say("%s: %x", what, ask(engine, BATCH, enc, at, 0, 0, 0));
}
static void commit(void) {
    u8 changed[LAYERS];
    for (u32 i = 0; i < LAYERS; ++i) changed[i] = 0xEE;
    u64 info;
    const u32 st = ask(engine, COMMIT, 0, 0, changed, sizeof changed, &info);
    say(", commit %x, %d bytes, layers", st, (u32)info);
    for (u32 i = 0; !st && i < LAYERS; ++i) if (changed[i]) say(" %d", i);
    say("\n");
}

static void callout(const char* what, u32 code, u32 id) {
    const u32 guid[4] = {id, 0, 0, 7};
    u32 number = 0xEEEE;
    const u32 st = ask(engine, code, guid, 16, &number, code == REMOVE_CALLOUT ? 0 : 4, 0);
    if (code == REMOVE_CALLOUT) say("%s %d: %x\n", what, id, st);
    else say("%s %d: %x, number %x\n", what, id, st, number);
}
static void add_index(u32 layer) {
    u32 in[12] = {0x00081001, 0xCCCCCCCC, 16, 0, 0x20000, layer}, n = 0xEEEE;
    const u32 st = ask(engine, ADD_INDEX, in, 32, &n, 4, 0);
    say("index of layer %d: %x, %x\n", layer, st, n);
}

void start(void) {
    engine = open_device(L"\\??\\WFPDev");
    HANDLE ale = open_device(L"\\??\\WfpAle");

    callout("add callout", ADD_CALLOUT, 1);
    callout("add callout", ADD_CALLOUT, 2);
    callout("add callout", ADD_CALLOUT, 1);
    callout("remove callout", REMOVE_CALLOUT, 1);
    callout("find callout", FIND_CALLOUT, 1);
    callout("remove callout", REMOVE_CALLOUT, 1);
    callout("find callout", FIND_CALLOUT, 1);
    callout("add callout", ADD_CALLOUT, 3);

    add_index(44), add_index(44), add_index(46);
    const u32 gone[2] = {44, 0};
    say("delete index 0 of layer 44: %x, again %x\n", ask(engine, DELETE_INDEX, gone, 8, 0, 0, 0), ask(engine, DELETE_INDEX, gone, 8, 0, 0, 0));
    add_index(44), add_index(LAYERS);

    static const FILTER one[1] = {{501, 44, PERMIT}}, two[2] = {{502, 46, BLOCK}, {503, 48, PERMIT}}, wrong[1] = {{502, 44, 0}};
    batch("one filter", one, 1, 0, 0), commit();
    batch("nothing new", 0, 0, 0, 0), commit();
    batch("two filters for one", two, 2, one, 1), commit();
    batch("the removed one again", 0, 0, one, 1), commit();
    batch("one of another layer", 0, 0, wrong, 1), commit();
    batch("both", 0, 0, two, 2), say(", abort %x", ask(engine, ABORT, 0, 0, 0, 0, 0)), commit();
    batch("both", 0, 0, two, 2), commit();

    encode(two, 2, one, 1);
    u32 taken = 0;
    for (u32 n = 0; n < at; ++n) taken += ask(engine, BATCH, enc, n, 0, 0, 0) != 0xC000000D;
    say("cut off anywhere: taken %d times\n", taken);
    say("a byte too many: %x\n", ask(engine, BATCH, enc, at + 1, 0, 0, 0));
    for (u32 i = 0; i < 4; ++i) enc[at++] = 0xFF;
    say("statistics: %x, unknown: %x, of the other device: %x\n", ask(engine, STATISTICS, enc, 8, enc, 64, 0), ask(engine, 0x128FFC, 0, 0, 0, 0, 0),
        ask(ale, BATCH, enc, at, 0, 0, 0));
    NtClose(engine), NtClose(ale);
    ExitProcess(0);
}
