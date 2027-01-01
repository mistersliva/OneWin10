// link: kernelbase.dll ntdll.dll
// Protected processes: who may become one, what others may do with it, which DLLs it takes (src/nt/protection.cpp).
// svchost.exe may run as a light one of the signer Windows (level 51), as ClipSVC's does; this program may not.
#include "test.h"

typedef struct { u16 len, max; const u16* s; } USTR;
typedef struct { u32 size; HANDLE root; const USTR* name; u32 attributes; void *sd, *qos; } OA;
typedef struct { u64 pid, tid; } CID;
typedef struct { u64 attribute, size, value, back; } ATTR;

IMPORT u32 NtCreateUserProcess(HANDLE*, HANDLE*, u32, u32, const OA*, const OA*, u32, u32, void*, void*, void*);
IMPORT u32 RtlCreateProcessParametersEx(void**, const USTR*, const USTR*, const USTR*, const USTR*, void*, const USTR*, const USTR*, const USTR*, const USTR*, u32);
IMPORT u32 NtQueryInformationProcess(HANDLE, u32, void*, u32, u32*);
IMPORT u32 NtSetInformationProcess(HANDLE, u32, void*, u32);
IMPORT u32 NtOpenProcess(HANDLE*, u32, const OA*, const CID*);
IMPORT u32 NtOpenThread(HANDLE*, u32, const OA*, const CID*);
IMPORT u32 NtDuplicateObject(HANDLE, HANDLE, HANDLE, HANDLE*, u32, u32, u32);
IMPORT u32 NtQueryObject(HANDLE, u32, void*, u32, u32*);
IMPORT u32 NtReadVirtualMemory(HANDLE, void*, void*, u64, u64*);
IMPORT u32 NtWriteVirtualMemory(HANDLE, void*, const void*, u64, u64*);
IMPORT u32 NtAllocateVirtualMemory(HANDLE, void**, u64, u64*, u32, u32);
IMPORT u32 NtCreateThreadEx(HANDLE*, u32, void*, HANDLE, void*, void*, u32, u64, u64, u64, void*);
IMPORT u32 NtGetContextThread(HANDLE, void*);
IMPORT u32 NtTerminateProcess(HANDLE, u32);
IMPORT u32 NtResumeThread(HANDLE, u32*);
IMPORT u32 NtWaitForSingleObject(HANDLE, int, const i64*);
IMPORT u32 NtClose(HANDLE);
IMPORT int CopyFileW(const u16*, const u16*, int);
IMPORT int CreateDirectoryW(const u16*, void*);
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT u32 SetFilePointer(HANDLE, i32, i32*, u32);
IMPORT int CloseHandle(HANDLE);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, void*, void*);
IMPORT int InitializeProcThreadAttributeList(void*, u32, u32, u64*);
IMPORT int UpdateProcThreadAttribute(void*, u32, u64, void*, u64, void*, u64*);

#define SELF ((HANDLE)(i64)-1)
#define NT L"\\??\\"
#define SVCHOST L"C:\\Windows\\System32\\svchost.exe"

static USTR str(const u16* s) { u32 n = 0; while (s[n]) ++n; return (USTR){(u16)(2 * n), (u16)(2 * n + 2), s}; }

typedef struct { u32 status, flags; HANDLE process, thread; CID id; } MADE;

