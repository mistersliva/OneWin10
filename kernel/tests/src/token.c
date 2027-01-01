// Tokens of app containers: one is made twice, by the system service and by CreateAppContainerToken, everything in
// it is read back, and a process that runs with it looks at itself.
// link: ntdll.dll kernelbase.dll sechost.dll
#include "test.h"
u64 __getReg(int);
#pragma intrinsic(__getReg)

typedef struct { u16 length, size; const u16* text; } String;
typedef struct { void* sid; u64 attributes; } SidAndAttributes;
typedef struct { void* package; SidAndAttributes* capabilities; u32 count, reserved; } SecurityCapabilities;
typedef struct { String name; u16 type, reserved; u32 flags, count; const void* values; } Attribute;
typedef struct { u16 version, reserved; u32 count; const Attribute* list; } Attributes;
typedef struct { u32 size; u16 *reserved, *desktop, *title; u32 x[8]; u16 show, cb; void* r2; HANDLE in, out, err; } Startup;
typedef struct { HANDLE process, thread; u32 pid, tid; } ProcessInfo;

IMPORT u32 NtCreateLowBoxToken(HANDLE*, HANDLE, u32, void*, void*, u32, SidAndAttributes*, u32, HANDLE*);
IMPORT u32 NtAdjustPrivilegesToken(HANDLE, int, const void*, u32, void*, u32*);
IMPORT u32 NtFilterToken(HANDLE, u32, void*, void*, void*, HANDLE*);
IMPORT u32 NtOpenProcessToken(HANDLE, u32, HANDLE*);
IMPORT u32 NtQueryInformationToken(HANDLE, u32, void*, u32, u32*);
IMPORT u32 NtSetInformationToken(HANDLE, u32, const void*, u32);
IMPORT u32 NtQuerySecurityAttributesToken(HANDLE, const String*, u32, void*, u32, u32*);
IMPORT u32 NtDuplicateToken(HANDLE, u32, void*, u32, u32, HANDLE*);
IMPORT u32 NtRevertContainerImpersonation(void);
IMPORT u32 NtImpersonateAnonymousToken(HANDLE);
IMPORT u32 NtImpersonateThread(HANDLE, HANDLE, const void*);
IMPORT u32 NtOpenThreadToken(HANDLE, u32, u8, HANDLE*);
IMPORT int RevertToSelf(void);
IMPORT u32 RtlSidHashInitialize(const void*, u32, void*);
IMPORT u32 RtlDeriveCapabilitySidsFromName(const String*, void*, void*);
IMPORT u32 RtlCheckTokenCapability(HANDLE, void*, u8*);
IMPORT u32 RtlQueryPackageIdentity(HANDLE, u16*, u64*, u16*, u64*, u8*);
IMPORT u32 RtlConvertSidToUnicodeString(String*, void*, u8);
IMPORT u32 NtClose(HANDLE);
typedef struct { u32 length; HANDLE root; const String* name; u32 attributes; void *descriptor, *quality; } ObjectAttributes;
IMPORT u32 NtCreateEvent(HANDLE*, u32, const ObjectAttributes*, u32, u8);
IMPORT u32 NtOpenEvent(HANDLE*, u32, const ObjectAttributes*);
IMPORT int CreateAppContainerToken(HANDLE, SecurityCapabilities*, HANDLE*);
IMPORT int CreateProcessAsUserW(HANDLE, const u16*, u16*, void*, void*, int, u32, void*, const u16*, Startup*, ProcessInfo*);
IMPORT int AccessCheck(void*, HANDLE, u32, u32*, void*, u32*, u32*, int*);
IMPORT int CloseHandle(HANDLE);
IMPORT int ConvertStringSecurityDescriptorToSecurityDescriptorW(const u16*, u32, void**, u32*);
IMPORT int GetAppContainerNamedObjectPath(HANDLE, void*, u32, u16*, u32*);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int SetEvent(HANDLE);
IMPORT int GetExitCodeProcess(HANDLE, u32*);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT u16* GetCommandLineW(void);
IMPORT void* GetProcessHeap(void);

