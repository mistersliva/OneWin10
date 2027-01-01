// The algorithms of bcrypt.dll, which asks the kernel for the providers by requests with addresses in them (src/nt/ksec.cpp).
// Built for ARM64 and, as arm32/crypt32.c, for ARM32: both have to say the same.
// link: kernelbase.dll bcrypt.dll
#include "test.h"
typedef struct { const u16* name; u32 type, flags; } Algorithm;
IMPORT u32 BCryptOpenAlgorithmProvider(HANDLE*, const u16*, const u16*, u32);
IMPORT u32 BCryptCloseAlgorithmProvider(HANDLE, u32);
IMPORT u32 BCryptCreateHash(HANDLE, HANDLE*, u8*, u32, u8*, u32, u32);
IMPORT u32 BCryptHashData(HANDLE, const void*, u32, u32);
IMPORT u32 BCryptFinishHash(HANDLE, u8*, u32, u32);
IMPORT u32 BCryptDestroyHash(HANDLE);
IMPORT u32 BCryptGenerateSymmetricKey(HANDLE, HANDLE*, u8*, u32, const u8*, u32, u32);
IMPORT u32 BCryptEncrypt(HANDLE, const u8*, u32, void*, u8*, u32, u8*, u32, u32*, u32);
IMPORT u32 BCryptGenRandom(HANDLE, u8*, u32, u32);
IMPORT u32 BCryptEnumAlgorithms(u32, u32*, Algorithm**, u32);
IMPORT u32 BCryptEnumProviders(const u16*, u32*, const u16***, u32);
IMPORT void BCryptFreeBuffer(void*);

static void bytes(const u8* b, int n) {
    for (int i = 0; i < n; ++i) say("%x%x", b[i] >> 4, b[i] & 15);
}

void start(void) {
    static const u16* const hashes[] = {u"MD5", u"SHA1", u"SHA256", u"SHA512"};
    static const u32 sizes[] = {16, 20, 32, 64};
    u8 out[64];
    HANDLE a = 0, h = 0;
    for (int i = 0; i < 4; ++i) {
        u32 s = BCryptOpenAlgorithmProvider(&a, hashes[i], 0, 0);
        say("%S: %x", hashes[i], s);
        if (!s && !(s = BCryptCreateHash(a, &h, 0, 0, 0, 0, 0))) {
            BCryptHashData(h, "abc", 3, 0), s = BCryptFinishHash(h, out, sizes[i], 0), BCryptDestroyHash(h);
            say(" %x ", s), bytes(out, 8);
        } else say(" %x", s);
        say("\n"), BCryptCloseAlgorithmProvider(a, 0);
    }
    static const u8 key[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15}, block[16] = {0};
    u8 iv[16] = {0};
    u32 n = 0, s = BCryptOpenAlgorithmProvider(&a, u"AES", u"Microsoft Primitive Provider", 0);
    say("AES: %x", s);
    if (!s) s = BCryptGenerateSymmetricKey(a, &h, 0, 0, key, 16, 0), say(" %x", s);
    if (!s) s = BCryptEncrypt(h, block, 16, 0, iv, 16, out, 64, &n, 0), say(" %x %d ", s, n), bytes(out, 8);
    memset(out, 0, 32), s = BCryptGenRandom(0, out, 32, 2);
    u32 zeros = 0;
    for (int i = 0; i < 32; ++i) zeros += !out[i];
    say("\nrandom: %x, filled %d\n", s, zeros < 8);

    Algorithm* all = 0;
    const u16** names = 0;
    n = 0, s = BCryptEnumAlgorithms(2, &n, &all, 0);  // hashes
    say("hash algorithms: %x, %d", s, n);
    for (u32 i = 0; !s && i < n; ++i) say(" %S", all[i].name);
    if (all) BCryptFreeBuffer(all);
    n = 0, s = BCryptEnumProviders(u"RSA", &n, &names, 0);
    say("\nproviders of RSA: %x, %d", s, n);
    for (u32 i = 0; !s && i < n; ++i) say(" \"%S\"", names[i]);
    if (names) BCryptFreeBuffer(names);
    say("\nend\n");
    ExitProcess(0);
}
