// Who may open what (src/nt/security.cpp): events with descriptors of their own and without, handles that want to become
// more than they were, programs of a low integrity level and in an app container, other processes and their tokens,
// directories with what is made in them, ports, and whom one may name as the owner.
// link: ntdll.dll kernelbase.dll sechost.dll
#include "conprog.h"

IMPORT i32 ConvertStringSecurityDescriptorToSecurityDescriptorW(const u16*, u32, void**, u32*);
IMPORT i32 GetKernelObjectSecurity(HANDLE, u32, void*, u32, u32*);
IMPORT i32 SetKernelObjectSecurity(HANDLE, u32, void*);
IMPORT HANDLE CreateEventExW(void*, const u16*, u32, u32);
IMPORT HANDLE OpenEventW(u32, i32, const u16*);
IMPORT HANDLE CreateFileMappingW(HANDLE, void*, u32, u32, u32, const u16*);
IMPORT i32 DuplicateHandle(HANDLE, HANDLE, HANDLE, HANDLE*, u32, i32, u32);
IMPORT i32 CloseHandle(HANDLE);
IMPORT i32 OpenProcessToken(HANDLE, u32, HANDLE*);
IMPORT i32 DuplicateTokenEx(HANDLE, u32, void*, u32, u32, HANDLE*);
IMPORT i32 SetTokenInformation(HANDLE, u32, void*, u32);
IMPORT i32 SetThreadToken(HANDLE*, HANDLE);
IMPORT HANDLE OpenProcess(u32, i32, u32);
IMPORT HANDLE OpenThread(u32, i32, u32);
IMPORT i32 TerminateProcess(HANDLE, u32);
IMPORT u32 NtCreateLowBoxToken(HANDLE*, HANDLE, u32, void*, void*, u32, void*, u32, HANDLE*);
IMPORT u32 NtQueryObject(HANDLE, u32, void*, u32, u32*);
typedef struct { u16 length, size; const u16* text; } String;
typedef struct { u32 length; HANDLE root; String* name; u32 attributes; void *sd, *qos; } ObjectAttributes;
IMPORT u32 NtCreateDirectoryObject(HANDLE*, u32, ObjectAttributes*);
IMPORT u32 NtOpenDirectoryObject(HANDLE*, u32, ObjectAttributes*);
IMPORT u32 NtCreateEvent(HANDLE*, u32, ObjectAttributes*, u32, u8);
IMPORT u32 NtOpenEvent(HANDLE*, u32, ObjectAttributes*);
IMPORT u32 NtAlpcCreatePort(HANDLE*, ObjectAttributes*, void*);
IMPORT u32 NtAlpcConnectPort(HANDLE*, String*, ObjectAttributes*, void*, u32, void*, void*, u64*, void*, void*, i64*);
IMPORT u32 RtlAdjustPrivilege(u32, u8, u8, u8*);
IMPORT i32 RegCreateKeyExW(HANDLE, const u16*, u32, u16*, u32, u32, void*, HANDLE*, u32*);
IMPORT i32 RegCloseKey(HANDLE);

enum { MODIFY = 2, SYNCHRONIZE = 0x100000, READ_CONTROL = 0x20000, WRITE_DAC = 0x40000, MAXIMUM = 0x2000000, ALL = 0x1F0003 };
typedef struct { u32 size; void* sd; i32 inherit; } Attributes;

