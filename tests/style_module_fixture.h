#include <stdint.h>
// A mod not known to the client. Frame and draw store their first argument in BSS.
static uint32_t style_code[] = {
    0x31534d52, 40, 84, 144, 0xe3a00001, 0xe12fff1e,
    0xe58f0064, 0xe12fff1e, 0xe58f0060, 0xe12fff1e,
    59271, 7, 0, 16, 16, 20, 16, 24, 32, 0, 0,
    52, 23, 56, 23, 60, 23, 64, 23, 68, 23, 72, 23,
};
static const char style_json[] = "{\"id\":59271,\"weapon\":7,\"name\":\"Guest\",\"details\":\"\",\"art_slots\":1}";
