#ifndef FRONTIER_LANCE_GUARD_STOCK_H
#define FRONTIER_LANCE_GUARD_STOCK_H

#include <stdbool.h>
#include <stdint.h>

enum {
    LANCE_GUARD_STANDARD_THRESHOLD = 3,
    LANCE_GUARD_ENHANCED_THRESHOLD = 2,
    LANCE_GUARD_MAX_BARS = 3,
};

typedef struct {
    uint8_t bars;
    uint8_t pending_guards;
} LanceGuardStock;

typedef struct {
    bool heal_area;
    bool grant_dash_juice;
    uint8_t attack_bonus;
    uint16_t attack_duration_seconds;
} LanceGuardRelease;

void lance_guard_stock_reset(LanceGuardStock *stock);
void lance_guard_stock_on_guard(LanceGuardStock *stock, bool enhanced);
uint8_t lance_guard_stock_bars(const LanceGuardStock *stock);
/* Read bars at action entry. Commit the saved value only at the release event. */
LanceGuardRelease lance_guard_stock_release(LanceGuardStock *stock, uint8_t saved_bars);

#endif