static Attributes* with(const u16* text) {
    static Attributes a;
    a.size = sizeof a, a.sd = 0;
    if (text && !ConvertStringSecurityDescriptorToSecurityDescriptorW(text, 1, &a.sd, 0)) say("no descriptor: error %d\n", GetLastError());
    return &a;
}
static HANDLE event(const u16* name, const u16* text) {
    HANDLE h = CreateEventExW(with(text), name, 1, ALL);
    if (!h) say("no event %S: error %d\n", name, GetLastError());
    return h;
}
static u32 rights(HANDLE h) {
    u32 b[14] = {0};
    NtQueryObject(h, 0, b, sizeof b, 0);
    return b[1];
}
static void opened(const char* who, HANDLE h) {
    if (h) say("  %s: %x\n", who, rights(h)), CloseHandle(h);
    else say("  %s: error %d\n", who, GetLastError());
}
static void tries(const u16* name) {
    opened("to wait", OpenEventW(SYNCHRONIZE, 0, name));
    opened("to set it", OpenEventW(MODIFY, 0, name));
    opened("as much as possible", OpenEventW(MAXIMUM, 0, name));
}
static void list_of(const char* what, HANDLE h) {
    static u8 b[512];
    u32 n = 0;
    if (!GetKernelObjectSecurity(h, 4, b, sizeof b, &n)) { say("  %s: error %d\n", what, GetLastError()); return; }
    const u32 list = *(u32*)(b + 16);
    say("  %s: ", what);
    if (!(b[2] & 4) || !list) { say("no list\n"); return; }
    say("%d entries, the first for %x\n", *(u16*)(b + list + 4), *(u32*)(b + list + 12));
}
static HANDLE more(HANDLE h, u32 access) {
    HANDLE to = 0;
    DuplicateHandle((HANDLE)-1, h, (HANDLE)-1, &to, access, 0, 0);
    return to;
}

static void events(void) {
    say("an event that everyone may wait for\n");
    HANDLE a = event(L"security-a", L"D:(A;;0x100000;;;WD)");
    tries(L"security-a");
    list_of("its list", a);
    HANDLE w = OpenEventW(SYNCHRONIZE, 0, L"security-a");
    opened("a handle to wait becomes one to set", more(w, MODIFY));
    say("  a list set with it: %s\n", SetKernelObjectSecurity(w, 4, with(L"D:(A;;GA;;;WD)")->sd) ? "done" : "refused");
    HANDLE d = OpenEventW(WRITE_DAC, 0, L"security-a");
    say("  set by its owner: %s\n", SetKernelObjectSecurity(d, 4, with(L"D:(A;;GA;;;WD)")->sd) ? "done" : "refused");
    list_of("its list now", a);
    tries(L"security-a");
    opened("the handle to wait becomes one to set", more(w, MODIFY));
    CloseHandle(d), CloseHandle(w), CloseHandle(a);

    say("one with an empty list\n");
    a = event(L"security-b", L"D:");
    tries(L"security-b");
    CloseHandle(a);
    say("one that is given none\n");
    a = event(L"security-c", 0);
    list_of("its list", a);
    tries(L"security-c");
    CloseHandle(a);
    say("one with neither a name nor a descriptor\n");
    a = CreateEventExW(0, 0, 1, SYNCHRONIZE | READ_CONTROL);
    list_of("its list", a);
    opened("a handle to wait becomes one to set", more(a, MODIFY));
    CloseHandle(a);
}

static void as(const char* who, HANDLE token) {
    HANDLE acting = 0;
    if (!DuplicateTokenEx(token, MAXIMUM, 0, 2, 2, &acting) || !SetThreadToken(0, acting)) say("no token: error %d\n", GetLastError());
    say("%s, an event of the user's\n", who);
    tries(L"security-d");
    say("%s, one for app containers\n", who);
    tries(L"security-e");
    say("%s, one that says it is low\n", who);
    tries(L"security-f");
    say("%s, its own\n", who);
    HANDLE a = event(L"security-g", 0);
    tries(L"security-g");
    SetThreadToken(0, 0);
    CloseHandle(a), CloseHandle(acting);
}

static void others(void) {
    static u8 package[] = {1, 8, 0, 0, 0, 0, 0, 15, 2, 0, 0, 0, 1, 0, 0, 1, 2, 0, 0, 2, 3, 0, 0, 3, 4, 0, 0, 4, 5, 0, 0, 5, 6, 0, 0, 6, 7, 0, 0, 7};
    static u8 low[] = {1, 1, 0, 0, 0, 0, 0, 16, 0, 0x10, 0, 0};
    HANDLE d = event(L"security-d", 0), e = event(L"security-e", L"D:(A;;GA;;;WD)(A;;GA;;;AC)"), f = event(L"security-f", L"D:(A;;GA;;;WD)S:(ML;;NW;;;LW)");
    HANDLE own = 0, token = 0;
    OpenProcessToken((HANDLE)-1, MAXIMUM, &own);
    DuplicateTokenEx(own, MAXIMUM, 0, 2, 1, &token);
    struct { void* sid; u64 attributes; } level = {low, 0x20};
    if (!SetTokenInformation(token, 25, &level, sizeof level + sizeof low)) say("no low level: error %d\n", GetLastError());
    as("a low program", token);
    CloseHandle(token), token = 0;
    say("a token for an app container: %x\n", NtCreateLowBoxToken(&token, own, MAXIMUM, 0, package, 0, 0, 0, 0));
    as("an app", token);
    CloseHandle(token), CloseHandle(own), CloseHandle(d), CloseHandle(e), CloseHandle(f);
}