static u8 package[] = {1, 8, 0, 0, 0, 0, 0, 15, 2, 0, 0, 0, 1, 0, 0, 1, 2, 0, 0, 2, 3, 0, 0, 3, 4, 0, 0, 4, 5, 0, 0, 5, 6, 0, 0, 6, 7, 0, 0, 7};
static u8 internet[] = {1, 2, 0, 0, 0, 0, 0, 15, 3, 0, 0, 0, 1, 0, 0, 0};  // S-1-15-3-1
static u8 pictures[] = {1, 2, 0, 0, 0, 0, 0, 15, 3, 0, 0, 0, 4, 0, 0, 0};
static const u8 everyone[] = {1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0};
static const u8 all_packages[] = {1, 2, 0, 0, 0, 0, 0, 15, 2, 0, 0, 0, 1, 0, 0, 0};
static u8 buffer[65536];
static int bad;

static u64 length(const u16* s) { u64 n = 0; while (s[n]) ++n; return n; }
static String string(const u16* s) { String r = {(u16)(2 * length(s)), (u16)(2 * length(s) + 2), s}; return r; }

static void check(const char* what, int ok) {
    say("  %s: %s\n", what, ok ? "right" : "WRONG");
    if (!ok) ++bad;
}
static void say_sid(const char* what, void* sid, u32 attributes) {
    static u16 text[256];
    String s = {0, sizeof text, text};
    if (!sid) { say("  %s: none\n", what); return; }
    if (RtlConvertSidToUnicodeString(&s, sid, 0)) { say("  %s: not a SID\n", what); return; }
    text[s.length / 2] = 0;
    say("  %s: %S %x\n", what, text, attributes);
}
static u32 number(HANDLE t, u32 class) {
    u32 v = 0, n, s = NtQueryInformationToken(t, class, &v, 4, &n);
    return s ? s : v;
}
static void* read(HANDLE t, u32 class) {
    u32 n, s = NtQueryInformationToken(t, class, buffer, sizeof buffer, &n);
    if (s) say("  class %d: %x\n", class, s), ++bad;
    return buffer;
}

typedef struct { u8 revision, z; u16 control; u32 pad; const void *owner, *group; void *sacl, *dacl; } Descriptor;
static int allows(Descriptor* sd, HANDLE t, u32 asked) {
    u32 map[4] = {1, 2, 4, 7}, set[16], n = sizeof set, got = 0;
    int yes = 0;
    HANDLE imp = 0;
    struct { u32 size, level; u8 tracking, effective; } qos = {12, 2, 0, 0};
    struct { u32 size; HANDLE root; void* name; u32 attributes; void *sd, *qos; } oa = {48, 0, 0, 0, 0, &qos};
    u32 s = NtDuplicateToken(t, 0x2000000, &oa, 0, 2, &imp);
    if (s) say("  impersonation token: %x\n", s);
    if (!AccessCheck(sd, imp, asked, map, set, &n, &got, &yes)) say("  access check: error %d\n", GetLastError()), ++bad;
    NtClose(imp);
    return yes;
}

static int may(HANDLE t, const void* sid, u32 size, const void* sid2, u32 size2) {
    Descriptor sd = {1, 0, 4, 0, everyone, everyone};
    u8 acl[128] = {2, 0, (u8)(8 + 8 + size + (sid2 ? 8 + size2 : 0)), 0, sid2 ? 2 : 1}, *a = acl + 8;
    a[2] = (u8)(8 + size), a[4] = 1;
    memcpy(a + 8, sid, size);
    if (sid2) a += 8 + size, a[2] = (u8)(8 + size2), a[4] = 1, memcpy(a + 8, sid2, size2);
    sd.dacl = acl;
    return allows(&sd, t, 1);
}

// Whether it may write to what everyone may, all app containers too, and what has this integrity level.
static int writes(HANDLE t, u32 to) {
    u8 label[28] = {2, 0, 28, 0, 1, 0, 0, 0, 0x11, 0, 20, 0, 1, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 16};
    u8 acl[52] = {2, 0, 52, 0, 2, 0, 0, 0, 0, 0, 20, 0, 7};
    memcpy(label + 24, &to, 4);
    memcpy(acl + 16, everyone, 12);
    acl[30] = 24, acl[32] = 7;
    memcpy(acl + 36, all_packages, 16);
    Descriptor sd = {1, 0, 0x14, 0, everyone, everyone, label, acl};
    return allows(&sd, t, 2);
}
static u32 set_policy(HANDLE t, u32 to, u32 size) {
    u32 policy[2] = {to, 0};
    return NtSetInformationToken(t, 27, policy, size);
}

