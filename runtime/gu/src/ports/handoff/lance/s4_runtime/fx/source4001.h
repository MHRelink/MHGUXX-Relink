#ifndef FL_S4_SOURCE4001_H
#define FL_S4_SOURCE4001_H
#include <stdint.h>
enum {
    S4_SRC4001_LEN=15752,
    S4_SRC4001_VEC=28+95*112,
    S4_SRC4001_RGBA=S4_SRC4001_VEC+54*24,
    S4_SRC4001_SIMPLE=S4_SRC4001_RGBA+74*16,
    S4_SRC4001_COMPLEX=S4_SRC4001_SIMPLE+29*56
};
_Static_assert(S4_SRC4001_COMPLEX+7*140==S4_SRC4001_LEN,"4001 layout");
static const uint8_t s4_src4001_blob[]={
#include "group4001.inc"
};
_Static_assert(sizeof(s4_src4001_blob)==S4_SRC4001_LEN,"4001 payload");
static inline unsigned s4_src4001_le16(const uint8_t *p) {
    return (unsigned)p[0]|((unsigned)p[1]<<8);
}
static inline float s4_src4001_float(const uint8_t *p) {
    float v;
    __builtin_memcpy(&v,p,4);
    return v;
}
/* Indices match S4GuardLayer.row, .bank, .slot. Multiple templates may share one row. */
static inline const uint8_t *s4_src4001_row(const uint8_t *g,unsigned row) {
    return g && row<95 ? g+28+row*112 : 0;
}
static inline const uint8_t *s4_src4001_template(const uint8_t *g,unsigned bank,unsigned slot) {
    if (g && bank==4 && slot<29) return g+S4_SRC4001_SIMPLE+slot*56;
    if (g && bank==5 && slot<7) return g+S4_SRC4001_COMPLEX+slot*140;
    return 0;
}
static inline int s4_src4001_transform(const uint8_t *g,unsigned row,float out[19]) {
    const uint8_t *p=s4_src4001_row(g,row);
    if (!p || !out) return 0;
    for (unsigned i=0;i<19;++i) out[i]=s4_src4001_float(p+4*i);
    return 1;
}
/* Return the k-th raw vector or RGBA key of the given group, null on exhaustion.
 * Vector +0/+4/+8 floats and +12 uint32 time. RGBA +0 uint32 time, +8 four bytes. */
static inline const uint8_t *s4_src4001_vector(const uint8_t *g,unsigned key,unsigned k) {
    if (!g || !key) return 0;
    for (unsigned i=0;i<54;++i) {
        const uint8_t *p=g+S4_SRC4001_VEC+24*i;
        if (s4_src4001_le16(p+18)==key && k--==0) return p;
    }
    return 0;
}
static inline const uint8_t *s4_src4001_color(const uint8_t *g,unsigned key,unsigned k) {
    if (!g || !key) return 0;
    for (unsigned i=0;i<74;++i) {
        const uint8_t *p=g+S4_SRC4001_RGBA+16*i;
        if (s4_src4001_le16(p+6)==key && k--==0) return p;
    }
    return 0;
}
#endif
