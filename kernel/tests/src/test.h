// What the tests share: the few Windows declarations they need, and output without a C runtime.
#pragma once
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef short i16;
typedef int i32;
typedef unsigned long long u64;
typedef long long i64;
typedef void* HANDLE;
typedef struct { u32 a; u16 b, c; u8 d[8]; } GUID;

#define IMPORT __declspec(dllimport)
IMPORT HANDLE GetStdHandle(u32);
IMPORT int WriteFile(HANDLE, const void*, u32, u32*, void*);
IMPORT void ExitProcess(u32);
IMPORT u32 GetLastError(void);
IMPORT u32 GetTickCount(void);

int _fltused;
void* memset(void* d, int c, __SIZE_TYPE__ n) { for (u8* p = d; n--;) *p++ = (u8)c; return d; }
void* memcpy(void* d, const void* s, __SIZE_TYPE__ n) { u8* p = d; for (const u8* q = s; n--;) *p++ = *q++; return d; }

static void put(const char* s, u64 n) { u32 done; WriteFile(GetStdHandle((u32)-11), s, (u32)n, &done, 0); }

// %s a string, %S a wide one, %d %x 32 bits, %p 64 bits.
static void say(const char* f, ...) {
    char b[1024];
    u64 n = 0;
    __builtin_va_list a;
    __builtin_va_start(a, f);
    for (; *f && n < sizeof b - 80; ++f) {
        if (*f != '%') { b[n++] = *f; continue; }
        char t[24];
        int i = 0;
        switch (*++f) {
            case 's': for (const char* s = __builtin_va_arg(a, const char*); *s && n < sizeof b - 80;) b[n++] = *s++; break;
            case 'S': for (const u16* s = __builtin_va_arg(a, const u16*); s && *s && n < sizeof b - 80;) b[n++] = (char)*s++; break;
            case 'd': {
                i32 v = __builtin_va_arg(a, i32);
                u32 m = v < 0 ? 0u - (u32)v : (u32)v;
                if (v < 0) b[n++] = '-';
                do t[i++] = (char)('0' + m % 10); while (m /= 10);
                while (i) b[n++] = t[--i];
                break;
            }
            default: {
                u64 v = *f == 'p' ? __builtin_va_arg(a, u64) : __builtin_va_arg(a, u32);
                do t[i++] = "0123456789abcdef"[v & 15]; while (v >>= 4);
                while (i) b[n++] = t[--i];
            }
        }
    }
    put(b, n);
}
