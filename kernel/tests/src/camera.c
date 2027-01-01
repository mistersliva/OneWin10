// The cameras (POCKETNT_CAMERA: pictures that no camera has taken): the device behind our media source, and what others find.
// "camera open" asks whether they may be used, twice; "camera child" takes pictures and waits to be killed; "camera used"
// leaves the registry as on a drive that was in use before there were cameras, and worse.
// link: kernelbase.dll ntdll.dll cfgmgr32.dll
#include "test.h"

typedef struct { u32 front, turn, count; struct { u16 width, height; } sizes[24]; } Description;
typedef struct { u32 camera, width, height, rate; } Wish;
typedef struct { u8* memory; u32 stream, reserved; } Stream;
typedef struct { u64 written; u32 state, reserved; } News;
typedef struct { u64 number, taken; u32 stream, width, height, bytes; } Picture;
enum { Describe = 0x222200, Open = 0x222204, Start = 0x222208, Wait = 0x22220c, Stop = 0x222210, Position = 0x222214 };

IMPORT void Sleep(u32);
IMPORT int CloseHandle(HANDLE);
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int DeviceIoControl(HANDLE, u32, const void*, u32, void*, u32, u32*, void*);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, void*, void*);
IMPORT int TerminateProcess(HANDLE, u32);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT const u16* GetCommandLineW(void);
IMPORT u32 GetFileAttributesW(const u16*);
IMPORT u64 VirtualQuery(const void*, void*, u64);
IMPORT int VirtualProtect(void*, u64, u32, u32*);
IMPORT int QueryPerformanceCounter(u64*);
IMPORT int QueryPerformanceFrequency(u64*);
IMPORT u32 CM_Get_Device_Interface_ListW(const GUID*, const u16*, u16*, u32, u32);
IMPORT i32 DevGetObjectProperties(u32, const u16*, u32, u32, const void*, u32*, const void**);
IMPORT void DevFreeObjectProperties(u32, const void*);

IMPORT int OpenProcessToken(HANDLE, u32, HANDLE*);
IMPORT int DuplicateTokenEx(HANDLE, u32, void*, u32, u32, HANDLE*);
IMPORT int SetThreadToken(HANDLE*, HANDLE);
IMPORT i32 NtCreateLowBoxToken(HANDLE*, HANDLE, u32, void*, const void*, u32, const void*, u32, void*, HANDLE*);
IMPORT u32 RegCreateKeyExW(HANDLE, const u16*, u32, u16*, u32, u32, void*, HANDLE*, u32*);
IMPORT u32 RegSetValueExW(HANDLE, const u16*, u32, u32, const void*, u32);
IMPORT u32 RegGetValueW(HANDLE, const u16*, const u16*, u32, u32*, void*, u32*);
IMPORT u32 RegDeleteTreeW(HANDLE, const u16*);
IMPORT u32 RegDeleteValueW(HANDLE, const u16*);
IMPORT u32 RegCloseKey(HANDLE);

static const GUID kVideoCapture = {0xe5323777, 0xf976, 0x4f5b, {0x9b, 0x55, 0xb9, 0x46, 0x99, 0xc4, 0x6e, 0x44}};

