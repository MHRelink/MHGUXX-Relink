#ifndef FRONTIER_LANCE_ATTACK_EVENT_H
#define FRONTIER_LANCE_ATTACK_EVENT_H

#include <stdint.h>

/* Events 13/14/15 carry a zero-based combo index, unlike event 12's
 * explicit attack ID. Other events never create attacks through this API. */
static inline uint16_t lance_attack_event_id(uint8_t kind, uint16_t value)
{
    if (kind == 12)
        return value;
    if (value > 3)
        return 0;
    switch (kind) {
    case 13: return value == 3 ? 36 : 16;
    case 14: return value == 3 ? 35 : 28;
    case 15: return value == 3 ? 122 : 103;
    default: return 0;
    }
}

#endif
