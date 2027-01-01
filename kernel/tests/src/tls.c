// Whole https requests as in https.c, with schannel.dll itself instead of WinHTTP: lsass.exe does the handshakes, this
// program encrypts and sends. The server is tests/https.py, on port N of 127.0.0.1.
// link: kernelbase.dll sspicli.dll ws2_32.dll
#include "test.h"
typedef __UINTPTR_TYPE__ uptr;
typedef struct { uptr low, high; } Handle;
typedef struct { u32 bytes, type; void* data; } Buffer;
typedef struct { u32 version, count; Buffer* all; } Buffers;
typedef struct { u32 version, certificates; void *all, *roots; u32 mappers; void* mapper; u32 algorithms; u32* algorithm; u32 protocols, least, most, life, flags, format; } Credentials;
typedef struct { u32 header, trailer, most, buffers, block; } Sizes;
typedef struct { u16 family, port; u32 address; u8 zero[8]; } Address;
IMPORT i32 AcquireCredentialsHandleW(u16*, u16*, u32, void*, void*, void*, void*, Handle*, i64*);
IMPORT i32 InitializeSecurityContextW(Handle*, Handle*, const u16*, u32, u32, u32, Buffers*, u32, Handle*, Buffers*, u32*, i64*);
IMPORT i32 QueryContextAttributesW(Handle*, u32, void*);
IMPORT i32 EncryptMessage(Handle*, u32, Buffers*, u32);
IMPORT i32 DecryptMessage(Handle*, Buffers*, u32, u32*);
IMPORT i32 DeleteSecurityContext(Handle*);
IMPORT i32 FreeCredentialsHandle(Handle*);
IMPORT i32 FreeContextBuffer(void*);
IMPORT int WSAStartup(u16, void*);
IMPORT uptr socket(int, int, int);
IMPORT int connect(uptr, const Address*, int);
IMPORT int send(uptr, const void*, int, int);
IMPORT int recv(uptr, void*, int, int);
IMPORT int closesocket(uptr);
IMPORT u16* GetCommandLineW(void);
IMPORT HANDLE CreateThread(void*, uptr, u32 (*)(void*), void*, u32, u32*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int GetExitCodeThread(HANDLE, u32*);
IMPORT void Sleep(u32);

enum { ASK = 20000, ANSWER = 100000, ROUNDS = 200, THREADS = 4, ROOM = 1 << 16 };
enum { FLAGS = 0x8C11C, MORE = 0x90312, INCOMPLETE = (i32)0x80090318, DATA = 1, TOKEN = 2, EXTRA = 5, TRAILER = 6, HEADER = 7 };
static u16 g_port;
static u8 g_room[THREADS + 1][2][ROOM];
static const char* const steps[] = {"nothing", "credentials", "connecting", "the handshake", "encrypting", "decrypting", "the answer"};

static u32 length(const char* s) { u32 n = 0; while (s[n]) ++n; return n; }

// 0: all of the answer came, and it was right. Otherwise the step that failed, and why.
static u32 request(u32 thread, u32 n, i32* why) {
    static u16 provider[] = L"Microsoft Unified Security Protocol Provider";
    static const char head[] = "POST /100000 HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 20000\r\n\r\n";
    u8 *in = g_room[thread][0], *out = g_room[thread][1];
    Credentials d = {4};
    d.flags = 0x18;  // any certificate, and none of our own
    Handle cred, context;
    i64 expiry;
    if ((*why = AcquireCredentialsHandleW(0, provider, 2, 0, &d, 0, 0, &cred, &expiry))) return 1;
    u32 step = 2, have = 0, attributes, sum = 0, total = 0, ends = 0;  // ends: how much of the empty line before the body has come
    int first = 1;
    Sizes z;
    const uptr s = socket(2, 1, 6);
    const Address to = {2, (u16)(g_port << 8 | g_port >> 8), 0x0100007F};
    if (connect(s, &to, sizeof to)) { *why = (i32)GetLastError(); goto end; }
    for (step = 3;;) {
        Buffer given[2] = {{have, TOKEN, in}, {0, 0, 0}}, made = {0, TOKEN, 0};
        Buffers gave = {0, 2, given}, make = {0, 1, &made};
        *why = InitializeSecurityContextW(&cred, first ? 0 : &context, L"127.0.0.1", FLAGS, 0, 0x10, first ? 0 : &gave, 0, &context, &make, &attributes, &expiry);
        if (*why != INCOMPLETE) {
            if (made.bytes) send(s, made.data, (int)made.bytes, 0), FreeContextBuffer(made.data);
            const u32 rest = !first && given[1].type == EXTRA ? given[1].bytes : 0;
            memcpy(in, in + have - rest, rest), have = rest;
            if (!*why) break;
            if (*why != MORE) { if (first) goto end; goto done; }
            first = 0;
            if (rest) continue;
        }
        const int got = recv(s, in + have, (int)(ROOM - have), 0);
        if (got <= 0) { *why = got; goto done; }
        have += (u32)got;
    }
    step = 4;
    if ((*why = QueryContextAttributesW(&context, 4, &z))) goto done;
    for (u32 at = 0, all = length(head) + ASK; at < all;) {
        u32 k = 0;
        for (; k < 16000 && at < all; ++k, ++at) {
            const u32 i = at - length(head);
            if (at < length(head)) out[z.header + k] = (u8)head[at];
            else sum += out[z.header + k] = (u8)(i * n);
        }
        Buffer b[4] = {{z.header, HEADER, out}, {k, DATA, out + z.header}, {z.trailer, TRAILER, out + z.header + k}, {0, 0, 0}};
        Buffers m = {0, 4, b};
        if ((*why = EncryptMessage(&context, 0, &m, 0))) goto done;
        send(s, out, (int)(b[0].bytes + b[1].bytes + b[2].bytes), 0);
    }
    for (step = 5; total < ANSWER;) {
        Buffer b[4] = {{have, DATA, in}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
        Buffers m = {0, 4, b};
        *why = have ? DecryptMessage(&context, &m, 0, 0) : INCOMPLETE;
        if (*why == INCOMPLETE) {
            const int got = recv(s, in + have, (int)(ROOM - have), 0);
            if (got <= 0) { *why = got; goto done; }
            have += (u32)got;
            continue;
        }
        if (*why) goto done;
        u32 rest = 0;
        for (int i = 0; i < 4; ++i) {
            const u8* p = b[i].data;
            if (b[i].type == EXTRA) rest = b[i].bytes;
            if (b[i].type != DATA) continue;
            for (u32 k = 0; k < b[i].bytes; ++k) {
                if (ends < 4) ends = p[k] == (ends & 1 ? '\n' : '\r') ? ends + 1 : p[k] == '\r';
                else if (p[k] != (u8)(total * 7 + (total >> 8) + sum)) { step = 6, *why = (i32)total; goto done; }
                else ++total;
            }
        }
        memcpy(in, in + have - rest, rest), have = rest;
    }
    step = 0;
done:
    DeleteSecurityContext(&context);
end:
    closesocket(s), FreeCredentialsHandle(&cred);
    return step;
}
static u32 many(void* thread) {
    const u32 t = (u32)(uptr)thread, count = t ? ROUNDS / THREADS : ROUNDS;
    u32 right = 0;
    for (u32 i = 0; i < count; ++i) {
        i32 why;
        const u32 step = request(t, t * 1000 + i, &why);
        if (!step) ++right;
        else if (i - right < 3) say("request %d of thread %d: %s: %x\n", i, t, steps[step], why);
    }
    return right;
}

void start(void) {
    static u8 winsock[0x200];
    WSAStartup(0x202, winsock);
    const u16* line = GetCommandLineW();
    while (*line) ++line;
    for (u32 ten = 1; line[-1] >= '0' && line[-1] <= '9'; ten *= 10) g_port += (*--line - '0') * ten;
    i32 why = 0;
    for (int i = 0; i < 600 && request(0, 0, &why) == 1; ++i) Sleep(100);  // until lsass.exe is there
    say("one after the other: %d of %d\n", many(0), ROUNDS);
    HANDLE t[THREADS];
    u32 right = 0, n;
    for (u32 i = 0; i < THREADS; ++i) t[i] = CreateThread(0, 0, many, (void*)(uptr)(i + 1), 0, 0);
    for (u32 i = 0; i < THREADS; ++i) WaitForSingleObject(t[i], 0xFFFFFFFF), n = 0, GetExitCodeThread(t[i], &n), right += n;
    say("from %d threads: %d of %d\n", THREADS, right, ROUNDS);
    ExitProcess(0);
}
