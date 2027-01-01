// Plays a WAV file (16 bits) through Windows' audio engine, and says what the engine says of it.
// play.exe FILE.wav [convert]: "convert" leaves the change to the engine's format to Windows
// play.exe: three seconds of a sound of its own, for the test "sound" (tests/sound.py knows it, too), and it says only what is
// the same in each run
// link: kernelbase.dll combase.dll
#include "test.h"

IMPORT void Sleep(u32);
IMPORT u64 GetTickCount64(void);
IMPORT int QueryPerformanceCounter(u64*);
IMPORT int QueryPerformanceFrequency(u64*);
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int ReadFile(HANDLE, void*, u32, u32*, void*);
IMPORT u32 GetFileSize(HANDLE, u32*);
IMPORT void* VirtualAlloc(void*, __SIZE_TYPE__, u32, u32);
IMPORT const u16* GetCommandLineW(void);
IMPORT i32 CoInitializeEx(void*, u32);
IMPORT i32 CoCreateInstance(const GUID*, void*, u32, const GUID*, void**);

static const GUID kEnumerator = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
static const GUID kIEnumerator = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
static const GUID kClient = {0x1CB9AD4C, 0xDBFA, 0x4C32, {0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2}};
static const GUID kRender = {0xF294ACFC, 0x3146, 0x4483, {0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2}};
static const GUID kClock = {0xCD63314F, 0x3FBA, 0x4A1B, {0x81, 0x2C, 0xEF, 0x96, 0x35, 0x87, 0x28, 0xE7}};

#pragma pack(push, 1)
typedef struct { u16 tag, channels; u32 rate, bytes; u16 block, bits, more; } Format;
#pragma pack(pop)
#define CALL(o, slot, ...) (((i32 (*)(void*, ...))(*(void***)(o))[slot])((o), ##__VA_ARGS__))
#define MUST(what, call) do { const i32 e_ = (call); if (e_) { say("%s: %x\n", what, e_); ExitProcess(1); } } while (0)

static u64 divide(u64 a, u64 by, u64* rest) {  // for 32 bits, where the compiler would call a function that is not there
    u64 q = 0, r = 0;
    for (int i = 63; i >= 0; --i) {
        r = r << 1 | (a >> i & 1), q <<= 1;
        if (r >= by) r -= by, q |= 1;
    }
    *rest = r;
    return q;
}
// In the kernel's log are times of the same clock.
static void at_time(const char* what, u64 t, u64 per_second) {
    u64 rest = 0;
    const u32 s = (u32)divide(t, per_second, &rest), us = (u32)divide(rest * 1000000, per_second, &rest);
    char digits[7] = "000000";
    for (u32 i = 0, v = us; i < 6; ++i, v /= 10) digits[5 - i] = (char)('0' + v % 10);
    say("%s %d.%s s\n", what, s, digits);
}

#define FRAMES (3 * 48000)
static short known[2 * FRAMES];

