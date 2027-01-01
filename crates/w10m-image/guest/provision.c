// Makes the phone's accounts the way image creation does: a transcript of MidgroundInstallers::PreProvisionTrustees
// and AddTrustee of servicing\wcp.dll 10.0.15254 (grouptrustee.cpp), which call offlinesam.dll and offlinelsa.dll.
// Those two are Microsoft's; they build SAM and SECURITY from nothing, with every key and descriptor.
//
// provision.exe IN OUT, as the system account, with lsass running. The offline functions are for the hives of another
// installation and ask the running system's lsass for names of privileges, so they get hives of their own, below
// \Registry\Machine\Provision, and nothing of the running system comes into the result.
// IN has lines "user NAME" and "group NAME<tab>RIGHT,...<tab>MEMBER,...". OUT gets every key of the new SAM and
// SECURITY, and Control\Lsa of SYSTEM, where the boot key is (in class names) and how to get it (SecureBoot).
// w10m-image writes the one and reads the other (src/accounts.rs).
// link: ntdll.dll kernelbase.dll offlinesam.dll offlinelsa.dll
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int i32;
typedef unsigned long long u64;
typedef void* HANDLE;
typedef struct { u16 length, size; const u16* text; } String;
typedef struct { u32 length; HANDLE root; const String* name; u32 attributes; void *security, *quality; } Object;
typedef struct { String name; u8* sid; } DomainInfo;

#define IMPORT __declspec(dllimport)
IMPORT i32 LsaOfflineOpenPolicyExternal(const u16* windows, const u16* security, const u16* sam, const u16* system, HANDLE*);
IMPORT i32 LsaOfflineQueryInformationPolicy(HANDLE, u32 kind, void**);
IMPORT i32 LsaOfflineAddAccountRights(HANDLE, void* sid, String*, u32 count);
IMPORT i32 LsaOfflineClose(HANDLE);
IMPORT i32 SamOfflineConnectExternal(const u16* windows, const u16* security, const u16* sam, const u16* system, HANDLE*);
IMPORT i32 SamOfflineOpenDomain(HANDLE, void* sid, HANDLE*);
IMPORT i32 SamOfflineLookupNamesInDomain(HANDLE, u32 count, String*, u32** rids, u32** uses);
IMPORT i32 SamOfflineCreateAliasInDomain(HANDLE, String*, HANDLE*, u32* rid);
IMPORT i32 SamOfflineCreateUserInDomain(HANDLE, String*, HANDLE*, u32* rid);
IMPORT i32 SamOfflineOpenAlias(HANDLE, u32 rid, HANDLE*);
IMPORT i32 SamOfflineAddMemberToAlias(HANDLE, void* sid);
IMPORT i32 SamOfflineQueryInformationUser(HANDLE, u32 kind, void**);
IMPORT i32 SamOfflineSetInformationUser(HANDLE, u32 kind, void*);
IMPORT i32 SamOfflineCloseHandle(HANDLE);
IMPORT i32 NtOpenKey(HANDLE*, u32, Object*);
IMPORT i32 NtCreateKey(HANDLE*, u32, Object*, u32, const String* class, u32 options, u32* disposition);
IMPORT i32 NtSetValueKey(HANDLE, const String*, u32, u32 type, const void*, u32);
IMPORT i32 NtQueryKey(HANDLE, u32, void*, u32, u32*);
IMPORT i32 NtEnumerateKey(HANDLE, u32, u32, void*, u32, u32*);
IMPORT i32 NtEnumerateValueKey(HANDLE, u32, u32, void*, u32, u32*);
IMPORT i32 NtClose(HANDLE);
IMPORT HANDLE GetStdHandle(u32);
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int ReadFile(HANDLE, void*, u32, u32*, void*);
IMPORT int WriteFile(HANDLE, const void*, u32, u32*, void*);
IMPORT int CloseHandle(HANDLE);
IMPORT u32 GetLastError(void);
IMPORT const u16* GetCommandLineW(void);
IMPORT void* VirtualAlloc(void*, u64, u32, u32);
__declspec(noreturn) IMPORT void ExitProcess(u32);

int _fltused;
void* memset(void* d, int c, u64 n) { for (u8* p = d; n--;) *p++ = (u8)c; return d; }
void* memcpy(void* d, const void* s, u64 n) { u8* p = d; for (const u8* q = s; n--;) *p++ = *q++; return d; }