// asked < 0: without the attribute. rights: to the process and to the thread. It does not run yet.
static MADE make(const u16* image, i32 asked, u32 flags, u32 rights) {
    MADE m = {0};
    void* params = 0;
    USTR nt = str(image), dos = str(image + 4);
    m.status = RtlCreateProcessParametersEx(&params, &dos, 0, 0, &dos, 0, 0, 0, 0, 0, 1);
    if (m.status) return m;
    struct { u64 total; ATTR a[3]; } list = {sizeof(u64) + 2 * sizeof(ATTR), {{0x20005, nt.len, (u64)nt.s, 0}, {0x10003, sizeof(CID), (u64)&m.id, 0}}};
    if (asked >= 0) list.a[2] = (ATTR){0x60011, 1, (u64)asked, 0}, list.total += sizeof(ATTR);
    u64 info[11] = {sizeof info};
    m.status = NtCreateUserProcess(&m.process, &m.thread, rights, rights, 0, 0, flags, 1, params, info, &list);
    if (!m.status) m.flags = (u32)info[2];
    return m;
}
static u32 level(HANDLE p) {
    u8 v = 0;
    u32 s = NtQueryInformationProcess(p, 0x3D, &v, 1, 0);
    return s ? s : v;
}
static u32 granted(HANDLE h) {
    u32 basic[14] = {0};
    u32 s = NtQueryObject(h, 0, basic, sizeof basic, 0);
    return s ? s : basic[1];
}
static void end(MADE* m) {
    if (m->status) return;
    HANDLE h = 0;
    if (!NtOpenProcess(&h, 0x100001, &(OA){sizeof(OA)}, &(CID){m->id.pid, 0})) {
        i64 wait = -50000000;
        NtTerminateProcess(h, 0);
        if (NtWaitForSingleObject(h, 0, &wait)) say("a process does not end\n");
        NtClose(h);
    }
    NtClose(m->process), NtClose(m->thread);
}
static void attempt(const char* what, const u16* image, i32 asked, u32 flags) {
    MADE m = make(image, asked, flags, 0x2000000);
    if (m.status) say("%s: %x\n", what, m.status);
    else say("%s: level %x\n", what, level(m.process));
    end(&m);
}
static void opens(const char* what, u64 pid, const u32* rights, u32 n) {
    say("%s:", what);
    for (u32 i = 0; i < n; ++i) {
        HANDLE h = 0;
        u32 s = NtOpenProcess(&h, rights[i], &(OA){sizeof(OA)}, &(CID){pid, 0});
        if (s) say(" %x %x", rights[i], s);
        else say(" %x gets %x", rights[i], granted(h)), NtClose(h);
    }
    say("\n");
}

static const char* refused(u32 s) { return s == 0xC0000022 ? "c0000022" : "not refused"; }

// What can be done with a new process by who made it.
static void use(const char* what, MADE* m) {
    u8 pbi[0x40] = {0x40};
    u32 s = NtQueryInformationProcess(m->process, 0, pbi, sizeof pbi, 0);
    void* peb = *(void**)(pbi + 0x10);
    say("%s: level %x, said at creation %x, long basic information %x flags %x\n", what, level(m->process), m->flags, s, *(u32*)(pbi + 0x38));
    say("  handles: process %x, thread %x\n", granted(m->process), granted(m->thread));
    u64 word = 0, size = 0x1000;
    void* at = 0;
    HANDLE t = 0;
    static __declspec(align(16)) u8 context[0x390];
    *(u32*)context = 0x400003;
    say("  read %x", NtReadVirtualMemory(m->process, peb, &word, 8, 0));
    say(", write %x", NtWriteVirtualMemory(m->process, (u8*)peb + 0x28, &word, 0, 0));
    say(", allocate %x", NtAllocateVirtualMemory(m->process, &at, 0, &size, 0x1000, 4));
    u32 mode = 1;
    say(", set %x", NtSetInformationProcess(m->process, 0xC, &mode, 4));
    // Our kernel can do neither with another process, but has to refuse these for the right reason.
    say(", thread %s", refused(NtCreateThreadEx(&t, 0x1FFFFF, 0, m->process, (void*)0x10000, 0, 1, 0, 0, 0, 0)));
    say(", context %s\n", refused(NtGetContextThread(m->thread, context)));
    HANDLE copy = 0;
    s = NtDuplicateObject(SELF, m->process, SELF, &copy, 0x1FFFFF, 0, 0);
    say("  duplicate with all rights %x", s);
    if (!s) NtClose(copy);
    s = NtDuplicateObject(SELF, m->process, SELF, &copy, 0x1000, 0, 0);
    say(", with one %x", s);
    if (!s) NtClose(copy);
    s = NtDuplicateObject(SELF, SELF, m->process, &copy, 0, 0, 2);
    say(", into it %x", s);
    s = NtDuplicateObject(m->process, (HANDLE)4, SELF, &copy, 0, 0, 2);
    say(", out of it %s\n", refused(s));
}

static void copy(const u16* from, const u16* to) { if (!CopyFileW(from, to, 0)) say("cannot copy %S: %d\n", from, GetLastError()); }
static u32 run(const u16* image, i32 asked, u32 flags) {
    MADE m = make(image, asked, flags, 0x2000000);
    if (m.status) return m.status;
    NtResumeThread(m.thread, 0);
    i64 wait = -100000000;
    u32 pbi[12] = {0};
    if (NtWaitForSingleObject(m.process, 0, &wait)) return end(&m), 0x102;
    NtQueryInformationProcess(m.process, 0, pbi, sizeof pbi, 0);
    return pbi[0];
}

