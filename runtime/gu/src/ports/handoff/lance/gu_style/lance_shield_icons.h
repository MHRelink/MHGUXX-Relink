#ifndef FRONTIER_LANCE_SHIELD_ICONS_H
#define FRONTIER_LANCE_SHIELD_ICONS_H

/* Included after Panel and rect. All positions are in logical 720p units.
 * Split only the strokes touched by the moving edge, including the letters. */
static inline void shield_band(Panel p, float edge, float x, float y, float w, float h,
                               uint32_t red, uint32_t blue)
{
    if (edge <= x) {
        rect(p, x, y, w, h, red);
    } else if (edge >= x + w) {
        rect(p, x, y, w, h, blue);
    } else {
        rect(p, x, y, edge - x, h, blue);
        rect(p, edge, y, x + w - edge, h, red);
    }
}

static void shield_charging(Panel p, unsigned units)
{
    /* Hand-lettered CHARGING and three dots, x/y/width/height per stroke. */
    static const unsigned char strokes[][4] = {
        {12,4,6,2}, {11,5,2,7}, {12,11,6,2},                            /* C */
        {19,4,2,9}, {24,4,2,9}, {21,8,3,2},                             /* H */
        {28,4,5,2}, {27,5,2,8}, {32,5,2,8}, {29,8,3,2},                 /* A */
        {35,4,2,9}, {37,4,4,2}, {40,5,2,4}, {37,8,4,2},
        {38,10,3,1}, {39,11,3,2},                                       /* R */
        {44,4,6,2}, {43,5,2,7}, {44,11,6,2}, {46,8,4,2}, {48,10,2,1},   /* G */
        {51,4,4,2}, {52,6,2,5}, {51,11,4,2},                            /* I */
        {56,4,2,9}, {61,4,2,9}, {58,5,1,3}, {59,7,1,3}, {60,9,1,3},     /* N */
        {65,4,6,2}, {64,5,2,7}, {65,11,6,2}, {67,8,4,2}, {69,10,2,1},   /* G */
        {72,8,2,2}, {75,8,2,2}, {78,8,2,2}
    };
    const float edge = (float)units * (90.0f / 100000.0f);
    const uint32_t ink = 0xff18100e, rim_red = 0xff3434c1, rim_blue = 0xffc1a427;
    rect(p, 7, 0, 76, 17, ink);
    rect(p, 5, 2, 80, 13, ink);
    rect(p, 3, 4, 84, 9, ink);
    rect(p, 1, 6, 88, 5, ink);
    rect(p, 0, 7, 90, 3, ink);
    shield_band(p, edge, 2, 7, 86, 3, rim_red, rim_blue);
    shield_band(p, edge, 4, 5, 82, 7, rim_red, rim_blue);
    shield_band(p, edge, 6, 3, 78, 11, rim_red, rim_blue);
    shield_band(p, edge, 8, 1, 74, 15, rim_red, rim_blue);
    shield_band(p, edge, 9, 1, 72, 1, 0xff6262f6, 0xfff6ec65);
    shield_band(p, edge, 9, 15, 72, 1, 0xff201883, 0xff756011);
    rect(p, 8, 3, 1, 11, ink);
    rect(p, 81, 3, 1, 11, ink);
    rect(p, 5, 7, 1, 3, ink);
    rect(p, 84, 7, 1, 3, ink);
    shield_band(p, edge, 9, 3, 72, 11, 0xff100b50, 0xff453006);
    for (unsigned i = 0; i < sizeof(strokes) / sizeof(strokes[0]); ++i) {
        const unsigned char *s = strokes[i];
        shield_band(p, edge, s[0], s[1], s[2], s[3], 0xff827bff, 0xfffef883);
    }
}

static void shield_row(Panel p, unsigned limit, unsigned left, unsigned units)
{
    if (units < 100000u) {
        shield_charging(p, units);
        return;
    }
    for (unsigned i = 0; i < limit; ++i) {
        const uint32_t ink = 0xff19130f;
        const uint32_t rim = i < left ? 0xffd6cab5 : 0xff65594d;
        const uint32_t face = i < left ? 0xfffff6e7 : 0xff3e3329;
        const uint32_t ridge = i < left ? 0xffffffff : 0xff776955;
        const uint32_t stud = i < left ? 0xff75604e : ink;
        /* Pointed crest, dark rim, split steel faces and crosspiece. */
        rect(p, 0, 3, 10, 11, ink);
        rect(p, 1, 2, 8, 13, ink);
        rect(p, 2, 1, 6, 15, ink);
        rect(p, 4, 0, 2, 17, ink);
        rect(p, 1, 4, 8, 9, rim);
        rect(p, 2, 3, 6, 11, rim);
        rect(p, 3, 2, 4, 13, rim);
        rect(p, 4, 1, 2, 15, rim);
        rect(p, 2, 4, 3, 9, face);
        rect(p, 3, 3, 2, 11, face);
        rect(p, 4, 2, 1, 13, ridge);
        rect(p, 2, 6, 6, 1, stud);
        rect(p, 4, 5, 2, 3, stud);
        rect(p, 4, 6, 2, 1, ridge);
        p.x += 12 * p.scale;
    }
}

#endif