static HANDLE device(void) { return CreateFileW(u"\\\\.\\PntCamera", 0xC0000000, 3, 0, 3, 0, 0); }
// 0, or the error.
static u32 ask(HANDLE h, u32 what, const void* in, u32 in_size, void* out, u32 out_size) {
    u32 n;
    return DeviceIoControl(h, what, in, in_size, out, out_size, &n, 0) ? 0 : GetLastError();
}
static u32 begin(HANDLE h, u32 camera, u32 width, u32 height, Stream* s) {
    const Wish w = {camera, width, height, 30};
    return ask(h, Start, &w, sizeof w, s, sizeof *s);
}
// The picture after `seen` within 5 s, 0 if none comes.
static u64 next(HANDLE h, u64 seen, u32* state) {
    for (int i = 0; i < 50; ++i) {
        News n = {0};
        const u32 e = ask(h, Wait, &seen, 8, &n, sizeof n);
        *state = n.state;
        if (e) { say("  no news: %d\n", e); return 0; }
        if (n.written > seen) return n.written;
        if (n.state == 3) return 0;  // the user does not want it
    }
    return 0;
}
static const Picture* picture(const Stream* s, u64 number) { return (const Picture*)(s->memory + 128) + number % 4; }
// The colours at the four corners, in the order of the picture and not of the phone.
static void colours(const Stream* s, u64 number) {
    const Picture* p = picture(s, number);
    const u8* y = s->memory + 4096 + number % 4 * (4 << 20);
    const u32 w = p->width, h = p->height;
    say("  %dx%d, %d bytes:", w, h, p->bytes);
    for (int i = 0; i < 4; ++i) {
        const u32 at = i & 1 ? w - 32 : 32, row = i & 2 ? h - 32 : 32;
        const u8* uv = y + w * h + row / 2 * w + at;
        const u32 u = uv[0], v = uv[1];
        say(" %s", v == 240 ? "red" : u == 54 ? "green" : u == 240 ? "blue" : u == 128 && v == 128 ? "white" : "?");
    }
    say("\n");
}

static void list(void) {
    static u16 all[1000];
    if (GetFileAttributesW(u"C:\\Windows\\System32\\pntcamera.dll") == ~0u) { say("skipped: no pntcamera.dll in System32\n"); return; }
    for (int i = 0; i < 100 && !all[0]; ++i) {
        CM_Get_Device_Interface_ListW(&kVideoCapture, 0, all, 1000, 0);
        if (!all[0]) Sleep(20);
    }
    for (const u16* p = all; *p; ++p) {
        say("%S\n", p);
        while (*p) ++p;
    }
    // Without a name: RuntimeBroker.exe asks this when an app wants a class of devices, and ended if it got an answer.
    static const struct { GUID set; u32 id, store; const u16* language; } kName = {{0x026e516e, 0xb814, 0x414b, {0x83, 0xcd, 0x85, 0x6d, 0x6f, 0xef, 0x48, 0x22}}, 2};
    u32 n = 0;
    const void* properties = 0;
    const i32 named = DevGetObjectProperties(1, all, 0, 1, &kName, &n, &properties);
    say("the name of the first: %x, %d properties;", named, n);
    if (named >= 0) DevFreeObjectProperties(n, properties);
    n = 0;
    say(" of nothing: %x,", DevGetObjectProperties(1, 0, 0, 1, &kName, &n, &properties));
    say(" %d properties\n", n);
}