enum { kWindows, kSecurity, kSam, kSystem };
#define OFFLINE L"\\Registry\\Machine\\Provision"
static const u16* const kPaths[] = {L"C:\\Windows", OFFLINE L"\\SECURITY", OFFLINE L"\\SAM", OFFLINE L"\\SYSTEM"};

// ---- output ---------------------------------------------------------------------------------------------------

static HANDLE g_out;
static u8 g_buffer[1 << 16];
static u32 g_used;

static void flush(void) {
    u32 done;
    WriteFile(g_out, g_buffer, g_used, &done, 0);
    g_used = 0;
}
static void byte(u8 c) {
    if (g_used == sizeof g_buffer) flush();
    g_buffer[g_used++] = c;
}
static void ascii(const char* s) { while (*s) byte((u8)*s++); }
static void hex(const void* data, u32 n) {
    for (const u8* p = data; n--; ++p) {
        byte((u8)"0123456789abcdef"[*p >> 4]);
        byte((u8)"0123456789abcdef"[*p & 15]);
    }
}
static void number(u32 v) {
    u8 b[4] = {(u8)(v >> 24), (u8)(v >> 16), (u8)(v >> 8), (u8)v};
    hex(b, 4);
}
static void wide(const u16* s, u32 n) {  // UTF-8, but nothing here is outside ASCII; fail loudly if it is
    for (; n--; ++s) {
        if (*s < 32 || *s > 126) { ascii("<NOT ASCII>"); return; }
        byte((u8)*s);
    }
}

static void check(i32 status, const char* what, const String* name) {
    if (status >= 0) return;
    flush();
    g_out = GetStdHandle((u32)-11);
    ascii("provision: ");
    number((u32)status);
    ascii(" from ");
    ascii(what);
    if (name) {
        ascii(" for ");
        wide(name->text, name->length / 2);
    }
    ascii("\r\n");
    flush();
    ExitProcess(1);
}

// ---- accounts -------------------------------------------------------------------------------------------------

static HANDLE g_lsa, g_sam, g_domain;
static u8 g_sid[68];  // the machine's, with room for a relative id

static String string(const u16* s) {
    u16 n = 0;
    while (s[n]) ++n;
    return (String){(u16)(2 * n), (u16)(2 * n + 2), s};
}
static void* full_sid(u32 rid) {
    static u8 sid[68];
    memcpy(sid, g_sid, sizeof sid);
    memcpy(sid + 8 + 4 * sid[1]++, &rid, 4);
    return sid;
}
// 0 if there is none. use: 1 for a user, 4 for an alias.
static u32 lookup(String* name, u32 use) {
    u32 *rids = 0, *uses = 0;
    i32 s = SamOfflineLookupNamesInDomain(g_domain, 1, name, &rids, &uses);
    if ((u32)s == 0xC0000073) return 0;  // STATUS_NONE_MAPPED
    check(s, "SamOfflineLookupNamesInDomain", name);
    return uses[0] == use ? rids[0] : 0;
}
static HANDLE create_alias(const u16* text, u32* rid) {
    String name = string(text);
    HANDLE h = 0;
    check(SamOfflineCreateAliasInDomain(g_domain, &name, &h, rid), "SamOfflineCreateAliasInDomain", &name);
    return h;
}
static const u16* numbered(const u16* prefix, u32 n) {
    static u16 b[40];
    u32 i = 0;
    for (; prefix[i]; ++i) b[i] = prefix[i];
    u32 digits = 1;
    for (u32 m = n; m >= 10; m /= 10) ++digits;
    b[i + digits] = 0;
    for (u32 d = digits; d--; n /= 10) b[i + d] = (u16)('0' + n % 10);
    return b;
}
static void add_rights(u32 rid, const u16* const* rights, u32 count) {
    String s[16];
    for (u32 i = 0; i < count; ++i) s[i] = string(rights[i]);
    check(LsaOfflineAddAccountRights(g_lsa, full_sid(rid), s, count), "LsaOfflineAddAccountRights", s);
}
static HANDLE create_user(String* name, u32* rid) {
    HANDLE h = 0;
    u32* control = 0;
    check(SamOfflineCreateUserInDomain(g_domain, name, &h, rid), "SamOfflineCreateUserInDomain", name);
    check(SamOfflineQueryInformationUser(h, 16, (void**)&control), "SamOfflineQueryInformationUser", name);
    *control = (*control & ~1u) | 0x200;  // enabled, password does not expire
    check(SamOfflineSetInformationUser(h, 16, control), "SamOfflineSetInformationUser", name);
    return h;
}