// What must be the same however the token came here.
static void look(HANDLE t) {
    say("  app container %d, integrity ", number(t, 29));
    say("%x\n", *(u32*)(*(u8**)read(t, 25) + 8));
    SidAndAttributes* user = read(t, 1);
    say_sid("user", user->sid, 0);
    say_sid("package", *(void**)read(t, 31), 0);
    u32* g = read(t, 30);
    SidAndAttributes* list = (SidAndAttributes*)(g + 2);
    for (u32 i = 0; i < *g; ++i) say_sid("capability", list[i].sid, (u32)list[i].attributes);
    check("number", number(t, 32) != 0 && !(number(t, 32) >> 30));

    u8* info = read(t, 22);
    static u8 hash[0x110];
    for (int i = 0; i < 2; ++i) {
        u8* h = *(u8**)(info + (i ? 0x40 : 0));
        RtlSidHashInitialize(*(void**)(h + 8), *(u32*)h, hash);
        int same = *(u32*)h != 0;
        for (u32 k = 0; k < sizeof hash; ++k) same &= hash[k] == h[k];
        check(i ? "hash of the capabilities" : "hash of the groups", same);
    }
    check("package in the access information", *(u8**)(info + 0x38) && (*(u8**)(info + 0x38))[1] == 8);
    check("number in the access information", *(u32*)(info + 0x30) == number(t, 32));

    u8 has = 9;
    u32 s = RtlCheckTokenCapability(t, internet, &has);
    check("has internetClient", !s && has == 1);
    s = RtlCheckTokenCapability(t, pictures, &has);
    check("has not picturesLibrary", !s && !has);
    check("may not what everyone may", !may(t, everyone, sizeof everyone, 0, 0));
    check("may what all packages may too", may(t, everyone, sizeof everyone, all_packages, sizeof all_packages));
    check("may not what only packages may", !may(t, all_packages, sizeof all_packages, 0, 0));

    static u16 name[256], app[256];
    u64 n = sizeof name, m = sizeof app;
    s = RtlQueryPackageIdentity(t, name, &n, app, &m, 0);
    say("  identity: %x %S, %S\n", s, s ? L"" : name, s ? L"" : app);
}

static void claim(HANDLE t) {
    static const u16 id[] = L"WIN://SYSAPPID", pkg[] = L"WIN://PKG";
    String values[3] = {string(L"Test.App_1.0.0.0_arm64__8wekyb3d8bbwe"), string(L"App"), string(L"Test.App_8wekyb3d8bbwe")};
    u64 flags[2] = {0x20001, 0};
    Attribute a[2] = {{string(id), 3, 0, 0, 3, values}, {string(pkg), 2, 0, 0, 2, flags}};
    Attributes all = {1, 0, 2, a};
    u32 operations[2] = {4, 4};  // replace
    struct { const Attributes* attributes; const u32* operations; } change = {&all, operations};
    say("  attributes set: %x\n", NtSetInformationToken(t, 39, &change, sizeof change));
    String ask[2] = {string(pkg), string(L"WIN://NOTHING")};
    u32 n = 0, s = NtQuerySecurityAttributesToken(t, ask, 1, 0, 0, &n);
    check("size of an attribute", s == 0xC0000023 && n > 0x38);
    s = NtQuerySecurityAttributesToken(t, ask, 1, buffer, n, &n);
    Attributes* got = (Attributes*)buffer;
    check("attribute", !s && got->count == 1 && got->list->type == 2 && got->list->count == 2 && *(u64*)got->list->values == 0x20001);
    check("attribute that is not there", NtQuerySecurityAttributesToken(t, ask, 2, buffer, sizeof buffer, &n) == 0xC0000225);
}

