// What Android tells of the phone: its battery, its time zone and its network, and how programs hear of it. The lines come
// from this program itself, by way of the file that the session's host reads (POCKETNT_INPUT).
// link: kernelbase.dll kernel32legacy.dll powrprof.dll iphlpapi.dll ntdll.dll
#include "test.h"

IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int CloseHandle(HANDLE);
IMPORT const char* GetCommandLineA(void);
IMPORT void Sleep(u32);
IMPORT int GetSystemPowerStatus(void*);
typedef struct { i32 bias; u16 standard[32], date[8]; i32 more; u16 daylight[32], date2[8]; i32 less; u16 key[128]; u8 fixed; } Zone;
IMPORT u32 GetDynamicTimeZoneInformation(Zone*);
IMPORT u32 EnumDynamicTimeZoneInformation(u32, Zone*);
IMPORT int SetDynamicTimeZoneInformation(const Zone*);
IMPORT i32 RtlAdjustPrivilege(u32, u8, u8, u8*);
IMPORT u32 RegSetKeyValueW(HANDLE, const u16*, const u16*, u32, const void*, u32);
IMPORT u32 RegGetValueW(HANDLE, const u16*, const u16*, u32, u32*, void*, u32*);
IMPORT void GetSystemTimeAsFileTime(u64*);
IMPORT int FileTimeToLocalFileTime(const u64*, u64*);
IMPORT u32 PowerSettingRegisterNotification(const GUID*, u32, void*, HANDLE*);
IMPORT u32 NotifyIpInterfaceChange(u16, void*, void*, u8, HANDLE*);
IMPORT u32 NotifyRouteChange2(u16, void*, void*, u8, HANDLE*);
typedef struct { u64 status, info, offset; HANDLE event; } Overlapped;
IMPORT u32 NotifyAddrChange(HANDLE*, Overlapped*);
IMPORT int CancelIPChangeNotify(Overlapped*);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT i32 RtlSubscribeWnfStateChangeNotification(HANDLE*, u64, u32, void*, void*, void*, u32, u32);

static const GUID kWatched[4] = {{0x5D3E9A59, 0xE9D5, 0x4B00, {0xA6, 0xBD, 0xFF, 0x34, 0xFF, 0x51, 0x65, 0x48}},   // the charger
                                 {0xA7AD8041, 0xB45A, 0x4CAE, {0x87, 0xA3, 0xEE, 0xCB, 0xB4, 0x68, 0xA9, 0xE1}},   // percent
                                 {0x7D263F15, 0xFCA4, 0x49E5, {0x85, 0x4B, 0xA9, 0xF2, 0xBF, 0xBD, 0x5C, 0x24}},   // batteries
                                 {0x6FE69556, 0x704A, 0x47A0, {0x8F, 0x24, 0xC2, 0x8D, 0x93, 0x6F, 0xDA, 0x47}}};  // the screen
static volatile i32 g_value[4] = {-1, -1, -1, -1};
static volatile i32 g_zone, g_event, g_interface[4], g_route[4];

static u32 setting(void* which, u32 type, const u8* data) {
    if (type == 0x8013 && *(const u32*)(data + 0x10) == 4) g_value[(u64)which] = *(const i32*)(data + 0x14);
    return 0;
}
static i32 state(u64 name, u32 stamp, void* type, void* context) {
    if (stamp) ++*(volatile i32*)context;
    return 0;
}
static void changed(void* counts, void* row, u32 what) { __atomic_fetch_add(&((volatile i32*)counts)[what & 3], 1, 5); }

static void line(const char* s) {
    HANDLE f = CreateFileW(L"C:\\t\\phone.in", 4, 7, 0, 4, 0, 0);
    u32 n = 0, done;
    while (s[n]) ++n;
    WriteFile(f, s, n, &done, 0);
    CloseHandle(f);
}
static void until(volatile i32* p, i32 v) { for (int i = 0; i < 250 && *p != v; ++i) Sleep(20); }
static void more(volatile i32* p, i32 than) { for (int i = 0; i < 250 && *p <= than; ++i) Sleep(20); }

static void battery(const char* what) {
    struct { u8 plugged, flags, percent, saver; u32 left, full; } s;
    GetSystemPowerStatus(&s);
    say("%s: charger %d, flags %x, %d percent; settings: %s, %d percent, batteries %d\n", what, s.plugged, s.flags, s.percent,
        g_value[0] ? "on battery" : "at the charger", g_value[1], g_value[2]);
}

static u32 automatic(int set) {  // the switch in Windows' settings
    u32 on = 1, size = 4;
    if (set) RegSetKeyValueW((HANDLE)(u64)0x80000002, L"System\\State\\DateTime", L"NetworkTime TimeZone Sync", 4, &on, 4);
    else RegGetValueW((HANDLE)(u64)0x80000002, L"System\\State\\DateTime", L"NetworkTime TimeZone Sync", 0x10, 0, &on, &size);
    return on;
}

// Whether what every program reads in its memory fits to what the zone's rules say.
static void zone_now(i32 before, i32 event) {
    Zone z;
    const u32 now = GetDynamicTimeZoneInformation(&z);
    u64 utc, local;
    GetSystemTimeAsFileTime(&utc);
    FileTimeToLocalFileTime(&utc, &local);
    const i32 minutes = (i32)((i64)(utc - local) / 600000000);
    say("%S, %d minutes; the clock: %s; told: %d, %d; automatic: %d\n", z.key, z.bias,
        minutes == z.bias + (now == 2 ? z.less : z.more) ? "the same" : "ANOTHER", g_zone != before, g_event != event, automatic(0));
}

