// Asks the running system about its accounts, to compare it with accounts.tsv (check.sh).
//   check.exe names IN OUT   IN: one name per line. OUT: name<tab>RID<tab>SID_NAME_USE, or the error for the RID
//   check.exe grant NAME     lets the account log on as a service, which AccountProvSvc does on a phone
//   check.exe token OUT      who runs this: user and groups as RIDs or SIDs, and the names of the privileges
// link: ntdll.dll kernelbase.dll sechost.dll advapi32legacy.dll
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef void* HANDLE;
typedef struct { u16 length, size; const u16* text; } String;

#define IMPORT __declspec(dllimport)
IMPORT int LookupAccountNameW(const u16* system, const u16* name, void* sid, u32*, u16* domain, u32*, u32* use);
IMPORT u32 LsaOpenPolicy(void*, void* attributes, u32 access, HANDLE*);
IMPORT u32 LsaAddAccountRights(HANDLE, void* sid, String*, u32 count);
IMPORT int OpenProcessToken(HANDLE, u32, HANDLE*);
IMPORT int GetTokenInformation(HANDLE, u32 kind, void*, u32, u32*);
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int ReadFile(HANDLE, void*, u32, u32*, void*);
IMPORT int WriteFile(HANDLE, const void*, u32, u32*, void*);
IMPORT u32 GetLastError(void);
IMPORT const u16* GetCommandLineW(void);
__declspec(noreturn) IMPORT void ExitProcess(u32);

int _fltused;
void* memset(void* d, int c, u64 n) { for (u8* p = d; n--;) *p++ = (u8)c; return d; }

static u8 g_in[1 << 20], g_out[1 << 20];
static u32 g_size;

static void put(char c) { if (g_size < sizeof g_out) g_out[g_size++] = (u8)c; }
static void text(const char* s) { while (*s) put(*s++); }
static void number(u32 n) { if (n > 9) number(n / 10); put((char)('0' + n % 10)); }

static void sid(const u8* s) {
    text("S-1-");
    number(s[7]);
    for (u32 i = 0; i < s[1]; ++i) { put('-'); number(((const u32*)(s + 8))[i]); }
}

// The next argument, which has no quotes or spaces inside.
static const u16* argument(const u16** at) {
    static u16 all[1024];
    static u32 used;
    const u16* p = *at;
    u16* out = all + used;
    while (*p == ' ' || *p == '"') ++p;
    while (*p && *p != ' ' && *p != '"') all[used++] = *p++;
    all[used++] = 0;
    *at = p;
    return out;
}

void start(void) {
    const u16* line = GetCommandLineW();
    argument(&line);
    u16 verb = argument(&line)[0];
    if (verb == 'g') {
        static u8 s[68], attributes[48];
        u16 domain[256];
        u32 sid_size = sizeof s, domain_size = 256, use;
        HANDLE policy;
        String right = {38, 40, L"SeServiceLogonRight"};
        if (!LookupAccountNameW(0, argument(&line), s, &sid_size, domain, &domain_size, &use)) ExitProcess(GetLastError());
        u32 status = LsaOpenPolicy(0, attributes, 0x810, &policy);  // POLICY_CREATE_ACCOUNT | POLICY_LOOKUP_NAMES
        ExitProcess(status ? status : LsaAddAccountRights(policy, s, &right, 1));
    }
    int token = verb == 't';
    if (!token) {
        u32 size = 0, at = 0;
        HANDLE in = CreateFileW(argument(&line), 0x80000000, 7, 0, 3, 0, 0);
        if (!ReadFile(in, g_in, sizeof g_in, &size, 0)) ExitProcess(GetLastError());
        while (at < size) {
            u16 name[256], domain[256];
            u8 s[68];
            u32 n = 0, sid_size = sizeof s, domain_size = 256, use = 0;
            for (; at < size && g_in[at] != '\n'; ++at) if (g_in[at] != '\r' && n < 255) { name[n++] = g_in[at]; put((char)g_in[at]); }
            ++at;
            name[n] = 0;
            put('\t');
            if (LookupAccountNameW(0, name, s, &sid_size, domain, &domain_size, &use)) number(((u32*)(s + 8))[s[1] - 1]);
            else { text("error "); number(GetLastError()); }
            put('\t');
            number(use);
            put('\n');
        }
    } else {
        static u64 buffer[4096];
        HANDLE h;
        u32 n;
        if (!OpenProcessToken((HANDLE)-1, 8, &h)) ExitProcess(GetLastError());
        GetTokenInformation(h, 1, buffer, sizeof buffer, &n);  // TokenUser
        text("user ");
        sid((u8*)buffer[0]);
        GetTokenInformation(h, 2, buffer, sizeof buffer, &n);  // TokenGroups
        for (u32 i = 0; i < *(u32*)buffer; ++i) { text("\ngroup "); sid((u8*)buffer[1 + 2 * i]); }
        GetTokenInformation(h, 3, buffer, sizeof buffer, &n);  // TokenPrivileges
        text("\nprivileges");
        for (u32 i = 0; i < *(u32*)buffer; ++i) { put(' '); number(((u32*)buffer)[1 + 3 * i]); }
        put('\n');
    }
    HANDLE out = CreateFileW(argument(&line), 0x40000000, 1, 0, 2, 0, 0);
    if (!WriteFile(out, g_out, g_size, &g_size, 0)) ExitProcess(GetLastError());
    ExitProcess(0);
}
