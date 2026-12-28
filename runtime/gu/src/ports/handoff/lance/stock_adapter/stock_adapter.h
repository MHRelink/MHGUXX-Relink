#ifndef FRONTIER_LANCE_STOCK_ADAPTER_H
#define FRONTIER_LANCE_STOCK_ADAPTER_H

#include "../guard_stock.h"

/* Preflight the ABI, then activate after registration. Poll on the game thread.
 * These functions do not register the style or decide which guard qualifies.
 */
void lance_stock_activate(void);
bool lance_stock_bind(uintptr_t game);
void lance_stock_poll(void);
void lance_stock_reset(void);
float lance_stock_attack_ticks(void);

/* Call once at release event 16 (motion cursor 68) for a locally owned
 * Frontier Lance. Returns consumed bars, or 0 without consuming on failure.
 */
unsigned lance_stock_commit(void *owner, LanceGuardStock *stock, uint8_t saved_bars);

/* Receiver only. A remote release must already have been authenticated and
 * attributed to a roster hunter playing this style. Serial is monotonically
 * increasing per remote player per hunt. Never grants dash or raw remotely.
 */
bool lance_stock_receive(void *sender, uint32_t serial);

#endif
