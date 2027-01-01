// What the phone tells programs about fingers and pens. NInput builds its gestures from it: without them a resting finger is
// no gesture for any app.
// link: kernelbase.dll win32u.dll
#include "test.h"

IMPORT int NtUserSystemParametersInfo(u32 action, u32 size, void* value, u32 flags);

void start(void) {
    static const struct { u32 action, count; } asked[] = {{0x92, 14}, {0x94, 8}, {0x96, 7}, {0x98, 32}, {0x9C, 4}, {0x201A, 1}};
    for (int i = 0; i < 6; ++i) {
        u32 value[33];
        for (int k = 0; k < 33; ++k) value[k] = 0xAAAAAAAA;
        say("%x: %d,", asked[i].action, NtUserSystemParametersInfo(asked[i].action, asked[i].count * 4, value, 0));
        for (u32 k = 0; k < asked[i].count; ++k) say(asked[i].action == 0x98 ? " %x" : " %d", value[k]);
        say(value[asked[i].count] == 0xAAAAAAAA ? "\n" : " and more\n");
    }
    ExitProcess(0);
}
