#ifndef FRONTIER_LANCE_HUD_H
#define FRONTIER_LANCE_HUD_H

#include "guard_stock.h"

void lance_hud_snapshot(const LanceGuardStock *stock, bool visible, unsigned limit,
                        unsigned left, unsigned charge);

void lance_draw(float width, float height);

#endif