static void processes(void) {
    static u16 line[] = L"C:\\t\\conprog.exe c";
    u64 startup[13] = {0};
    struct { HANDLE process, thread; u32 pid, tid; } p = {0};
    *(u32*)startup = sizeof startup;
    say("a process that everyone may ask about\n");
    if (!CreateProcessW(0, line, with(L"D:(A;;0x1000;;;WD)"), 0, 0, 4 | DETACHED, 0, 0, startup, &p)) { say("  error %d\n", GetLastError()); return; }
    say("  its maker's handle: %x\n", rights(p.process));
    opened("to ask", OpenProcess(0x1000, 0, p.pid));
    opened("to end it", OpenProcess(1, 0, p.pid));
    opened("as much as possible", OpenProcess(MAXIMUM, 0, p.pid));
    opened("its thread, to stop it", OpenThread(2, 0, p.tid));
    u8 was;
    HANDLE own, asks = OpenProcess(0x1000, 0, p.pid), token = 0;
    say("  a token's list, set by its maker: %s\n", OpenProcessToken(p.process, WRITE_DAC, &own) && SetKernelObjectSecurity(own, 4, with(L"D:(A;;0x8;;;WD)")->sd) ? "done" : "refused");
    opened("its token, to ask", OpenProcessToken(asks, 8, &token) ? token : 0), token = 0;
    opened("to act as it", OpenProcessToken(asks, 4, &token) ? token : 0);
    CloseHandle(own), CloseHandle(asks);
    say("  the right to debug: %x\n", RtlAdjustPrivilege(20, 1, 0, &was));
    opened("to end it, with that", OpenProcess(1, 0, p.pid));
    RtlAdjustPrivilege(20, 0, 0, &was);
    TerminateProcess(p.process, 0);
    CloseHandle(p.thread), CloseHandle(p.process);
}

static ObjectAttributes* named(const u16* name, HANDLE in, const u16* text) {
    static ObjectAttributes o;
    static String s;
    s.text = name, s.length = 0;
    while (name[s.length / 2]) s.length += 2;
    s.size = s.length + 2;
    o.length = sizeof o, o.root = in, o.name = &s, o.attributes = 0x40, o.qos = 0;
    o.sd = text ? with(text)->sd : 0;
    return &o;
}
static void answered(const char* who, u32 status, const HANDLE* h) {
    if (status) say("  %s: %x\n", who, status);
    else say("  %s: %x\n", who, h ? rights(*h) : 0), CloseHandle(h ? *h : 0);
}

static void directories(void) {
    HANDLE d = 0, h = 0, keep = 0;
    say("a directory that everyone may look into\n");
    answered("made", NtCreateDirectoryObject(&d, 3, named(L"\\BaseNamedObjects\\security-h", 0, L"D:(A;;3;;;WD)")), 0);
    list_of("its list", d);
    answered("to look into it", NtOpenDirectoryObject(&h, 3, named(L"\\BaseNamedObjects\\security-h", 0, 0)), &h);
    answered("to make something in it", NtOpenDirectoryObject(&h, 4, named(L"\\BaseNamedObjects\\security-h", 0, 0)), &h);
    answered("as much as possible", NtOpenDirectoryObject(&h, MAXIMUM, named(L"\\BaseNamedObjects\\security-h", 0, 0)), &h);
    answered("a new event in it", NtCreateEvent(&h, ALL, named(L"one", d, 0), 1, 0), &h);
    answered("a new directory in it", NtCreateDirectoryObject(&h, 3, named(L"more", d, 0)), &h);
    CloseHandle(d);
    say("one that passes its list on\n");
    answered("made", NtCreateDirectoryObject(&d, 0xF, named(L"\\BaseNamedObjects\\security-i", 0, L"D:(A;;0xf;;;WD)(A;OICIIO;GRGX;;;WD)")), 0);
    NtCreateEvent(&keep, ALL, named(L"one", d, 0), 1, 0);
    list_of("the list of a new event in it", keep);
    answered("to wait for it", NtOpenEvent(&h, SYNCHRONIZE, named(L"one", d, 0)), &h);
    answered("to set it", NtOpenEvent(&h, MODIFY, named(L"one", d, 0)), &h);
    CloseHandle(keep), CloseHandle(d);
}