void start(void) {
    MADE m = make(NT SVCHOST, 0x51, 0x40, 0x2000000);
    if (!m.status && !level(m.process)) {
        end(&m);
        say("skipped: no signed.tsv next to drive C:\n");
        ExitProcess(0);
    }
    use("svchost at 51", &m);
    static const u32 rights[] = {0x1000, 0x800, 0x2000, 0x100000, 1, 2, 8, 0x10, 0x20, 0x40, 0x200, 0x400, 0x1FFFFF, 0x2000000, 0x80000000};
    opens("  opened by who made it", m.id.pid, rights, 15);
    say("  its thread:");
    static const u32 its[] = {2, 0x800, 0x1000, 1, 8, 0x10, 0x20, 0x40, 0x200, 0x1FFFFF};
    for (u32 i = 0; i < 10; ++i) {
        HANDLE h = 0;
        u32 s = NtOpenThread(&h, its[i], &(OA){sizeof(OA)}, &m.id);
        if (s) say(" %x %x", its[i], s);
        else say(" %x gets %x", its[i], granted(h)), NtClose(h);
    }
    say("\n");
    end(&m);
    opens("System", 4, rights, 8);

    m = make(NT SVCHOST, -1, 0, 0x2000000);
    use("svchost as usual", &m);
    end(&m);

    m = make(NT SVCHOST, 0x51, 0x40, 0x1FFFFF);
    say("made with all rights: %x\n", m.status);
    end(&m);
    attempt("the attribute without the flag", NT SVCHOST, 0x51, 0);
    attempt("the flag with level 0", NT SVCHOST, 0, 0x40);
    attempt("the flag alone", NT SVCHOST, -1, 0x40);
    attempt("svchost at 61", NT SVCHOST, 0x61, 0x40);
    attempt("svchost at 52", NT SVCHOST, 0x52, 0x40);
    attempt("svchost at 31", NT SVCHOST, 0x31, 0x40);
    attempt("services at 61", NT L"C:\\Windows\\System32\\services.exe", 0x61, 0x40);
    attempt("cmd at 51", NT L"C:\\Windows\\System32\\cmd.exe", 0x51, 0x40);
    attempt("this program at 51", NT L"C:\\t\\protect.exe", 0x51, 0x40);

    // It is the content that counts.
    CreateDirectoryW(L"C:\\t\\p", 0);
    copy(SVCHOST, L"C:\\t\\p\\copy.exe");
    attempt("a copy of svchost at 51", NT L"C:\\t\\p\\copy.exe", 0x51, 0x40);
    HANDLE f = CreateFileW(L"C:\\t\\p\\copy.exe", 0xC0000000, 0, 0, 3, 0, 0);
    if (f == SELF) say("cannot open the copy: %d\n", GetLastError());
    u32 done = 0;
    SetFilePointer(f, 0x50, 0, 0);  // in the DOS program, which nobody runs
    if (!WriteFile(f, "x", 1, &done, 0) || done != 1) say("cannot change the copy: %d\n", GetLastError());
    CloseHandle(f);
    attempt("with one byte changed", NT L"C:\\t\\p\\copy.exe", 0x51, 0x40);

    // DLLs: ClipUp.exe gets this program for its CRYPTXML.dll. Without protection it is loaded, and lacks what ClipUp
    // wants from it. ClipUp's own code does not run.
    copy(L"C:\\Windows\\System32\\ClipUp.exe", L"C:\\t\\p\\ClipUp.exe");
    copy(L"C:\\t\\protect.exe", L"C:\\t\\p\\CRYPTXML.dll");
    say("a program with a strange DLL ends with %x", run(NT L"C:\\t\\p\\ClipUp.exe", -1, 0));
    say(", at 51 with %x\n", run(NT L"C:\\t\\p\\ClipUp.exe", 0x51, 0x40));

    // As services.exe does it: PROC_THREAD_ATTRIBUTE_PROTECTION_LEVEL with PROTECTION_LEVEL_WINDOWS_LIGHT.
    static u64 list[32];
    u64 size = sizeof list;
    u32 light = 2;
    struct { u32 cb; u8 rest[100]; void* list; } si = {sizeof si};
    struct { HANDLE process, thread; u32 pid, tid; } pi = {0};
    InitializeProcThreadAttributeList(list, 1, 0, &size);
    if (!UpdateProcThreadAttribute(list, 0, 0x2000B, &light, 4, 0, 0)) say("the attribute: error %d\n", GetLastError());
    si.list = list;
    if (!CreateProcessW(SVCHOST, 0, 0, 0, 0, 0x40000 | 0x80000 | 4, 0, 0, &si, &pi)) say("CreateProcess: error %d\n", GetLastError());
    else say("CreateProcess: level %x\n", level(pi.process));
    m = (MADE){0, 0, pi.process, pi.thread, {pi.pid, pi.tid}};
    if (pi.process) end(&m);
    ExitProcess(0);
}