// Windows' own answers for apps: for all of them, and for the one of the test, S-1-15-2-1-2-3-4-5-6-7.
#define ANSWERS u"Software\\Microsoft\\Windows\\CurrentVersion\\DeviceAccess\\"
#define CAMERAS u"\\{E5323777-F976-4f5b-9B55-B94699C46E44}"
#define APP u"S-1-15-2-1-2-3-4-5-6-7"
static void answer(const u16* of, const u16* what) {
    HANDLE key;
    u32 n = 0;
    while (what[n++]) {}
    if (RegCreateKeyExW((HANDLE)(i64)(i32)0x80000001, of, 0, 0, 0, 0xF003F, 0, &key, 0)) { say("no key: %S\n", of); return; }
    RegSetValueExW(key, u"Value", 0, 1, what, n * 2);
    RegCloseKey(key);
}
// The policy AllowCamera: 0 or 1; 2 takes it away again.
#define POLICY u"SOFTWARE\\Microsoft\\PolicyManager\\current\\device\\Camera"
static void policy(u32 allow) {
    HANDLE key;
    if (RegCreateKeyExW((HANDLE)(i64)(i32)0x80000002, POLICY, 0, 0, 0, 0xF003F, 0, &key, 0)) { say("no key for the policy\n"); return; }
    if (allow > 1) RegDeleteValueW(key, u"AllowCamera");
    else RegSetValueExW(key, u"AllowCamera", 0, 4, &allow, 4);
    RegCloseKey(key);
}
static u32 state_of(const void* p) {
    struct { void *base, *allocation; u32 protect0, partition; u64 size; u32 state, protect, type; } m = {0};
    VirtualQuery(p, &m, sizeof m);
    return m.state;
}
static HANDLE app(int with) {
    static const struct { u8 head[8]; u32 sub[8]; } package = {{1, 8, 0, 0, 0, 0, 0, 15}, {2, 1, 2, 3, 4, 5, 6, 7}};
    static const struct { u8 head[8]; u32 sub[5]; } webcam = {{1, 5, 0, 0, 0, 0, 0, 15}, {3, 3845273463u, 1331427702u, 1186551195u, 1148109977u}};
    const struct { const void* sid; u32 attributes; } capability = {&webcam, 4};
    HANDLE mine, box, acting = 0;
    if (!OpenProcessToken((HANDLE)-1, 0x2000000, &mine) || NtCreateLowBoxToken(&box, mine, 0x2000000, 0, &package, with, &capability, 0, 0, 0) || !DuplicateTokenEx(box, 0x2000000, 0, 2, 2, &acting)) say("no app container: %d\n", GetLastError());
    return acting;
}
static void apps(HANDLE h) {
    const HANDLE without = app(0), with = app(1);
    const u32 back = 0;
    Stream s;
    u32 n, state;
    static const struct { const char* name; const u16 *all, *one; int webcam; } kCases[] = {
        {"without the capability", u"Allow", u"Allow", 0}, {"nobody has asked the user", u"Allow", 0, 1}, {"about to be asked", u"Allow", u"Prompt", 1}, {"no", u"Allow", u"Deny", 1},
        {"no to all apps", u"Deny", u"Allow", 1}, {"no answer for all apps", 0, u"Allow", 1}, {"yes", u"Allow", u"Allow", 1}};
    for (u32 i = 0; i < sizeof kCases / sizeof *kCases; ++i) {
        RegDeleteTreeW((HANDLE)(i64)(i32)0x80000001, ANSWERS APP), RegDeleteTreeW((HANDLE)(i64)(i32)0x80000001, ANSWERS u"Global" CAMERAS);
        if (kCases[i].all) answer(ANSWERS u"Global" CAMERAS, kCases[i].all);
        if (kCases[i].one) answer(ANSWERS APP CAMERAS, kCases[i].one);
        SetThreadToken(0, kCases[i].webcam ? with : without);
        const u32 open = ask(h, Open, &back, 4, &n, 4), start = begin(h, 0, 640, 480, &s);
        SetThreadToken(0, 0);
        say("an app, %s: %d, pictures: %d\n", kCases[i].name, open, start);
    }
    SetThreadToken(0, with);
    u64 seen = next(h, *(u64*)(s.memory + 64), &state);
    say("  it has %s", seen ? "pictures" : "nothing");
    SetThreadToken(0, 0), answer(ANSWERS APP CAMERAS, u"Deny"), SetThreadToken(0, with);
    int i = 0;
    for (; i < 100 && state != 3; ++i) if (!(seen = next(h, seen, &state))) break;
    SetThreadToken(0, 0);
    say(", and after a no: state %d, %s, the memory is %s\n", state, i < 60 ? "soon" : "LATE", state_of(s.memory) == 0x10000 ? "gone" : "STILL THERE");
    HANDLE other = device();
    say("  the camera is free: error %d\n", begin(other, 0, 640, 480, &s));
    CloseHandle(other), ask(h, Stop, 0, 0, 0, 0);
    RegDeleteTreeW((HANDLE)(i64)(i32)0x80000001, ANSWERS APP), answer(ANSWERS u"Global" CAMERAS, u"Allow");
}

// What the kernel says in the registry about the cameras. Windows' LegacyCameraSecurity.exe writes 1 for the first when nobody
// has said anything.
#define PLATFORM u"SOFTWARE\\Microsoft\\Windows Media Foundation\\Platform"
#define SOURCE u"SOFTWARE\\Classes\\CLSID\\{2F6A7C1D-8E43-4B52-A0D9-61C35E7B9F24}\\InprocServer32"
#define DEVICE u"SYSTEM\\CurrentControlSet\\Control\\DeviceClasses\\{e5323777-f976-4f5b-9b55-b94699c46e44}\\" \
               u"##?#ROOT#PNTCAMERA#0000#{e5323777-f976-4f5b-9b55-b94699c46e44}\\#GLOBAL\\Device Parameters"
