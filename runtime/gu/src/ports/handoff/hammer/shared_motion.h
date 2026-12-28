#ifndef HAMMER_SHARED_MOTION
#define HAMMER_SHARED_MOTION
#include <stdint.h>

/* Recomp 0.22.1 runtime/rt.h PLUGIN_BASE/END and PLUGIN2_BASE/END.
 * Only inspect GU's public Submit entry. Do not read peer memory or
 * require a second hook. runtime.c submits via the same public address. */
static inline unsigned hammer_motion_route(uintptr_t game)
{
    const uint32_t *entry = (const uint32_t *)(game + 0x2a8d10);
    if (entry[2] != 0xe1a04000 || entry[3] != 0xe30f0fff ||
        entry[4] != 0xe5951000 || entry[5] != 0xe1510000)
        return 0;
    if (entry[0] == 0xe92d4830)
        return entry[1] == 0xe1a05001 ? 1 : 0;
    const uint32_t target = entry[1];
    if (entry[0] != 0xe51ff004 || (target & 3u))
        return 0;
    if ((target >= 0x03200000u && target < 0x03e00000u) ||
        (target >= 0xf0100000u && target < 0xf8100000u))
        return 2;
    return 0;
}
#endif
