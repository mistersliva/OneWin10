// Who may do what with files: what the directory passes on, what the list says, what the directory allows for a file in it, app
// containers, and that a file takes its rights along when it is renamed.
// link: ntdll.dll kernelbase.dll
#include "test.h"

typedef struct { u8 revision, pad; u16 control; const void *owner, *group; void *sacl, *dacl; } Descriptor;
typedef struct { u32 size; void* descriptor; i32 inherit; } Attributes;
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT i32 CreateDirectoryW(const u16*, void*);
IMPORT i32 DeleteFileW(const u16*);
IMPORT i32 RemoveDirectoryW(const u16*);
IMPORT i32 MoveFileExW(const u16*, const u16*, u32);
IMPORT u32 GetFileAttributesW(const u16*);
IMPORT i32 CloseHandle(HANDLE);
IMPORT i32 DeviceIoControl(HANDLE, u32, void*, u32, void*, u32, u32*, void*);
IMPORT const u16* GetCommandLineW(void);
IMPORT i32 NtQuerySecurityObject(HANDLE, u32, void*, u32, u32*);
IMPORT i32 NtSetSecurityObject(HANDLE, u32, void*);
IMPORT i32 OpenProcessToken(HANDLE, u32, HANDLE*);
IMPORT i32 DuplicateTokenEx(HANDLE, u32, void*, u32, u32, HANDLE*);
IMPORT i32 SetThreadToken(HANDLE*, HANDLE);
IMPORT i32 NtCreateLowBoxToken(HANDLE*, HANDLE, u32, void*, const void*, u32, void*, u32, void*);

enum { READ = 0x80000000, WRITE = 0x40000000, DELETE = 0x10000, READ_CONTROL = 0x20000, WRITE_DAC = 0x40000, MAXIMUM = 0x2000000, BACKUP = 0x2000000 };
static u16 g_dir[] = L"C:\\t\\rights", g_file[] = L"C:\\t\\rights\\one.txt", g_other[] = L"C:\\t\\rights\\two.txt", g_below[] = L"C:\\t\\rights\\below";
static const u8 of_system[] = {1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0};
static const u8 everyone[] = {1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0}, creator[] = {1, 1, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0}, packages[] = {1, 2, 0, 0, 0, 0, 0, 15, 2, 0, 0, 0, 1, 0, 0, 0};
static const u8 package[] = {1, 8, 0, 0, 0, 0, 0, 15, 2, 0, 0, 0, 1, 0, 0, 1, 2, 0, 0, 2, 3, 0, 0, 3, 4, 0, 0, 4, 5, 0, 0, 5, 6, 0, 0, 6, 7, 0, 0, 7};

// ---- lists ----
static u8 g_list[4000];
static void begin(void) { memset(g_list, 0, sizeof g_list), g_list[0] = 2, *(u16*)(g_list + 2) = 8; }
static void add(u8 type, u8 flags, u32 mask, const u8* sid) {
    u16 at = *(u16*)(g_list + 2), n = 8 + 8 + 4 * sid[1];
    g_list[at] = type, g_list[at + 1] = flags, *(u16*)(g_list + at + 2) = n, *(u32*)(g_list + at + 4) = mask;
    memcpy(g_list + at + 8, sid, n - 8);
    *(u16*)(g_list + 2) = at + n, ++*(u16*)(g_list + 4);
}
// Allowed on the condition (!(name)).
static void add_unless(u32 mask, const u8* sid, const u16* name) {
    u16 at = *(u16*)(g_list + 2), bytes = 0;
    while (name[bytes / 2]) bytes += 2;
    add(9, 0, mask, sid);
    u8* c = g_list + *(u16*)(g_list + 2);
    memcpy(c, "artx\xF8", 5), memcpy(c + 5, &bytes, 2), memcpy(c + 9, name, bytes), c[9 + bytes] = 0xA2;
    u16 n = (10 + bytes + 3) & ~3;
    *(u16*)(g_list + at + 2) += n, *(u16*)(g_list + 2) += n;
}
static Descriptor g_sd;
static Attributes* with_list(void) {
    static Attributes a;
    g_sd = (Descriptor){1, 0, 4, 0, 0, 0, g_list}, a = (Attributes){sizeof a, &g_sd, 0};
    return &a;
}
static void list_of(const char* what, const u16* path) {
    static u8 b[2000];
    u32 n = 0;
    HANDLE h = CreateFileW(path, READ_CONTROL, 7, 0, 3, BACKUP, 0);
    i32 s = NtQuerySecurityObject(h, 7, b, sizeof b, &n);
    if (s) { say("  %s: %x\n", what, s); return; }
    u8* acl = b + *(u32*)(b + 16);
    say("  %s, control %x:", what, *(u16*)(b + 2));
    u8* ace = acl + 8;
    for (u32 i = *(u16*)(acl + 4); i--; ace += *(u16*)(ace + 2)) say(" (%d %x %x of %d parts, last %x)", ace[0], ace[1], *(u32*)(ace + 4), ace[9], *(u32*)(ace + 12 + 4 * ace[9]));
    say("\n");
    CloseHandle(h);
}