// Fixed relative ids are what this is for: they are in access lists all over the image.
static void pre_provision(void) {
    String users = string(L"ServiceUserGroup");
    if (lookup(&users, 4)) return;
    u32 rid = 0, app;
    for (u32 n = 1; rid < 0x404; ++n) SamOfflineCloseHandle(create_alias(numbered(L"ReservedGroup", n), &rid));
    SamOfflineCloseHandle(create_alias(users.text, &rid));
    static const u16* const kService[] = {
        L"SeIncreaseBasePriorityPrivilege", L"SeIncreaseWorkingSetPrivilege", L"SeProfileSingleProcessPrivilege",
        L"SeSystemProfilePrivilege", L"SeTimeZonePrivilege", L"SeSystemtimePrivilege", L"SeCreateSymbolicLinkPrivilege",
        L"SeCreatePermanentPrivilege", L"SeCreateGlobalPrivilege"};
    add_rights(rid, kService, 9);
    HANDLE apps = create_alias(L"DefAppsCapabilitiesGroup", &rid);
    static const u16* const kApp[] = {
        L"SeIncreaseBasePriorityPrivilege", L"SeIncreaseWorkingSetPrivilege", L"SeProfileSingleProcessPrivilege",
        L"SeSystemProfilePrivilege", L"SeTimeZonePrivilege", L"SeSystemtimePrivilege", L"SeCreatePermanentPrivilege",
        L"SeCreateGlobalPrivilege"};
    add_rights(rid, kApp, 8);
    for (u32 n = 1; n <= 0x6D6; ++n) SamOfflineCloseHandle(create_alias(numbered(L"CapabilityGroup", n), &rid));
    String name = string(L"DefApps");
    HANDLE user = create_user(&name, &app);
    check(SamOfflineAddMemberToAlias(apps, full_sid(app)), "SamOfflineAddMemberToAlias", &name);
    SamOfflineCloseHandle(user);
    SamOfflineCloseHandle(apps);
}

static void add_user(String* name) {
    if (lookup(name, 1)) return;
    u32 rid;
    HANDLE h = create_user(name, &rid);
    u8 extended[0xA8] = {0};  // USER_EXTENDED_INFORMATION
    *(u32*)extended = 0x4000;
    extended[0x28] = 1;  // not shown where users log on
    check(SamOfflineSetInformationUser(h, 28, extended), "SamOfflineSetInformationUser", name);
    SamOfflineCloseHandle(h);
}

// Splits off what comes before one of the separators.
static u16* part(u16** at, u16 separator) {
    u16* s = *at;
    while (**at && **at != separator) ++*at;
    if (**at) *(*at)++ = 0;
    return s;
}

static void add_group(String* name, u16* rights, u16* members) {
    u32 rid = lookup(name, 4);
    HANDLE h = 0;
    if (rid) check(SamOfflineOpenAlias(g_domain, rid, &h), "SamOfflineOpenAlias", name);
    else check(SamOfflineCreateAliasInDomain(g_domain, name, &h, &rid), "SamOfflineCreateAliasInDomain", name);
    while (*members) {
        String m = string(part(&members, ','));
        u32 user = lookup(&m, 1);
        if (!user) check((i32)0xC0000064, "lookup of a member", &m);
        i32 s = SamOfflineAddMemberToAlias(h, full_sid(user));
        if ((u32)s != 0xC0000153) check(s, "SamOfflineAddMemberToAlias", &m);  // STATUS_MEMBER_IN_ALIAS
    }
    while (*rights) {
        const u16* r = part(&rights, ',');
        add_rights(rid, &r, 1);
    }
    SamOfflineCloseHandle(h);
}

// ---- the result -----------------------------------------------------------------------------------------------

static u8 g_key[4096];

static HANDLE open_key(const String* path) {
    HANDLE h = 0;
    Object o = {sizeof o, 0, path, 0x140, 0, 0};  // OBJ_OPENLINK: a link itself, not its target
    check(NtOpenKey(&h, 0x2000000, &o), "NtOpenKey", path);
    return h;
}

