// Objects whose name is taken: refused, or opened with OBJ_OPENIF. An app container's directories and links are made again
// at every start of its app; were they refused, an app could not come back after its process has ended.
// link: ntdll.dll kernelbase.dll
#include "test.h"

typedef struct { u16 length, max; const u16* text; } Name;
typedef struct { u32 size; HANDLE root; const Name* name; u32 flags; void *security, *quality; } Attributes;
IMPORT i32 NtCreateDirectoryObjectEx(HANDLE*, u32, const Attributes*, HANDLE, u32);
IMPORT i32 NtCreateSymbolicLinkObject(HANDLE*, u32, const Attributes*, const Name*);
IMPORT i32 NtQuerySymbolicLinkObject(HANDLE, Name*, u32*);
IMPORT i32 NtCreateIoCompletion(HANDLE*, u32, const Attributes*, u32);
IMPORT i32 NtCreateEvent(HANDLE*, u32, const Attributes*, u32, u8);
IMPORT i32 NtOpenEvent(HANDLE*, u32, const Attributes*);
IMPORT i32 NtClose(HANDLE);
IMPORT HANDLE CreateEventExW(void*, const u16*, u32, u32);
IMPORT HANDLE CreateMutexW(void*, int, const u16*);
IMPORT HANDLE CreateFileMappingW(HANDLE, void*, u32, u32, u32, const u16*);
IMPORT void SetLastError(u32);
IMPORT u32 WaitForSingleObject(HANDLE, u32);

static Name name(const u16* s) {
    u16 n = 0;
    while (s[n]) ++n;
    return (Name){n * 2, n * 2 + 2, s};
}
static Attributes at(HANDLE root, const Name* n, u32 flags) { return (Attributes){sizeof(Attributes), root, n, flags, 0, 0}; }

void start(void) {
    enum { OPENIF = 0x80, IGNORE_CASE = 0x40 };
    HANDLE dir, again, a = 0, b = 0;
    Name d = name(L"\\BaseNamedObjects\\pnt-names"), local = name(L"Local"), other = name(L"LOCAL"), to = name(L"\\BaseNamedObjects"),
         elsewhere = name(L"\\RPC Control"), sub = name(L"sub");
    Attributes o = at(0, &d, OPENIF);
    say("directory: %x", NtCreateDirectoryObjectEx(&dir, 0xF000F, &o, 0, 0));
    say(", again %x", NtCreateDirectoryObjectEx(&again, 0xF000F, &o, 0, 0));
    o.flags = 0;
    say(", without OPENIF %x\n", NtCreateDirectoryObjectEx(&again, 0xF000F, &o, 0, 0));

    o = at(dir, &local, OPENIF);
    say("link: %x", NtCreateSymbolicLinkObject(&a, 0xF0001, &o, &to));
    o = at(dir, &other, OPENIF | IGNORE_CASE);
    say(", again %x", NtCreateSymbolicLinkObject(&b, 0xF0001, &o, &elsewhere));
    u16 text[64] = {0};
    Name got = {0, sizeof text, text};
    say(", leads as before (%x) to %S", NtQuerySymbolicLinkObject(b, &got, 0), text);
    o.flags = IGNORE_CASE;
    say(", without OPENIF %x\n", NtCreateSymbolicLinkObject(&b, 0xF0001, &o, &to));
    o = at(dir, &sub, OPENIF);
    NtCreateDirectoryObjectEx(&again, 0xF000F, &o, 0, 0);
    say("link where a directory is: %x\n", NtCreateSymbolicLinkObject(&b, 0xF0001, &o, &to));

    Name port = name(L"\\BaseNamedObjects\\pnt-names-port"), event = name(L"\\BaseNamedObjects\\pnt-names-event");
    o = at(0, &port, 0);
    say("completion port: %x", NtCreateIoCompletion(&a, 0x1F0003, &o, 0));
    say(", again %x", NtCreateIoCompletion(&b, 0x1F0003, &o, 0));
    o.flags = OPENIF;
    say(", with OPENIF %x\n", NtCreateIoCompletion(&b, 0x1F0003, &o, 0));
    o = at(0, &event, 0);
    say("event: %x", NtCreateEvent(&a, 0x1F0003, &o, 0, 0));
    say(", again %x", NtCreateEvent(&b, 0x1F0003, &o, 0, 0));
    o.flags = OPENIF;
    say(", with OPENIF %x\n", NtCreateEvent(&b, 0x1F0003, &o, 0, 0));

    // An empty name: Win32 gives the directory of the names with it. What is made has no name then; what is opened is the
    // directory itself. (OnlineId.dll makes its events so, and took the error for the answer to its question.)
    Name none = {0, 2, L""};
    o = at(dir, &none, 0);
    say("empty name: event %x", NtCreateEvent(&a, 0x1F0003, &o, 0, 1));
    say(", another %x", NtCreateEvent(&b, 0x1F0003, &o, 0, 0));
    say(" (%x %x)", WaitForSingleObject(a, 0), WaitForSingleObject(b, 0));
    say(", port %x", NtCreateIoCompletion(&a, 0x1F0003, &o, 0));
    say(", directory %x", NtCreateDirectoryObjectEx(&a, 0xF000F, &o, 0, 0));
    say(", link %x", NtCreateSymbolicLinkObject(&a, 0xF0001, &o, &to));
    say(", opened %x\n", NtOpenEvent(&a, 0x1F0003, &o));
    o.flags = OPENIF;
    say("  with OPENIF %x", NtCreateEvent(&a, 0x1F0003, &o, 0, 0));
    Name slash = name(L"\\");
    o = at(0, &slash, 0);
    say(", a backslash alone %x, opened %x\n", NtCreateEvent(&a, 0x1F0003, &o, 0, 0), NtOpenEvent(&a, 0x1F0003, &o));
    SetLastError(0);
    a = CreateEventExW(0, L"", 1, 0x1F0003);
    say("CreateEventEx %s, error %u", a ? "ok" : "failed", GetLastError());
    a = CreateMutexW(0, 0, L"");
    say(", CreateMutex %s, error %u", a ? "ok" : "failed", GetLastError());
    a = CreateFileMappingW((HANDLE)-1, 0, 4, 0, 4096, L"");
    say(", CreateFileMapping %s, error %u\n", a ? "ok" : "failed", GetLastError());
    ExitProcess(0);
}