static HANDLE key_of(const u16* name) {
    HANDLE key = 0;
    if (RegCreateKeyExW((HANDLE)(i64)(i32)0x80000002, name, 0, 0, 0, 0xF003F, 0, &key, 0)) say("no key: %S\n", name);
    return key;
}
static void used(void) {
    const u32 one = 1;
    static const u16 other[] = u"{00000000-0000-0000-0000-000000000000}";
    say("a drive in use: %d", RegSetValueExW(key_of(PLATFORM), u"EnableFrameServerMode", 0, 4, &one, 4));
    say(" %d", RegSetValueExW(key_of(DEVICE), u"CustomCaptureSourceClsid", 0, 1, other, sizeof other));
    say(" %d\n", RegDeleteTreeW((HANDLE)(i64)(i32)0x80000002, SOURCE));
}
static void registry(void) {
    u32 mode = 9, n = 4;
    u16 text[100] = {0};
    RegGetValueW((HANDLE)(i64)(i32)0x80000002, PLATFORM, u"EnableFrameServerMode", 0x10, 0, &mode, &n);
    say("the service FrameServer: %d;", mode);
    n = sizeof text, text[0] = 0;
    RegGetValueW((HANDLE)(i64)(i32)0x80000002, DEVICE, u"CustomCaptureSourceClsid", 2, 0, text, &n);
    say(" the source: %S", text);
    n = sizeof text, text[0] = 0;
    RegGetValueW((HANDLE)(i64)(i32)0x80000002, SOURCE, 0, 2, 0, text, &n);
    say(" in %S\n", text);
}

static void question(void) {
    HANDLE h = device();
    const u32 camera = 0;
    for (int i = 0; i < 2; ++i) {
        u32 may = 0, e = 0;
        Stream s;
        for (int k = 0; k < 100 && !may && !e; ++k) e = ask(h, Open, &camera, 4, &may, 4);
        say("may it be used: %d, error %d;", may, e);
        e = begin(h, 0, 640, 480, &s);
        say(" pictures: error %d\n", e);
        ask(h, Stop, 0, 0, 0, 0);
    }
}