static HANDLE create_key(const String* path) {
    HANDLE h = 0;
    Object o = {sizeof o, 0, path, 0x40, 0, 0};
    check(NtCreateKey(&h, 0x2000000, &o, 0, 0, 0, 0), "NtCreateKey", path);
    return h;
}

static u8* g_value;
enum { kValueSize = 1 << 20 };

// Copies values and keys, but no class names: the boot key of the running system is none of ours.
static void copy(u16* from, u32 a, u16* to, u32 b) {
    String source = {(u16)(2 * a), (u16)(2 * a + 2), from}, target = {(u16)(2 * b), (u16)(2 * b + 2), to};
    HANDLE in = open_key(&source), out = create_key(&target);
    u32 n;
    for (u32 i = 0;; ++i) {
        i32 s = NtEnumerateValueKey(in, i, 1, g_value, kValueSize, &n);  // KeyValueFullInformation
        if ((u32)s == 0x8000001A) break;
        check(s, "NtEnumerateValueKey", &source);
        String name = {*(u16*)(g_value + 16), *(u16*)(g_value + 16), (u16*)(g_value + 20)};
        check(NtSetValueKey(out, &name, 0, *(u32*)(g_value + 4), g_value + *(u32*)(g_value + 8), *(u32*)(g_value + 12)), "NtSetValueKey", &target);
    }
    for (u32 i = 0;; ++i) {
        i32 s = NtEnumerateKey(in, i, 0, g_key, sizeof g_key, &n);  // KeyBasicInformation
        if ((u32)s == 0x8000001A) break;
        check(s, "NtEnumerateKey", &source);
        u32 size = *(u32*)(g_key + 12) / 2;
        from[a] = to[b] = '\\';
        memcpy(from + a + 1, g_key + 16, 2 * size);
        memcpy(to + b + 1, g_key + 16, 2 * size);
        from[a + 1 + size] = to[b + 1 + size] = 0;
        copy(from, a + 1 + size, to, b + 1 + size);
    }
    NtClose(in);
    NtClose(out);
}

// An installation as its packages leave it: SAM and SECURITY without a key, and of SYSTEM what the offline
// functions look at.
static void make_hives(void) {
    static const u16* const kMake[] = {OFFLINE, OFFLINE L"\\SECURITY", OFFLINE L"\\SAM", OFFLINE L"\\SYSTEM", OFFLINE L"\\SYSTEM\\ControlSet001",
                                       OFFLINE L"\\SYSTEM\\ControlSet001\\Control", OFFLINE L"\\SYSTEM\\ControlSet001\\Control\\MUI"};
    static const u16* const kCopy[] = {L"ProductOptions", L"MUI\\UILanguages", L"Lsa"};
    for (u32 i = 0; i < sizeof kMake / 8; ++i) {
        String s = string(kMake[i]);
        NtClose(create_key(&s));
    }
    for (u32 i = 0; i < sizeof kCopy / 8; ++i) {
        static u16 from[1024], to[1024];
        String tail = string(kCopy[i]), a = string(L"\\Registry\\Machine\\SYSTEM\\ControlSet001\\Control\\"),
               b = string(OFFLINE L"\\SYSTEM\\ControlSet001\\Control\\");
        memcpy(from, a.text, a.length);
        memcpy((u8*)from + a.length, tail.text, tail.size);
        memcpy(to, b.text, b.length);
        memcpy((u8*)to + b.length, tail.text, tail.size);
        copy(from, (a.length + tail.length) / 2u, to, (b.length + tail.length) / 2u);
    }
}

