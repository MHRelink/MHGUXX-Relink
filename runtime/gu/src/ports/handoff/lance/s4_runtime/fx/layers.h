#ifndef FL_S4_LAYERS_H
#define FL_S4_LAYERS_H
#include "guard_dispatch.h"
#include "source4001.h"
/* Per-hunter particle timing. One source tick per two motion units.
 * These are live CPU records, not engine handles. No draw is implied. */
typedef struct {
    const S4GuardLayer *row;
    const uint8_t *source, *emitter;
    float age;
    unsigned char instance, texture;
    bool started;
    uint8_t sent;
    unsigned seed;
} S4Instance;
typedef struct {
    S4Instance slots[96];
    unsigned queued,started,expired,dropped;
} S4Pool;
static inline unsigned s4_texture(unsigned mesh) {
    switch(mesh) {
    case 77:return 5;
    case 88: case 156: case 173: case 175: case 178:return 3;
    case 143: case 177: case 336: case 337: case 347: case 348: case 350: case 351:return 4;
    case 179:return 6;
    case 282:return 11;
    default:return 0;
    }
}
static inline void s4_add(S4Pool *p,const S4GuardLayer *row,float late) {
    const uint8_t *raw=s4_src4001_row(s4_src4001_blob,row->row);
    const uint8_t *emitter=s4_src4001_template(s4_src4001_blob,row->bank,row->slot);
    if (!raw || !emitter || s4_src4001_le16(raw+76)!=s4_src4001_le16(emitter+4) ||
        s4_src4001_le16(raw+80)!=row->event || s4_src4001_le16(emitter+8)!=row->mesh ||
        s4_src4001_le16(emitter+12)!=row->life || s4_src4001_le16(raw+88)!=row->repeat) {
        ++p->dropped;
        return;
    }
    const unsigned tex=s4_texture(s4_src4001_le16(emitter+8));
    for (unsigned j=0;j<s4_src4001_le16(raw+88);++j) {
        unsigned n=0;
        while (n<96 && p->slots[n].row) ++n;
        if (n==96 || !tex || !row->life) {++p->dropped;continue;}
        S4Instance *a=&p->slots[n];
        *a=(S4Instance){.row=row,.source=raw,.emitter=emitter,
                        .age=late-2.0f*s4_src4001_le16(raw+78),.texture=tex,.instance=j};
        ++p->queued;
        if (a->age>=0) {a->started=true;++p->started;}
    }
}
static inline bool s4_expire(S4Pool *p,float delta) {
    if (!p->queued || !(delta>0 && delta<=8)) return false;
    for (unsigned n=0;n<96;++n) {
        S4Instance *a=&p->slots[n];
        if (!a->row) continue;
        a->age+=delta;
        if (!a->started && a->age>=0) {a->started=true;++p->started;}
        if (a->age>=2.0f*s4_src4001_le16(a->emitter+12)) {
            a->row=0;
            ++p->expired;
        }
    }
    return p->queued==p->expired;
}
#endif
