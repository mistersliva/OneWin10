// COM and the Windows Runtime: objects in this process, and those that a service or another process has, which
// RPCSS finds and starts. com.exe [{class}...] tries these classes outside of the process instead.
// link: kernelbase.dll combase.dll
#include "test.h"

typedef struct Unknown { struct UnknownTable* f; } Unknown;
struct UnknownTable {
    i32 (*query)(Unknown*, const GUID*, void**);
    u32 (*add_ref)(Unknown*);
    u32 (*release)(Unknown*);
    i32 (*get_iids)(Unknown*, u32*, GUID**);
    i32 (*get_name)(Unknown*, HANDLE*);
};

IMPORT i32 CoInitializeEx(void*, u32);
IMPORT i32 CoCreateInstance(const GUID*, void*, u32, const GUID*, void**);
IMPORT i32 CLSIDFromString(const u16*, GUID*);
IMPORT i32 WindowsCreateString(const u16*, u32, HANDLE*);
IMPORT const u16* WindowsGetStringRawBuffer(HANDLE, u32*);
IMPORT i32 RoGetActivationFactory(HANDLE, const GUID*, void**);
IMPORT i32 RoActivateInstance(HANDLE, void**);

IMPORT const u16* GetCommandLineW(void);

static const GUID kUnknown = {0, 0, 0, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};

static void create(const char* what, const u16* clsid, u32 context) {
    GUID id;
    Unknown* o = 0;
    CLSIDFromString(clsid, &id);
    u32 t = GetTickCount();
    i32 r = CoCreateInstance(&id, 0, context, &kUnknown, (void**)&o);
    say("%s: %x, %s, %d ms\n", what, r, o ? "an object" : "nothing", GetTickCount() - t);
    if (o) o->f->release(o);
}

static void activate(const u16* name) {
    u32 n = 0;
    while (name[n]) ++n;
    HANDLE s, own = 0;
    Unknown* o = 0;
    WindowsCreateString(name, n, &s);
    u32 t = GetTickCount();
    i32 r = RoActivateInstance(s, (void**)&o);
    if (o) o->f->get_name(o, &own);
    say("%S: %x, %S, %d ms\n", name, r, own ? WindowsGetStringRawBuffer(own, 0) : L"nothing", GetTickCount() - t);
}

void start(void) {
    say("CoInitializeEx: %x\n", CoInitializeEx(0, 0));
    int given = 0;
    for (const u16* p = GetCommandLineW(); *p; ++p) {
        if (*p != '{') continue;
        u16 id[39] = {0};
        for (int i = 0; i < 38 && p[i]; ++i) id[i] = p[i];
        say("%S ", id);
        create("outside", id, 4);
        given = 1;
    }
    if (given) ExitProcess(0);
    create("global interface table, in this process", L"{00000323-0000-0000-C000-000000000046}", 1);
    activate(L"Windows.Globalization.Calendar");
    activate(L"Windows.Foundation.Collections.PropertySet");
    activate(L"Windows.Data.Json.JsonObject");
    create("background transfer, in a service", L"{4991D34B-80A1-4291-83B6-3328366B9097}", 4);
    ExitProcess(0);
}
