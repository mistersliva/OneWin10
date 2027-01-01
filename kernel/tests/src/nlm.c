// What the network list manager says of Android's network, and whether it hears that it has gone (the services NlaSvc and
// netprofm; the tray and many applications ask it). The same from Windows.Networking.Connectivity, which apps ask, and
// whether Wcmsvc, the connection manager, starts and stays: it ends when it does not find the adapters or their events.
// Whether the internet is there, too, is Android's word: Windows' own question to servers of Microsoft's is off, as in the
// image, and nobody may hear of it. Both settings are those of the image; an older one has the service disabled.
// "nlm.exe ?" shows what the manager says as it changes: 42 (hex) is the internet over IPv4.
// link: kernelbase.dll combase.dll ntdll.dll sechost.dll
#include "test.h"

IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int CloseHandle(HANDLE);
IMPORT void Sleep(u32);
IMPORT const char* GetCommandLineA(void);
IMPORT i32 CoInitializeEx(void*, u32);
IMPORT i32 CoCreateInstance(const GUID*, void*, u32, const GUID*, void**);

static const GUID kManager = {0xDCB00C01, 0x570F, 0x4A9B, {0x8D, 0x69, 0x19, 0x9F, 0xDB, 0xA5, 0x72, 0x3B}};
static const GUID kInterface = {0xDCB00000, 0x570F, 0x4A9B, {0x8D, 0x69, 0x19, 0x9F, 0xDB, 0xA5, 0x72, 0x3B}};

IMPORT i32 RoGetActivationFactory(void*, const GUID*, void**);
IMPORT i32 WindowsCreateString(const u16*, u32, void**);
static const GUID kNetworkInformation = {0x5074F851, 0x950D, 0x4165, {0x9C, 0x15, 0x36, 0x56, 0x19, 0x48, 0x1E, 0xEA}};
IMPORT HANDLE OpenSCManagerW(const u16*, const u16*, u32);
IMPORT HANDLE OpenServiceW(HANDLE, const u16*, u32);
IMPORT int ChangeServiceConfigW(HANDLE, u32, u32, u32, const u16*, const u16*, u32*, const u16*, const u16*, const u16*, const u16*);
IMPORT int StartServiceW(HANDLE, u32, const u16**);
IMPORT int QueryServiceStatus(HANDLE, u32*);
IMPORT u32 RegGetValueW(HANDLE, const u16*, const u16*, u32, u32*, void*, u32*);
IMPORT u32 RegSetKeyValueW(HANDLE, const u16*, const u16*, u32, const void*, u32);
#define MACHINE (HANDLE)(u64)0x80000002
#define INTERNET L"SYSTEM\\CurrentControlSet\\Services\\NlaSvc\\Parameters\\Internet"

typedef struct { void** methods; } Manager;

static void line(const char* s) {
    HANDLE h = CreateFileW(L"C:\\t\\nlm.in", 4, 3, 0, 4, 0, 0);  // append
    u32 n = 0;
    while (s[n]) ++n;
    WriteFile(h, s, n, &n, 0);
    CloseHandle(h);
}

static i32 connected(Manager* m) {
    u16 yes = 0;
    i32 hr = ((i32 (*)(Manager*, u16*))m->methods[12])(m, &yes);
    return hr ? 2 : yes != 0;
}

static u32 connectivity(Manager* m) {  // 1, 2: no traffic, 0x10..0x40 and 0x100..0x400: how far it goes with IPv4 and IPv6
    u32 how = ~0u;
    ((i32 (*)(Manager*, u32*))m->methods[13])(m, &how);
    return how;
}

