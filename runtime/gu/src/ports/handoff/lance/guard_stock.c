#include "relink.h"
#include "guard_stock.h"

void lance_guard_stock_reset(LanceGuardStock *stock)
{
    *stock = (LanceGuardStock){0};
}

void lance_guard_stock_on_guard(LanceGuardStock *stock, bool enhanced)
{
    if (stock->bars == LANCE_GUARD_MAX_BARS) {
        return;
    }

    const uint8_t threshold = enhanced
        ? LANCE_GUARD_ENHANCED_THRESHOLD
        : LANCE_GUARD_STANDARD_THRESHOLD;
    ++stock->pending_guards;
    if (stock->pending_guards >= threshold) {
        stock->pending_guards -= threshold;
        ++stock->bars;
    }
}

uint8_t lance_guard_stock_bars(const LanceGuardStock *stock)
{
    return stock->bars;
}

LanceGuardRelease lance_guard_stock_release(LanceGuardStock *stock, uint8_t saved_bars)
{
    LanceGuardRelease effects = {0};
    if (saved_bars == 0 || saved_bars > stock->bars) {
        return effects;
    }

    effects.heal_area = true;
    effects.grant_dash_juice = saved_bars >= 2;
    if (saved_bars == LANCE_GUARD_MAX_BARS) {
        effects.attack_bonus = 50;
        effects.attack_duration_seconds = 180;
    }
    lance_guard_stock_reset(stock);
    return effects;
}