// ---- tries ----
static void result(const char* what, i32 ok) {
    if (ok) say("  %s: yes\n", what);
    else say("  %s: error %d\n", what, GetLastError());
}
static i32 opens(const u16* path, u32 access) {
    HANDLE h = CreateFileW(path, access, 7, 0, 3, BACKUP, 0);
    if (h == (HANDLE)-1) return 0;
    CloseHandle(h);
    return 1;
}
// By our own device, for Android's programs (nt/android.hpp).
static i32 to_android(const u16* path) {
    static u16 text[300] = L"share\t";
    static HANDLE h;
    u32 n = 6, done;
    if (!h) h = CreateFileW(L"\\\\.\\PntAndroid", READ | WRITE, 3, 0, 3, 0, 0);
    while (*path) text[n++] = *path++;
    return DeviceIoControl(h, 0x222000, text, 2 * n, 0, 0, &done, 0);
}
static void tries(const u16* path) {
    result("read", opens(path, READ)), result("write", opens(path, WRITE)), result("delete", opens(path, DELETE)), result("change rights", opens(path, WRITE_DAC));
    result("attributes", GetFileAttributesW(path) != ~0u), result("to Android", to_android(path));
}
static i32 make(const u16* path, void* attributes, u32 how) {
    HANDLE h = CreateFileW(path, READ | WRITE, 7, attributes, how, 0, 0);
    if (h == (HANDLE)-1) return 0;
    CloseHandle(h);
    return 1;
}
static void set_by(HANDLE h) {
    with_list();
    i32 s = NtSetSecurityObject(h, 4, &g_sd);
    if (s) say("  the list is not set: %x\n", s);
}
static void set(const u16* path) {
    HANDLE h = CreateFileW(path, WRITE_DAC, 7, 0, 3, BACKUP, 0);
    set_by(h), CloseHandle(h);
}