// Behind the container's "RPC Control" is the common one: its programs find the system's servers there, but what
// they make themselves is theirs.
static HANDLE named(const u16* path, int make, u32* status) {
    HANDLE h = 0;
    String n = string(path);
    ObjectAttributes a = {sizeof a, 0, &n, 0x40};
    // As the system's servers do; without it a program in an app container finds the name and may not open it (security.c).
    if (make) ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;WD)(A;;GA;;;AC)", 1, &a.descriptor, 0);
    *status = make ? NtCreateEvent(&h, 0x1F0003, &a, 0, 0) : NtOpenEvent(&h, 0x100000, &a);
    return h;
}
static void look_behind(const u16* container) {
    static u16 path[400], leaf[] = L"\\RPC Control\\token-test";
    u64 n = 0, m = length(container);
    memcpy(path, L"\\Sessions\\0\\", 24), n = 12;
    memcpy(path + n, container, 2 * m), n += m;
    memcpy(path + n, leaf, sizeof leaf);
    u32 opened, made, s;
    HANDLE common = named(path, 0, &opened);
    named(path, 1, &made);
    check("the system's servers", opened == 0 && WaitForSingleObject(common, 0) == 0);
    check("a name of its own", made == 0);
    HANDLE again = named(path, 0, &s);
    check("which is found first", s == 0 && WaitForSingleObject(again, 0) == 258);
    memcpy(path + 12 + m, L"\\Global\\token-test", 40);
    named(path, 0, &s);
    check("the global names", s == 0);
}

static void child(int with_directories) {
    HANDLE t;
    say("in the process\n");
    NtOpenProcessToken((HANDLE)-1, 8, &t);
    look(t);
    static u16 name[256];
    u32 n = 256;
    // Bits 4 and 5 of the PEB: a packaged process, an app container. (GetCurrentPackageFullName wants more: what
    // the activation of an app puts into the process parameters.)
    check("PEB", (*(u8*)(*(u64*)(__getReg(18) + 0x60) + 3) & 0x30) == (RtlQueryPackageIdentity(t, name, &(u64){512}, 0, 0, 0) ? 0x20 : 0x30));
    say("  objects: %d ", GetAppContainerNamedObjectPath(0, 0, 256, name, &n));
    say("%S\n", name);
    if (with_directories) look_behind(name);
    HANDLE event = CreateEventW(0, 1, 0, L"Of the container");
    say("  event: %d\n", event ? 0 : GetLastError());
    ExitProcess(bad ? 1 : 0);
}

static void run(HANDLE t, int with_directories) {
    static u16 path[300], line[320];
    GetModuleFileNameW(0, path, 300);
    u64 n = length(path);
    memcpy(line, path, 2 * n);
    memcpy(line + n, with_directories ? L" 2 child" : L" 1 child", 18);
    Startup si = {sizeof si};
    ProcessInfo pi = {0};
    u32 code = 99;
    if (!CreateProcessAsUserW(t, path, line, 0, 0, 1, 0, 0, L"C:\\", &si, &pi)) {
        say("  no process: error %d\n", GetLastError());
        ++bad;
        return;
    }
    WaitForSingleObject(pi.process, 20000);
    GetExitCodeProcess(pi.process, &code);
    HANDLE its = 0;
    say("its token, seen from outside: %x\n", NtOpenProcessToken(pi.process, 8, &its));
    if (its) look(its);
    check("end of the process", code == 0);
}

// The thread acts as nobody, and then as itself.
static void impersonate(void) {
    const HANDLE self = (HANDLE)-2;
    const struct { u32 size, level; u8 tracking, effective; } identify = {12, 1, 0, 0}, impersonate = {12, 2, 0, 0};
    HANDLE t = 0;
    say("anonymous: %x\n", NtImpersonateAnonymousToken(self));
    say("its token: %x\n", NtOpenThreadToken(self, 8, 1, &t));
    if (t) {
        SidAndAttributes* user = read(t, 1);
        say_sid("user", user->sid, 0);
        check("no groups but the integrity level", *(u32*)read(t, 2) == 1);
        check("is nobody of everyone", !may(t, everyone, sizeof everyone, 0, 0));
        check("type and level", number(t, 8) == 2 && number(t, 9) == 2);
        NtClose(t);
    }
    RevertToSelf();
    check("reverted", NtOpenThreadToken(self, 8, 1, &t) == 0xC000007C);
    say("as itself, to identify: %x\n", NtImpersonateThread(self, self, &identify));
    check("level 1", !NtOpenThreadToken(self, 8, 1, &t) && number(t, 9) == 1);
    NtClose(t);
    check("no more than that from there", NtImpersonateThread(self, self, &impersonate) == 0xC00000A5);
    RevertToSelf();
    check("no such thread", NtImpersonateThread(self, (HANDLE)0x7770, &identify) == 0xC0000008);
}