// Whether an app is told of a connection; waits until it is as wanted
static i32 app_is_told(i32 want) {
    static Manager* s;
    static const u16 kName[] = L"Windows.Networking.Connectivity.NetworkInformation";
    void* name;
    i32 told = 2;
    if (!s && (WindowsCreateString(kName, sizeof kName / 2 - 1, &name) || RoGetActivationFactory(name, &kNetworkInformation, (void**)&s))) return s = 0, 3;
    for (int i = 0; i < 100 && told != want; ++i, Sleep(100)) {
        Manager* profile = 0;
        if (!((i32 (*)(Manager*, Manager**))s->methods[7])(s, &profile)) told = profile != 0;
    }
    return told;
}

// Whether the internet is behind the network; waits until it is as wanted
static i32 internet(Manager* m, i32 want) {
    i32 is = 2;
    for (int i = 0; i < 100 && is != want; ++i, Sleep(100)) is = (connectivity(m) & 0x440) != 0;
    return is;
}

static void connection_manager(void) {
    u32 now[7] = {0}, start = 2, n = 4;
    const HANDLE s = OpenServiceW(OpenSCManagerW(0, 0, 1), L"Wcmsvc", 0x17);
    RegGetValueW(MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\Wcmsvc", L"Start", 0x10 /*a number*/, 0, &start, &n);
    if (start == 4) ChangeServiceConfigW(s, ~0u, 3 /*on demand*/, ~0u, 0, 0, 0, 0, 0, 0, 0);
    StartServiceW(s, 0, 0);  // it may run already
    for (int i = 0; i < 100 && QueryServiceStatus(s, now) && now[1] == 2 /*starts*/; ++i) Sleep(100);
    Sleep(2000), QueryServiceStatus(s, now);
    say("the connection manager: state %d, error %d %d\n", now[1], now[3], now[4]);
    if (start == 4) ChangeServiceConfigW(s, ~0u, start, ~0u, 0, 0, 0, 0, 0, 0, 0);
}

static void until(Manager* m, i32 want) { for (int i = 0; i < 300 && connected(m) != want; ++i) Sleep(100); }

void start(void) {
    Manager* m = 0;
    const char* how = GetCommandLineA();
    while (*how) ++how;
    const u32 off = 0, often = 2;
    if (how[-1] != '?') {
        RegSetKeyValueW(MACHINE, INTERNET, L"EnableActiveProbing", 4, &off, 4);
        RegSetKeyValueW(MACHINE, INTERNET, L"PassivePollPeriod", 4, &often, 4);
    }
    CoInitializeEx(0, 0);
    i32 hr = 1;
    for (int i = 0; i < 100 && hr; ++i)  // the services start at the same time
        if ((hr = CoCreateInstance(&kManager, 0, 0x17, &kInterface, (void**)&m))) Sleep(200);
    say("the manager: %x\n", hr);
    if (hr) ExitProcess(1);
    until(m, 1);
    say("connected: %d, for an app: %d\n", connected(m), app_is_told(1));
    if (how[-1] == '?') {  // not for the regression test: how it goes on
        for (u32 was = ~0u, now, i = 0; i < 600; ++i, Sleep(100))
            if ((now = connectivity(m)) != was) say("after %d ms: %x\n", i * 100, was = now);
        ExitProcess(0);
    }
    say("the internet: %d", internet(m, 1));
    line("N eth 0 0 eth0 0\n");
    say(", not when Android does not find it: %d", internet(m, 0));
    say(", with the network still there: %d", connected(m));
    line("N eth 0 1 eth0 0\n");
    say(", and again: %d\n", internet(m, 1));
    for (i32 with = 0; with < 2; ++with) {
        if (with) connection_manager();
        line(with ? "N none 0 0 - 3\n" : "N none 0 0 - 1\n");
        until(m, 0);
        say("without a network: %d, for an app: %d\n", connected(m), app_is_told(0));
        line(with ? "N wifi 0 1 eth0 4\n" : "N eth 0 1 eth0 2\n");
        until(m, 1);
        say("with one again: %d, for an app: %d", connected(m), app_is_told(1));
        say(", the internet: %d\n", internet(m, 1));
    }
    ExitProcess(0);
}
