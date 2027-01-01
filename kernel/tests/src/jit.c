// Code that is made at run time, as script engines do it (chakra.dll, for every page with a script): memory with
// PAGE_TARGETS_INVALID and PAGE_TARGETS_NO_UPDATE, and a function table that grows.
// link: ntdll.dll kernelbase.dll
#include "test.h"

typedef struct { u64 base, allocation; u32 first, pad; u64 size; u32 state, now, type, pad2; } Info;
typedef struct { u32 begin, unwind; } Function;
IMPORT void* VirtualAlloc(void*, u64, u32, u32);
IMPORT int VirtualProtect(void*, u64, u32, u32*);
IMPORT u64 VirtualQuery(const void*, Info*, u64);
IMPORT int FlushInstructionCache(HANDLE, const void*, u64);
IMPORT u32 RtlAddGrowableFunctionTable(void**, Function*, u32, u32, u64, u64);
IMPORT void RtlGrowFunctionTable(void*, u32);
IMPORT void RtlDeleteGrowableFunctionTable(void*);
IMPORT Function* RtlLookupFunctionEntry(u64, u64*, void*);

enum { RW = 4, RX = 0x20, RWX = 0x40, TARGETS = 0x40000000 };
static u8* g_page;
static void shows(const char* what) { Info i; memset(&i, 0, sizeof i), VirtualQuery(g_page, &i, sizeof i), say("  %s: allocated with %x, now %x\n", what, i.first, i.now); }
static void found(const char* what, u32 at) { u64 base = 0; Function* f = RtlLookupFunctionEntry((u64)g_page + at, &base, 0); say("  %s: %s\n", what, !f ? "no function" : base == (u64)g_page && f->begin == (at & ~7u) ? "the right one" : "another one"); }

void start(void) {
    u32 old = 0;
    say("memory\n");
    g_page = VirtualAlloc(0, 0x1000, 0x3000, RWX | TARGETS);
    say("  for code, no valid targets: %s\n", g_page ? "yes" : "no");
    if (!g_page) g_page = VirtualAlloc(0, 0x1000, 0x3000, RWX);
    shows("a query");
    const u32 code[] = {0x52800540, 0xD65F03C0, 0x52800560, 0xD65F03C0};  // mov w0, #42; ret; mov w0, #43; ret
    memcpy(g_page, code, sizeof code);
    int ok = VirtualProtect(g_page, 0x1000, RX | TARGETS, &old);
    say("  read and run, targets as they were: %d, before %x\n", ok, ok ? old : 0);
    if (!ok) VirtualProtect(g_page, 0x1000, RX, &old);
    shows("a query"), FlushInstructionCache((HANDLE)-1, g_page, 0x1000);
    say("  the functions give %d and %d\n", ((int (*)(void))g_page)(), ((int (*)(void))(g_page + 8))());
    say("  the flag without the right to run: %s\n", VirtualAlloc(0, 0x1000, 0x3000, RW | TARGETS) ? "yes" : "no");

    say("function table\n");
    static Function table[2];
    void* handle = 0;
    for (int i = 0; i < 2; ++i) table[i].begin = 8 * i, table[i].unwind = 2 << 2 | 1;  // packed: 8 bytes, nothing saved
    found("before", 4);
    say("  added: %x\n", RtlAddGrowableFunctionTable(&handle, table, 1, 2, (u64)g_page, (u64)g_page + 0x1000));
    found("the first", 4), found("the second, not said yet", 12);
    if (handle) RtlGrowFunctionTable(handle, 2), found("the second, after growing", 12), RtlDeleteGrowableFunctionTable(handle);
    found("after deleting", 4);
    ExitProcess(0);
}