// As SYSTEM: a directory of the image with files that have rights of their own there gets another name and its old one again.
static void moved(void) {
    static const u16 dir[] = L"C:\\ProgramData\\Microsoft\\Diagnosis\\DownloadedSettings", other[] = L"C:\\ProgramData\\Microsoft\\Diagnosis\\Moved";
    list_of("a file of the image", L"C:\\ProgramData\\Microsoft\\Diagnosis\\DownloadedSettings\\utc.app.json");
    result("its directory gets another name", MoveFileExW(dir, other, 0));
    list_of("the file", L"C:\\ProgramData\\Microsoft\\Diagnosis\\Moved\\utc.app.json");
    result("and its old one", MoveFileExW(other, dir, 0));
    list_of("the file", L"C:\\ProgramData\\Microsoft\\Diagnosis\\DownloadedSettings\\utc.app.json");
    ExitProcess(0);
}
void start(void) {
    const u16* line = GetCommandLineW();
    while (line[1]) ++line;
    if (*line == 'm') moved();
    HANDLE mine, box, acting = 0;
    say("what Windows' files have\n");
    list_of("System32", L"C:\\Windows\\System32"), list_of("a DLL with an entry", L"C:\\Windows\\System32\\ntdll.dll");
    list_of("a DLL without one", L"C:\\Windows\\System32\\AppModelCore.dll"), list_of("the root of C:", L"C:\\");
    // Everyone reads what is made in it, and whoever makes something may do anything with that.
    begin(), add(0, 0, 0x1F01FF, everyone), add(0, 0xB, READ, everyone), add(0, 0xB, 0x10000000, creator);
    result("a directory with a list", CreateDirectoryW(g_dir, with_list()));
    result("a file in it", make(g_file, 0, 1)), list_of("its list", g_file), tries(g_file);
    with_list(), g_sd.owner = of_system;
    result("one of SYSTEM's in it", make(g_other, &(Attributes){sizeof(Attributes), &g_sd, 0}, 1)), result("is there", opens(g_other, READ));
    result("with the list for auditing", opens(g_file, 0x1000000));
    result("a directory in it", CreateDirectoryW(g_below, 0)), list_of("its list", g_below);
    add(0, 0xB, 0x40000000, everyone), set(g_dir), list_of("the file's list after another one for the directory", g_file);
    result("a directory to Android", to_android(g_dir)), result("what is not there", to_android(L"C:\\t\\rights\\nothing"));
    result("a file on no drive", to_android(L"Z:\\proc\\self\\maps")), result("a device", to_android(L"NUL"));
    say("only to be read, in a directory that lets everyone delete\n");
    begin(), add(0, 0, 0x120089, everyone), add(1, 0, WRITE_DAC, everyone), set(g_file), tries(g_file);
    result("overwrite", make(g_file, 0, 2));
    say("nobody may do anything\n");
    HANDLE keep = CreateFileW(g_file, READ_CONTROL | WRITE_DAC | DELETE, 7, 0, 3, 0, 0);
    begin(), set_by(keep), tries(g_file);
    HANDLE reader = CreateFileW(g_dir, READ_CONTROL, 7, 0, 3, BACKUP, 0);
    say("  set by a handle that is only good for reading them: %x\n", (with_list(), NtSetSecurityObject(reader, 4, &g_sd))), CloseHandle(reader);
    begin(), add_unless(READ, everyone, L"WIN://ISMULTISESSIONSKU"), set_by(keep), result("read, unless Windows is for many sessions", opens(g_file, READ));
    begin(), add_unless(READ, everyone, L"WIN://ISMULTISESSIONSKX"), set_by(keep), result("read, on a condition that nobody knows", opens(g_file, READ));
    begin(), add(0, 0, 0x130089, everyone), set_by(keep);
    say("renamed\n");
    result("renamed", MoveFileExW(g_file, g_other, 0)), list_of("its list", g_other);
    CloseHandle(keep);
    say("a list that the host has no room for: an error, and nothing half done (Windows takes it)\n");
    begin();
    for (int i = 0; i < 160; ++i) add(0, 0, READ, everyone);
    result("a new file with it", make(g_file, with_list(), 1)), result("the file", opens(g_file, READ));
    keep = CreateFileW(g_other, WRITE_DAC, 7, 0, 3, 0, 0);
    say("  set: %x\n", (with_list(), NtSetSecurityObject(keep, 4, &g_sd))), CloseHandle(keep), list_of("still its list", g_other);
    say("an app container\n");
    if (!OpenProcessToken((HANDLE)-1, MAXIMUM, &mine) || NtCreateLowBoxToken(&box, mine, MAXIMUM, 0, package, 0, 0, 0, 0) || !DuplicateTokenEx(box, MAXIMUM, 0, 2, 2, &acting))
        say("no app container: error %d\n", GetLastError());
    DeleteFileW(g_other), begin(), add(0, 0, 0x1F01FF, everyone), result("a file for everyone", make(g_file, with_list(), 1));
    SetThreadToken(0, acting), tries(g_file), result("a new file beside it", make(g_other, 0, 1)), SetThreadToken(0, 0);
    add(0, 0, 0x120089, packages), set(g_file), say("the same, which app containers may read\n");
    SetThreadToken(0, acting), tries(g_file), result("a DLL of Windows", opens(L"C:\\Windows\\System32\\ntdll.dll", READ)),
        result("the registry's files", opens(L"C:\\Windows\\System32\\config\\SOFTWARE", READ)),
        result("to Android", to_android(L"C:\\Windows\\System32\\config\\SOFTWARE")), SetThreadToken(0, 0);
    result("deleted", DeleteFileW(g_file)), DeleteFileW(g_other), RemoveDirectoryW(g_below), result("the directory, too", RemoveDirectoryW(g_dir));
    ExitProcess(0);
}