static u32 level(HANDLE t) {
    const u8* sid = ((SidAndAttributes*)read(t, 25))->sid;
    return *(u32*)(sid + 8);
}
static u32 set_level(HANDLE t, u32 to) {
    u8 sid[] = {1, 1, 0, 0, 0, 0, 0, 16, 0, 0, 0, 0};
    memcpy(sid + 8, &to, 4);
    SidAndAttributes label = {sid, 0x20};
    return NtSetInformationToken(t, 25, &label, sizeof label);
}
static u32 turn_on(HANDLE t, u32 luid) {
    u32 one[] = {1, luid, 0, 2};
    return NtAdjustPrivilegesToken(t, 0, one, 0, 0, 0);
}
static int has_privilege(HANDLE t, u32 luid) {
    const u32* p = read(t, 3);
    for (u32 i = 0; i < *p; ++i)
        if (p[1 + 3 * i] == luid) return 1;
    return 0;
}

// A higher integrity level is for the system to give, and takes an app container's token out of its container.
static void raise(HANDLE own, HANDLE low, int system) {
    HANDLE t = 0;
    say("the integrity level, by %s\n", system ? "the system" : "the user");
    check("a copy of the container's token", !NtDuplicateToken(low, 0x2000000, 0, 0, 2, &t) && level(t) == 0x1000);
    check("no level above the system's", set_level(t, 0x5000) == 0xC0000446);
    u32 s = set_level(t, 0x2000);
    if (!system) {
        check("may not be raised", s == 0xC0000061 && level(t) == 0x1000 && number(t, 29) == 1);
    } else {
        check("raised to medium", s == 0 && level(t) == 0x2000);
        check("no container any more", number(t, 29) == 0 && number(t, 32) == 0 && *(u64*)read(t, 31) == 0 && *(u32*)read(t, 30) == 0);
        check("may what everyone may", may(t, everyone, sizeof everyone, 0, 0));
        check("the other is as it was", number(low, 29) == 1 && level(low) == 0x1000);
    }
    NtClose(t);
    // TokenMandatoryPolicy: 1, that it does not write to what has a higher level, 2 for the programs it starts
    NtDuplicateToken(low, 0x2000000, 0, 0, 2, &t);
    check("does not write to what has a higher level", number(t, 27) == 1 && !writes(t, 0x3000));
    if (!system) {
        check("which stays so without the privilege", set_policy(t, 0, 4) == 0xC0000061 && number(t, 27) == 1);
    } else {
        HANDLE copy = 0;
        check("does, with that rule off; the other does not", !set_policy(t, 0, 4) && number(t, 27) == 0 && writes(t, 0x3000) && !writes(low, 0x3000));
        check("so does a copy", !NtDuplicateToken(t, 0x2000000, 0, 0, 2, &copy) && number(copy, 27) == 0 && writes(copy, 0x3000));
        NtClose(copy);
        check("no more, with the rule on", !set_policy(t, 3, 4) && number(t, 27) == 3 && !writes(t, 0x3000));
        check("no other rule, no other size, not for a token in use",
              set_policy(t, 4, 4) == 0xC000000D && set_policy(t, 0, 8) == 0xC0000004 && set_policy(own, 1, 4) == 0xC000012B);
    }
    NtClose(t);
    NtDuplicateToken(own, 0x2000000, 0, 0, 2, &t);
    int before = has_privilege(t, 20);  // SeDebugPrivilege
    check("lowered to medium", !set_level(t, 0x2000) && level(t) == 0x2000);
    check("without an administrator's privileges", before && !has_privilege(t, 20) && has_privilege(t, 23));
    NtClose(t);
}