void start(void) {
    const u16* line = GetCommandLineW();
    u16 path[300];
    u32 n = 0;
    while (*line && *line != ' ') ++line;
    while (*line == ' ') ++line;
    while (*line && *line != ' ' && n < 299) path[n++] = *line++;
    path[n] = 0;
    const int convert = *line == ' ', test = !n;
    Format own = {0};
    const u8* data = 0;
    u32 bytes = 0;
    if (test) {  // each frame differs from its neighbours, and none is silence
        for (u32 i = 0, x = 1; i < FRAMES; ++i) {
            x = x * 1103515245u + 12345u;
            known[2 * i] = (short)(1000 + (x >> 16) % 8000), known[2 * i + 1] = (short)-(1000 + (x >> 8) % 8000);
        }
        own = (Format){1, 2, 48000, 192000, 4, 16, 0}, data = (const u8*)known, bytes = sizeof known;
    } else {
        const HANDLE file = CreateFileW(path, 0x80000000, 1, 0, 3, 0, 0);
        const u32 size = GetFileSize(file, 0);
        u8* wav = VirtualAlloc(0, size + 4096, 0x3000, 4);
        u32 got = 0;
        if (!ReadFile(file, wav, size, &got, 0) || got < 44 || *(u32*)wav != 0x46464952) { say("no WAV file\n"); ExitProcess(1); }
        for (u32 at = 12; at + 8 <= size;) {
            const u32 id = *(u32*)(wav + at), len = *(u32*)(wav + at + 4);
            if (id == 0x20746D66) memcpy(&own, wav + at + 8, 16);
            if (id == 0x61746164) data = wav + at + 8, bytes = len;
            at += 8 + len + (len & 1);
        }
        if (!data || !own.block) { say("no sound in it\n"); ExitProcess(1); }
    }
    const u32 frames = bytes / own.block;

    CoInitializeEx(0, 0);
    void *devices = 0, *device = 0, *client = 0, *render = 0, *clock = 0;
    MUST("enumerator", CoCreateInstance(&kEnumerator, 0, 0x17, &kIEnumerator, &devices));
    i32 e = 0;
    for (int i = 0; i < 100 && (e = CALL(devices, 4, 0, 0, &device)); ++i) Sleep(100);
    MUST("default device", e);
    MUST("activate", CALL(device, 3, &kClient, 0x17, 0, &client));
    Format* mix = 0;
    for (int i = 0; i < 100 && (e = CALL(client, 8, &mix)) == (i32)0x88890010; ++i) Sleep(100);  // its service is still starting
    MUST("mix format", e);
    if (!test) say("the engine mixes %d channels, %d Hz, %d bits; the file has %d, %d, %d and %d frames\n", mix->channels, mix->rate, mix->bits, own.channels, own.rate, own.bits, frames);
    if (!convert && (mix->bits != 32 || mix->rate != own.rate || mix->channels != own.channels)) ExitProcess(1);
    // AUTOCONVERTPCM, SRC_DEFAULT_QUALITY
    MUST("initialize", CALL(client, 3, 0, convert ? 0x88000000 : 0, (u64)2000000, (u64)0, convert ? &own : mix, 0));
    u32 room = 0;
    u64 latency = 0, usual = 0, least = 0;
    MUST("buffer size", CALL(client, 4, &room));
    MUST("latency", CALL(client, 5, &latency));
    MUST("period", CALL(client, 9, &usual, &least));
    if (!test) say("a buffer of %d frames, latency %d us, period %d us\n", room, (u32)latency / 10, (u32)usual / 10);
    MUST("render", CALL(client, 14, &kRender, &render));
    MUST("clock", CALL(client, 14, &kClock, &clock));
    u64 frequency = 0, position = 0, last = 0;
    MUST("frequency", CALL(clock, 3, &frequency));
    u32 at = 0, back = 0, empty = 0, told = 0;
    u64 begun = 0;
    for (int running = 0;;) {
        u32 waiting = 0;
        MUST("padding", CALL(client, 6, &waiting));
        if (running && !waiting && at < frames) ++empty;
        u32 k = room - waiting;
        if (k > frames - at) k = frames - at;
        if (k) {
            u8* to = 0;
            MUST("get buffer", CALL(render, 3, k, &to));
            if (convert) memcpy(to, data + (u64)at * own.block, (u64)k * own.block);
            else for (u32 i = 0; i < k * own.channels; ++i) ((float*)to)[i] = ((const short*)data)[at * own.channels + i] / 32768.0f;
            MUST("release buffer", CALL(render, 4, k, 0));
            at += k;
        }
        if (!running) {
            MUST("start", CALL(client, 10));
            u64 t = 0, per_second = 1;
            QueryPerformanceCounter(&t), QueryPerformanceFrequency(&per_second);
            if (!test) at_time("started at", t, per_second);
            begun = GetTickCount64();
            running = 1;
        }
        CALL(clock, 4, &position, 0);
        if (!test && !told && GetTickCount64() - begun > 1500) {  // what a program that shows pictures to a sound goes by
            u64 when = 0;
            CALL(clock, 4, &position, &when);
            u64 rest = 0;
            say("the clock says frame %d ", (u32)divide(position, divide(frequency, own.rate, &rest), &rest));
            at_time("is heard at", when, 10000000);
            told = 1;
        }
        if (position < last) ++back;
        last = position;
        if (at == frames && !waiting) break;
        if (GetTickCount64() - begun > frames / (own.rate / 100) * 10 + 5000) { say("it does not go on\n"); break; }
        Sleep(20);
    }
    Sleep(200);
    CALL(clock, 4, &position, 0);
    const u32 took = (u32)(GetTickCount64() - begun);
    if (test) say("played %d frames, position %s, back %d times\n", at, (u32)position / ((u32)frequency / 1000) == FRAMES / 48 ? "at the end" : "ELSEWHERE", back);
    else say("played: %d of %d ms, position %d ms, back %d times, buffer empty %d times\n", took - 200, frames / (own.rate / 100) * 10,
        frequency >= 1000 ? (u32)position / ((u32)frequency / 1000) : 0, back, empty);
    MUST("stop", CALL(client, 11));
    ExitProcess(0);
}
