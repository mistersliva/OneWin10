// The volume of the default output: volume.exe says it, volume.exe N sets it to N percent, volume.exe mute|sound.
// link: kernelbase.dll combase.dll
#include "test.h"

IMPORT const u16* GetCommandLineW(void);
IMPORT i32 CoInitializeEx(void*, u32);
IMPORT i32 CoCreateInstance(const GUID*, void*, u32, const GUID*, void**);
int _fltused = 0;

static const GUID kEnumerator = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
static const GUID kIEnumerator = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
static const GUID kVolume = {0x5CDF2C82, 0x841E, 0x4546, {0x97, 0x22, 0x0C, 0xF7, 0x40, 0x78, 0x22, 0x9A}};
#define CALL(o, slot, ...) (((i32 (*)(void*, ...))(*(void***)(o))[slot])((o), ##__VA_ARGS__))

void start(void) {
    const u16* a = GetCommandLineW();
    while (*a && *a != ' ') ++a;
    while (*a == ' ') ++a;
    CoInitializeEx(0, 0);
    void *devices = 0, *device = 0, *volume = 0;
    i32 e = CoCreateInstance(&kEnumerator, 0, 0x17, &kIEnumerator, &devices);
    if (!e) e = CALL(devices, 4, 0, 0, &device);
    if (!e) e = CALL(device, 3, &kVolume, 0x17, 0, &volume);
    if (e) { say("no volume: %x\n", e); ExitProcess(1); }
    if (*a >= '0' && *a <= '9') {
        u32 n = 0;
        for (; *a >= '0' && *a <= '9'; ++a) n = n * 10 + *a - '0';
        const i32 s = ((i32 (*)(void*, float, const GUID*))(*(void***)volume)[7])(volume, (float)n / 100, 0);
        say("set to %d percent: %x\n", n, s);
    } else if (*a) say("mute %d: %x\n", *a == 'm', CALL(volume, 14, (i32)(*a == 'm'), 0));
    float db = 0, part = 0, low = 0, high = 0, step = 0;
    i32 mute = 0;
    u32 at = 0, steps = 0;
    CALL(volume, 8, &db), CALL(volume, 9, &part), CALL(volume, 15, &mute), CALL(volume, 16, &at, &steps), CALL(volume, 20, &low, &high, &step);
    say("volume %d percent, %d hundredths of a decibel (from %d to %d), step %d of %d, mute %d\n", (i32)(part * 100 + 0.5f), (i32)(db * 100), (i32)(low * 100),
        (i32)(high * 100), at, steps, mute);
    ExitProcess(0);
}