static void zone(const char* text) {
    const i32 before = g_zone, event = g_event;
    line(text);
    more(&g_zone, before), more(&g_event, event);
    zone_now(before, event);
}

static void choose(const u16* key) {
    Zone z;
    for (u32 i = 0; !EnumDynamicTimeZoneInformation(i, &z); ++i) {
        int same = 1;
        for (int k = 0; same && (key[k] || z.key[k]); ++k) same = key[k] == z.key[k];
        if (!same) continue;
        const i32 before = g_zone, event = g_event;
        const int ok = SetDynamicTimeZoneInformation(&z);
        say("choose %S: %d", key, ok ? 0 : GetLastError());
        say(ok ? ": " : "\n");
        if (ok) more(&g_event, event), Sleep(100), zone_now(before, event);
        return;
    }
    say("there is no %S\n", key);
}

void start(void) {
    HANDLE h;
    // Two more sessions, one after the other: what was chosen in Windows is still there after a restart.
    const char* how = GetCommandLineA();
    while (*how) ++how;
    if (how[-1] == '1') choose(L"AUS Eastern Standard Time"), ExitProcess(0);
    if (how[-1] == '2') say("after a restart: "), zone_now(0, 0), automatic(1), Sleep(300), say("and with the switch on: "), zone_now(0, 0), ExitProcess(0);
    for (u64 i = 0; i < 4; ++i) {
        void* to[2] = {(void*)setting, (void*)i};
        const u32 e = PowerSettingRegisterNotification(&kWatched[i], 2, to, &h);
        if (e) say("setting %d: error %d\n", (i32)i, e);
    }
    until(&g_value[3], 1), until(&g_value[0], 0), until(&g_value[2], 0);
    say("the screen: %d\n", g_value[3]);
    battery("no battery");
    line("B 57 0 0\n");
    until(&g_value[1], 57), until(&g_value[0], 1), until(&g_value[2], 1);
    battery("57 without the charger");
    line("B 57 1 1\n");
    until(&g_value[0], 0);
    battery("57 at the charger");
    line("? of a newer app 1 2\nB nonsense\nB 4 0 0\n");
    until(&g_value[1], 4), until(&g_value[0], 1);
    battery("4 without the charger");
    line("B -1 1 0\n");
    until(&g_value[2], 0), until(&g_value[0], 0);
    battery("taken out");

    RtlSubscribeWnfStateChangeNotification(&h, 0x41C61439A3BC1875ull, 0, (void*)state, (void*)&g_zone, 0, 0, 0);
    RtlSubscribeWnfStateChangeNotification(&h, 0x41840B3EA3BC3875ull, 0, (void*)state, (void*)&g_event, 0, 0, 0);
    Sleep(200);
    zone("Z Europe/Berlin\n");
    zone("Z America/Los_Angeles\n");
    zone("Z Asia/Kolkata\n");
    u8 old;
    RtlAdjustPrivilege(34, 0, 0, &old);  // SeTimeZonePrivilege
    choose(L"Tokyo Standard Time");
    RtlAdjustPrivilege(34, 1, 0, &old);
    choose(L"Tokyo Standard Time");
    choose(L"AUS Eastern Standard Time");  // with daylight saving time, in the other half of the year
    i32 zones = g_zone, events = g_event;
    line("Z Europe/Berlin\n");
    Sleep(500);
    say("Android's zone changes: "), zone_now(zones, events);
    zones = g_zone, events = g_event;
    automatic(1), more(&g_zone, zones), more(&g_event, events);
    say("the switch is on again: "), zone_now(zones, events);

    u32 e = 1;
    for (int i = 0; i < 100 && e; ++i)  // the NSI service starts at the same time
        if ((e = NotifyIpInterfaceChange(2, (void*)changed, (void*)g_interface, 0, &h))) Sleep(200);
    say("interfaces: %d", e);
    say(", routes: %d\n", NotifyRouteChange2(2, (void*)changed, (void*)g_route, 0, &h));
    line("N eth 0 1 eth0 1\n");
    Sleep(500);
    Overlapped once = {.event = CreateEventW(0, 1, 0, 0)};  // the older way: a request that is done at the next change
    HANDLE nsi = 0;
    e = NotifyAddrChange(&nsi, &once);
    say("wait for a change: %d, done: %d\n", e, WaitForSingleObject(once.event, 300) == 0);
    line("N none 0 0 - 2\n");
    more(&g_route[2], 1), more(&g_interface[0], 0);  // the way out and the local network
    say("after it: done %d, status %x\n", WaitForSingleObject(once.event, 5000) == 0, (u32)once.status);
    e = NotifyAddrChange(&nsi, &once);
    int cancelled = CancelIPChangeNotify(&once);
    say("another: %d, cancelled: %d", e, cancelled);
    say(", done: %d, status %x; again: %d\n", WaitForSingleObject(once.event, 5000) == 0, (u32)once.status, CancelIPChangeNotify(&once));
    say("no network: routes gone %d, interfaces changed %d\n", g_route[2], g_interface[0]);
    line("N eth 0 1 eth0 3\n");
    more(&g_route[1], 1), more(&g_interface[0], 1);
    say("a network: routes new %d, interfaces changed %d\n", g_route[1], g_interface[0]);
    ExitProcess(0);
}