void start(void) {
    const u16* line = GetCommandLineW();
    u64 n = length(line);
    if (n > 5 && line[n - 5] == 'c' && line[n - 1] == 'd') child(line[n - 7] == '2');
    int only_raise = n > 5 && line[n - 5] == 'r' && line[n - 1] == 'e';

    HANDLE own, low = 0, low2 = 0;
    NtOpenProcessToken((HANDLE)-1, 0x2000000, &own);
    if (only_raise) {
        NtCreateLowBoxToken(&low, own, 0x2000000, 0, package, 0, 0, 0, 0);
        raise(own, low, 1);
        ExitProcess(bad ? 1 : 0);
    }
    say("this process: app container %d, number %d, package identity %x\n", number(own, 29), number(own, 32),
        RtlQueryPackageIdentity(own, 0, 0, 0, 0, 0));
    check("restricts nothing", NtRevertContainerImpersonation() == 0xC0000001 && may(own, everyone, sizeof everyone, 0, 0));

    impersonate();

    static u8 group[64], derived[64];
    String system_apps = string(L"lpacCom");
    say("capability from a name: %x\n", RtlDeriveCapabilitySidsFromName(&system_apps, group, derived));
    SidAndAttributes capabilities[2] = {{internet, 4}, {derived, 4}};
    say("a token with the system service: %x\n", NtCreateLowBoxToken(&low, own, 0x2000000, 0, package, 2, capabilities, 0, 0));
    claim(low);
    look(low);
    run(low, 0);

    SidAndAttributes twice[2] = {{internet, 4}, {internet, 4}};
    HANDLE none;
    check("a capability twice is refused", NtCreateLowBoxToken(&none, own, 0x2000000, 0, package, 2, twice, 0, 0) == 0xC000000D);
    package[1] = 7;
    check("a short package SID is refused", NtCreateLowBoxToken(&none, own, 0x2000000, 0, package, 0, 0, 0, 0) == 0xC000A202);
    package[1] = 8;

    SecurityCapabilities sc = {package, capabilities, 2, 0};
    int ok = CreateAppContainerToken(own, &sc, &low2);
    say("CreateAppContainerToken: %d\n", ok ? 0 : GetLastError());
    if (ok) {  // it has also made the directories for the names of the container's objects
        check("the same number again", number(low2, 32) == number(low, 32));
        u32 s;
        HANDLE server = named(L"\\RPC Control\\token-test", 1, &s), global = named(L"\\BaseNamedObjects\\token-test", 1, &s);
        SetEvent(server);
        run(low2, 1);
        NtClose(server), NtClose(global);
    }

    // Administrators only to deny, no privileges but one, and restricted to everyone.
    static u8 admins[] = {1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 32, 2, 0, 0};
    struct { u32 count, pad; SidAndAttributes one; } deny = {1, 0, {admins, 0}}, only = {1, 0, {(void*)everyone, 0}};
    HANDLE less = 0;
    int before = may(own, admins, sizeof admins, 0, 0);
    say("a restricted token: %x\n", NtFilterToken(own, 1, &deny, 0, &only, &less));
    check("is no administrator", before && !may(less, admins, sizeof admins, 0, 0) && may(less, everyone, sizeof everyone, 0, 0));
    check("has one privilege", *(u32*)read(less, 3) == 1);
    check("cannot turn on another", turn_on(less, 20) == 0x106 && turn_on(less, 23) == 0);
    check("nor can a container's, though it has it", has_privilege(low, 20) && turn_on(low, 20) == 0x106 && turn_on(low, 33) == 0);
    // The registry has a list for the package of the phone's shell: SeShutdown and SeIncreaseBasePriority, but not SeTimeZone.
    static const u32 dwm[] = {0x801, 0xF000000, 0x2, 0xDD7E8079, 0x697A2A81, 0xF977563F, 0x495BEF6E, 0xD2BDEE86, 0x6557A001, 0x28B89C93};
    HANDLE shell = 0;
    say("a token for the shell: %x\n", NtCreateLowBoxToken(&shell, own, 0x2000000, 0, (void*)dwm, 0, 0, 0, 0));
    check("the shell can shut the phone down", turn_on(shell, 19) == 0 && turn_on(shell, 14) == 0 && turn_on(shell, 33) == 0);
    check("and nothing else", turn_on(shell, 34) == 0x106 && turn_on(shell, 20) == 0x106 && turn_on(low, 19) == 0x106);
    check("says that it is restricted", number(less, 40) == 1 && *(u32*)read(less, 11) == 1);
    raise(own, low, 0);
    say(bad ? "%d things are wrong\n" : "all right\n", bad);
    ExitProcess(bad ? 1 : 0);
}