// K path class / V name type data, all but paths in hexadecimal, and a key's values before the keys below it.
static void dump(u16* path, u32 length) {
    String name = {(u16)(2 * length), (u16)(2 * length + 2), path};
    HANDLE h = open_key(&name);
    u32 n;
    check(NtQueryKey(h, 1, g_key, sizeof g_key, &n), "NtQueryKey", &name);  // KeyNodeInformation
    ascii("K\t");
    wide(path, length);
    byte('\t');
    u32 at = *(u32*)(g_key + 12), size = *(u32*)(g_key + 16);
    if (size) hex(g_key + at, size);
    byte('\n');
    for (u32 i = 0;; ++i) {
        i32 s = NtEnumerateValueKey(h, i, 1, g_value, kValueSize, &n);  // KeyValueFullInformation
        if ((u32)s == 0x8000001A) break;
        check(s, "NtEnumerateValueKey", &name);
        ascii("V\t");
        hex(g_value + 20, *(u32*)(g_value + 16));
        byte('\t');
        number(*(u32*)(g_value + 4));
        byte('\t');
        hex(g_value + *(u32*)(g_value + 8), *(u32*)(g_value + 12));
        byte('\n');
    }
    for (u32 i = 0;; ++i) {
        i32 s = NtEnumerateKey(h, i, 0, g_key, sizeof g_key, &n);  // KeyBasicInformation
        if ((u32)s == 0x8000001A) break;
        check(s, "NtEnumerateKey", &name);
        u32 size = *(u32*)(g_key + 12) / 2;
        path[length] = '\\';
        memcpy(path + length + 1, g_key + 16, 2 * size);
        path[length + 1 + size] = 0;
        dump(path, length + 1 + size);
    }
    NtClose(h);
}
static void dump_tree(const u16* path) {
    static u16 b[2048];
    String s = string(path);
    memcpy(b, path, s.size);
    dump(b, s.length / 2);
}

void start(void) {
    static u16 args[3][300];
    int count = 0;
    for (const u16* p = GetCommandLineW(); *p && count < 3; ++count) {
        while (*p == ' ') ++p;
        int quoted = *p == '"';
        p += quoted;
        for (int i = 0; *p && *p != (quoted ? '"' : ' ') && i < 299; ++p) args[count][i++] = *p;
        p += quoted && *p;
    }
    g_out = GetStdHandle((u32)-11);
    HANDLE in = CreateFileW(args[1], 0x80000000, 1, 0, 3, 0, 0);
    u8* text = VirtualAlloc(0, 1 << 20, 0x3000, 4);
    u16* list = VirtualAlloc(0, 1 << 21, 0x3000, 4);
    u32 size = 0;
    if (count < 3 || in == (HANDLE)-1 || !ReadFile(in, text, (1 << 20) - 1, &size, 0) || !size) check((i32)0xC0000001, "reading IN", 0);
    for (u32 i = 0; i < size; ++i) list[i] = text[i];
    g_value = VirtualAlloc(0, kValueSize, 0x3000, 4);
    make_hives();

    check(LsaOfflineOpenPolicyExternal(kPaths[kWindows], kPaths[kSecurity], kPaths[kSam], kPaths[kSystem], &g_lsa), "LsaOfflineOpenPolicyExternal", 0);
    DomainInfo* info = 0;
    check(LsaOfflineQueryInformationPolicy(g_lsa, 5, (void**)&info), "LsaOfflineQueryInformationPolicy", 0);
    memcpy(g_sid, info->sid, 8 + 4 * info->sid[1]);
    check(SamOfflineConnectExternal(kPaths[kWindows], kPaths[kSecurity], kPaths[kSam], kPaths[kSystem], &g_sam), "SamOfflineConnectExternal", 0);
    check(SamOfflineOpenDomain(g_sam, g_sid, &g_domain), "SamOfflineOpenDomain", 0);
    pre_provision();
    for (u16* p = list; *p;) {
        u16* line = part(&p, '\n');
        const u16* verb = part(&line, ' ');
        String name = string(part(&line, '\t'));
        if (*verb == 'u') add_user(&name);
        else if (*verb == 'g') {
            u16* rights = part(&line, '\t');
            add_group(&name, rights, line);
        } else check((i32)0xC000000D, "a line of IN", &name);
    }
    check(SamOfflineCloseHandle(g_domain), "SamOfflineCloseHandle", 0);
    check(SamOfflineCloseHandle(g_sam), "SamOfflineCloseHandle", 0);
    check(LsaOfflineClose(g_lsa), "LsaOfflineClose", 0);

    g_out = CreateFileW(args[2], 0x40000000, 0, 0, 2, 0, 0);
    if (g_out == (HANDLE)-1) {
        g_out = GetStdHandle((u32)-11);
        check((i32)0xC0000001, "making OUT", 0);
    }
    dump_tree(kPaths[kSam]);
    dump_tree(kPaths[kSecurity]);
    dump_tree(OFFLINE L"\\SYSTEM\\ControlSet001\\Control\\Lsa");
    ascii("end\n");
    flush();
    CloseHandle(g_out);
    ExitProcess(0);
}