static void ports(void) {
    static u16 closed[] = L"\\RPC Control\\security-j", open[] = L"\\RPC Control\\security-k";
    HANDLE a = 0, b = 0, h = 0;
    say("a port that everyone may ask about, and one to connect to\n");
    say("  made: %x\n", NtAlpcCreatePort(&a, named(closed, 0, L"D:(A;;0x20000;;;WD)"), 0));
    say("  made: %x\n", NtAlpcCreatePort(&b, named(open, 0, L"D:(A;;1;;;WD)"), 0));
    list_of("its list", b);
    String* to = named(closed, 0, 0)->name;
    say("  connected: %x\n", NtAlpcConnectPort(&h, to, 0, 0, 0, 0, 0, 0, 0, 0, 0));
    to = named(open, 0, 0)->name;
    say("  connected: %x\n", NtAlpcConnectPort(&h, to, 0, 0, 0, 0, 0, 0, 0, 0, 0));
    CloseHandle(h), CloseHandle(a), CloseHandle(b);
}

static void owned(const char* who, const u16* text) {
    HANDLE h = CreateEventExW(with(text), L"security-l", 1, ALL);
    say("  an event of %s: ", who);
    if (h) say("yes\n"), CloseHandle(h);
    else say("error %d\n", GetLastError());
}
static void a_key(const char* who, const u16* text) {
    HANDLE k = 0;
    const i32 error = RegCreateKeyExW((HANDLE)(i64)(i32)0x80000001, L"security-m", 0, 0, 1 /*volatile*/, 0x2001F, with(text), &k, 0);
    say("  a key of %s: error %d\n", who, error);
    if (!error) RegCloseKey(k);
}
static void owners(void) {
    say("whose a new thing is\n");
    owned("SYSTEM's", L"O:SYD:(A;;GA;;;WD)"), owned("the administrators'", L"O:BAD:(A;;GA;;;WD)"), owned("Everyone's", L"O:WDD:(A;;GA;;;WD)");
    a_key("SYSTEM's", L"O:SYD:(A;;GA;;;WD)");
    HANDLE a = event(L"security-n", 0), b = CreateFileMappingW((HANDLE)-1, 0, 4, 0, 4096, L"security-o"), h;
    // The descriptor does not count for what is there already.
    h = CreateEventExW(with(L"O:SY"), L"security-n", 1, ALL);
    say("  an event that is there: error %d\n", GetLastError()), CloseHandle(h);
    h = CreateFileMappingW((HANDLE)-1, with(L"O:SY"), 4, 0, 4096, L"security-o");
    say("  a section that is there: error %d\n", GetLastError()), CloseHandle(h);
    h = CreateFileMappingW((HANDLE)-1, with(L"O:SY"), 4, 0, 4096, L"security-p");
    say("  a new one: error %d\n", GetLastError()), CloseHandle(h), CloseHandle(b);
    say("  given to SYSTEM: %s\n", SetKernelObjectSecurity(a, 1, with(L"O:SY")->sd) ? "done" : "refused");
    say("  given to the administrators: %s\n", SetKernelObjectSecurity(a, 1, with(L"O:BA")->sd) ? "done" : "refused");
    u8 was;
    say("  the right to restore: %x\n", RtlAdjustPrivilege(18, 1, 0, &was));
    owned("SYSTEM's, with that", L"O:SYD:(A;;GA;;;WD)"), a_key("SYSTEM's, with that", L"O:SYD:(A;;GA;;;WD)");
    say("  given to SYSTEM: %s\n", SetKernelObjectSecurity(a, 1, with(L"O:SY")->sd) ? "done" : "refused");
    RtlAdjustPrivilege(18, 0, 0, &was);
    opened("with the list for auditing", OpenEventW(0x1000000, 0, L"security-n"));
    CloseHandle(a);
}

void start(void) {
    events();
    others();
    processes();
    directories();
    ports();
    owners();
    ExitProcess(0);
}
