// Three processes with one file object: each writes, and later reads, where the others have left off, and nothing gets
// lost or comes twice. Then the same with a file that each opens for itself, to append.
//   position.exe w|r|a HANDLE LETTER   is one of the three; they begin together, when the event is set
// link: kernelbase.dll ntdll.dll
#include "test.h"

IMPORT i32 CreateProcessW(const u16*, u16*, void*, void*, i32, u32, void*, const u16*, void*, void*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT i32 GetExitCodeProcess(HANDLE, u32*);
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT i32 ReadFile(HANDLE, void*, u32, u32*, void*);
IMPORT u32 SetFilePointer(HANDLE, i32, i32*, u32);
IMPORT const u16* GetCommandLineW(void);
IMPORT HANDLE CreateEventW(void*, i32, i32, const u16*);
IMPORT HANDLE OpenEventW(u32, i32, const u16*);
IMPORT i32 SetEvent(HANDLE);
IMPORT void Sleep(u32);
IMPORT i32 CloseHandle(HANDLE);

enum { KINDS = 3, ROUNDS = 2000, RECORD = 16 };
static const u16 kGo[] = L"position: go";

// Each letter has records of its own length when writing, all have RECORD when reading.
static u32 part(int what, u32 file, int letter) {
    static u8 b[RECORD + KINDS];
    HANDLE f = what == 'a' ? CreateFileW(L"C:\\t\\append.txt", 0x100004, 7, 0, 3, 0, 0) : (HANDLE)(u64)file;
    u32 n = 0, done = 0;
    WaitForSingleObject(OpenEventW(0x100000, 0, kGo), 10000);
    if (what != 'r') {
        const u32 size = RECORD + letter;
        for (u32 i = 0; i < size; ++i) b[i] = (u8)('a' + letter);
        b[size - 1] = '\n';
        while (n < ROUNDS && WriteFile(f, b, size, &done, 0) && done == size) ++n;
    } else {
        while (ReadFile(f, b, RECORD, &done, 0) && done == RECORD) ++n;
    }
    return n;
}

static u32 all(u16 what, HANDLE file) {
    u32 sum = 0;
    HANDLE process[KINDS], go = CreateEventW(0, 1, 0, kGo);
    for (int k = 0; k < KINDS; ++k) {
        u16 line[] = L"C:\\t\\position.exe w 00000000 0";
        line[18] = what;
        for (int i = 0; i < 8; ++i) line[27 - i] = (u16)('a' + ((u64)file >> 4 * i & 15));
        line[29] = (u16)('0' + k);
        u64 startup[13] = {0};
        struct { HANDLE process, thread; u32 pid, tid; } p = {0};
        *(u32*)startup = sizeof startup;
        if (!CreateProcessW(0, line, 0, 0, 1, 0, 0, 0, startup, &p)) say("no process: error %d\n", GetLastError());
        process[k] = p.process;
    }
    Sleep(300);
    SetEvent(go);
    for (int k = 0; k < KINDS; ++k) {
        u32 code = 0;
        WaitForSingleObject(process[k], 20000);
        GetExitCodeProcess(process[k], &code);
        sum += code;
    }
    CloseHandle(go);
    return sum;
}

// How many records there are, and whether each is whole.
static u32 look(HANDLE f, u32 lines) {
    static u8 b[1 << 17];
    const u32 size = SetFilePointer(f, 0, 0, 2);
    u32 got = 0, whole = 0;
    say("%d records written, %d bytes of %d\n", lines, size, ROUNDS * (KINDS * RECORD + KINDS * (KINDS - 1) / 2));
    SetFilePointer(f, 0, 0, 0);
    ReadFile(f, b, sizeof b, &got, 0);
    for (u32 at = 0; at < got; ++whole) {
        const u32 n = RECORD + (b[at] - 'a');
        u32 i = 0;
        while (i < n - 1 && b[at + i] == b[at]) ++i;
        if (i < n - 1 || b[at + i] != '\n') break;
        at += n;
    }
    say("%d of them whole\n", whole);
    SetFilePointer(f, 0, 0, 0);
    return size;
}

void start(void) {
    const u16* line = GetCommandLineW();
    while (*line && *line != ' ') ++line;
    if (*line && line[1]) {
        u32 file = 0;
        for (int i = 3; i < 11; ++i) file = file << 4 | (line[i] - 'a');
        ExitProcess(part(line[1], file, line[12] - '0'));
    }
    struct { u32 size; void* sd; i32 inherit; } share = {sizeof share, 0, 1};
    HANDLE f = CreateFileW(L"C:\\t\\position.txt", 0xC0000000, 7, &share, 2, 0x04000000, 0);
    const u32 size = look(f, all('w', f));
    say("read by all together: %d records of %d\n", all('r', f), size / RECORD);
    HANDLE own = CreateFileW(L"C:\\t\\append.txt", 0xC0000000, 7, 0, 2, 0x04000000, 0);
    say("each with a handle of its own, to append\n");
    look(own, all('a', own));
    ExitProcess(0);
}
