#ifndef FRONTIER_LANCE_STOCK_VISUAL_H
#define FRONTIER_LANCE_STOCK_VISUAL_H

#include <stdint.h>

/* LANCE-PS5-31, GU Recomp FB08F1D20FD1204FE7070672777F869B.
 * Call once on the receipt from lance_stock_commit, never on animation start.
 * GU +2FAFC4, items 9/15/17 (Potion, Dash Juice, Demondrug) call hunter
 * vtable+5C0 with 11/15/12. +2AECC4 maps these to 29/30/25 and forwards
 * (hunter, 0, 2, effect, hunter+2550, 0) through vtable+3A4 to +282684.
 * +44CF50 selects an effect slot, +44CD30/+44CC38 create the attached VFX.
 * Do not dispatch item use, broadcast its status, or apply its rewards.
 * Return the native effect id if a handle was returned, otherwise zero.
 * This receipt alone cannot establish that a frame was actually drawn. */
static inline int lance_stock_visual(uintptr_t base, void *owner, unsigned applied)
{
    if (applied < 1 || applied > 3 || !owner)
        return 0;

    const uint8_t *p = (const uint8_t *)owner;
    const uintptr_t vt = *(const uintptr_t *)p;
    if (!vt || *(const uint16_t *)(p + 0x2506) == 0x100 ||
        *(const uintptr_t *)(vt + 0x5c0) != base + 0x2aecc4 ||
        *(const uintptr_t *)(vt + 0x3a4) != base + 0x282684 ||
        *(const uint32_t *)(base + 0x2aecc4) != 0xe3022506u ||
        *(const uint32_t *)(base + 0x2aee7c) != 0xe591c3a4u ||
        *(const uint32_t *)(base + 0x282684) != 0xe302c630u)
        return 0;

    const uintptr_t fx = *(const uintptr_t *)(p + 0x2630);
    if (!fx || !*(const uintptr_t *)(fx + 0x15a8) ||
        !*(const uintptr_t *)(fx + 0x15ac))
        return 0;

    typedef uintptr_t (*DrugVisual)(void *, int);
    const int cue = applied == 1 ? 11 : applied == 2 ? 15 : 12;
    const int id = applied == 1 ? 29 : applied == 2 ? 30 : 25;
    return ((DrugVisual)(base + 0x2aecc4))(owner, cue) ? id : 0;
}
#endif