void start(void) {
    const u16* line = GetCommandLineW();
    while (*line && *line != ' ') ++line;
    while (*line == ' ') ++line;
    HANDLE h = device();
    Stream s = {0}, t = {0};
    u32 state = 0, n;
    if (*line == 'o') { question(); ExitProcess(0); }
    if (*line == 'u') { used(); ExitProcess(0); }
    if (*line == 'c') {
        begin(h, 1, 640, 480, &s);
        say("  a child has the camera on the front: %s\n", next(h, *(u64*)(s.memory + 64), &state) ? "yes" : "no");
        for (;;) next(h, 0, &state), Sleep(20);
    }
    list();
    registry();
    for (u32 c = 0; c < 3; ++c) {
        Description d = {0};
        const u32 e = ask(h, Describe, &c, 4, &d, sizeof d);
        say("camera %d: error %d, front %d, turned by %d, sizes", c, e, d.front, d.turn);
        for (u32 i = 0; i < d.count; ++i) say(" %dx%d", d.sizes[i].width, d.sizes[i].height);
        say("\n");
    }
    const u32 back = 0;
    n = 0;
    say("may it be used: error %d,", ask(h, Open, &back, 4, &n, 4));
    say(" %d\n", n);
    say("position: error %d,", ask(h, Position, 0, 0, &n, 4));
    say(" %d\n", n);
    apps(h);
    // The policy means programs in no app container, too.
    policy(0);
    say("the policy forbids it: %d,", ask(h, Open, &back, 4, &n, 4));
    say(" pictures: %d\n", begin(h, 0, 640, 480, &s));
    policy(1);
    say("it allows it: %d\n", ask(h, Open, &back, 4, &n, 4));
    policy(2);
    const u64 none = 0;
    News news;
    say("news without a stream: error %d\n", ask(h, Wait, &none, 8, &news, sizeof news));
    say("a size it does not have: error %d\n", begin(h, 0, 641, 480, &s));

    for (u32 c = 0; c < 2; ++c) {
        say("pictures of camera %d: error %d\n", c, begin(h, c, 640, 480, &s));
        u64 seen = *(u64*)(s.memory + 64), first = seen, last = 0, now, frequency;
        int good = 0, late = 0;
        const u32 began = GetTickCount();
        QueryPerformanceFrequency(&frequency);
        while (good < 30 && (seen = next(h, seen, &state))) {
            const Picture* p = picture(&s, seen);
            QueryPerformanceCounter(&now);
            now = now * 10000000 / frequency;
            if (p->number != seen || p->stream != s.stream || p->taken <= last) { say("  picture %d is wrong\n", (u32)(seen - first)); break; }
            last = p->taken;
            late += p->taken > now || now - p->taken > 1000000;
            if (++good == 5) colours(&s, seen);
        }
        const u32 took = GetTickCount() - began;
        say("  %d good ones, state %d, %s, %s\n", good, state, took > 700 && took < 3000 ? "about 30 a second" : "NOT 30 A SECOND", late > 3 ? "LATE" : "in time");
        ask(h, Stop, 0, 0, 0, 0);
    }

    // The program may read the memory only.
    struct { void *base, *allocation; u32 protect0, partition; u64 size; u32 state, protect, type; } m = {0};
    begin(h, 0, 1280, 720, &s);
    VirtualQuery(s.memory, &m, sizeof m);
    say("the memory: protection %x of %x, %d KB;", m.protect, m.protect0, (u32)(m.size >> 10));
    u32 before;
    const int writable = VirtualProtect(s.memory, 4096, 4, &before), copied = VirtualProtect(s.memory, 4096, 8, &before);
    say(" to write to: %d, %d\n", writable, copied);

    HANDLE other = device();
    say("a second program meanwhile: error %d\n", begin(other, 1, 640, 480, &t));
    const u64 seen = next(h, 0, &state);
    say("the first goes on: %s\n", next(h, seen, &state) > seen ? "yes" : "no");
    CloseHandle(h);
    say("after it has closed it: error %d,", begin(other, 1, 640, 480, &t));
    say(" %s\n", next(other, *(u64*)(t.memory + 64), &state) ? "pictures" : "nothing");

    // Nobody asks for pictures: the camera rests, and begins again.
    Sleep(2200);
    const u64 rested = *(volatile u64*)(t.memory + 64);
    Sleep(300);
    say("nobody asks for 2 s: %s", *(volatile u64*)(t.memory + 64) == rested ? "it rests" : "IT GOES ON");
    say(", then: %s\n", next(other, *(volatile u64*)(t.memory + 64), &state) ? "pictures" : "nothing");
    const u64 old = *(volatile u64*)(t.memory + 64);
    ask(other, Stop, 0, 0, 0, 0);
    Sleep(1500);
    begin(other, 0, 640, 480, &t);  // the next picture is in another place
    n = 0;
    for (u32 i = 0; i < 4 << 20; i += 4096) n += t.memory[4096 + old % 4 * (4 << 20) + i] != 0;
    say("1.5 s after the end %d pages of the last picture are left\n", n);
    ask(other, Stop, 0, 0, 0, 0);

    u16 self[] = u"camera.exe child";
    u32 startup[26] = {104};
    struct { HANDLE process, thread; u32 pid, tid; } child;
    if (!CreateProcessW(u"C:\\t\\camera.exe", self, 0, 0, 1, 0, 0, 0, startup, &child)) say("no child: %d\n", GetLastError());
    Sleep(1500);
    say("while it has it: error %d\n", begin(other, 0, 640, 480, &t));
    TerminateProcess(child.process, 3);
    WaitForSingleObject(child.process, 5000);
    u32 e = 1;
    for (int i = 0; i < 50 && (e = begin(other, 0, 640, 480, &t)); ++i) Sleep(20);
    say("after it was killed: error %d\n", e);
    ExitProcess(0);
}
