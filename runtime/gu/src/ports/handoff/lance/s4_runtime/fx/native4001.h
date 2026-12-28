/* Recomp FB08F1D2. No retained guest pointers, no shared resource writes.
 * The native proof manager takes its own reference on a successful spawn. */
#ifndef FL_S4_NATIVE4001_H
#define FL_S4_NATIVE4001_H
#include "curve_times.inc"
static unsigned s4_proof_id(const S4GuardLayer *r) {
    const bool extra=(r->row==14 && r->slot==6) || (r->row==29 && r->slot==14) ||
                     (r->row==45 && r->slot==24);
    return 2000u+r->row+(extra ? 100u : 0u);
}
static int s4_proof_list(void) {
    const void *base=(const void *)game;
    if (read_word(base,0x40980)!=0xe1a05000 || read_word(base,0x40988)!=0xe1a07003 ||
        read_word(base,0x40b18)!=0xe59f002c || read_word(base,0x40b58)!=0xe59f0018) return -1;
    const void *mgr=(void *)read_word(base,0x188a0d4);
    if (!mgr) return -1;
    const unsigned count=read_word(mgr,92);
    const void *table=(void *)read_word(mgr,96);
    if (!table || count>1024) return -1;
    static const char target[]="effect\\pel\\pl\\w03_000";
    for (unsigned i=0;i<count;++i) {
        const char *obj=(const char *)read_word(table,i*4);
        if (!obj || read_word(obj,92)!=0x5a525c16 || read_word(obj,124)!=S4_PEL_COUNT) continue;
        unsigned k=0;
        while (k<sizeof(target) && obj[8+k]==target[k]) ++k;
        if (k==sizeof(target) && read_word(obj,136)) return (int)i;
    }
    return -1;
}
static float s4_spread(unsigned *random) {
    *random=*random*1664525u+1013904223u;
    return ((float)(*random>>8))*(1.0f/8388608.0f)-1.0f;
}
typedef union { uint32_t u[64]; float f[64]; } S4ProofParams;
static bool s4_native_spawn(void *player,unsigned index,const S4Instance *a,unsigned stage) {
    if (read_word((const void *)game,0x1850a50)>=136) return false;
    typedef void (*Init)(S4ProofParams *);
    typedef void *(*Emit)(const unsigned *,unsigned,unsigned,S4ProofParams *,unsigned);
    const unsigned list[2]={0,index};
    S4ProofParams args __attribute__((aligned(16)))={0};
    ((Init)(game+0x40b10))(&args);
    args.u[2]=3;
    ((uint8_t *)&args)[12]=((const uint8_t *)player)[0x1054];
    args.u[5]|=0x40000002u; /* Euler angles in degrees, relative scale */
    /* The release PEL already carries the hand pose. Random Z in the
     * hunter's basis would swing the axial streaks out of the lance. */
    const bool release=a->row->event==1 || a->row->event==5;
    if (release) args.u[5]&=~2u;
    args.u[7]|=3u; /* world position and engine-tracked actor reference */
    const void *vt=(void *)read_word(player,0);
    if (!vt || read_word(vt,304)!=game+0x6be88) {
        ((Init)(game+0x40b50))(&args);
        return false;
    }
    args.u[52]=((uintptr_t (*)(void *))(game+0x6be88))(player);
    unsigned random=a->seed;
    const unsigned spin=a->row->bank==4 ? s4_src4001_le16(a->emitter+38) : 0;
    const uint8_t *ends=s4_ends[s4_proof_id(a->row)-2000u];
    const float t=((stage ? ends[stage-1] : 0)+ends[stage])*.5f;
    for (unsigned i=0;i<3;++i) {
        float angle=0,last=0;
        for (unsigned j=0;spin && j<54;++j) {
            const uint8_t *v=s4_src4001_blob+S4_SRC4001_VEC+24*j;
            if (s4_src4001_le16(v+18)!=spin) continue;
            const float at=(float)s4_src4001_le16(v+12);
            const float end=s4_src4001_float(v+4*i);
            if (at>=t && at>last) {angle+=(end-angle)*(t-last)/(at-last);break;}
            angle=end;last=at;
        }
        args.f[12+i]=release ? 0.f : angle+57.2957795f*(s4_src4001_float(a->source+24+4*i)+
                           s4_src4001_float(a->source+36+4*i)*s4_spread(&random));
        const float scale=s4_src4001_float(a->source+48+4*i);
        const float jitter=s4_src4001_float(a->source+60+4*i);
        args.f[16+i]=scale!=0 ? 1.0f+s4_spread(&random)*jitter/scale : 1.0f;
        args.f[48+i]=s4_src4001_float((const uint8_t *)player+0xe0+4*i);
    }
    void *result=((Emit)(game+0x40978))(list,1,s4_proof_id(a->row)+stage*256u,&args,0);
    ((Init)(game+0x40b50))(&args);
    return result!=0;
}
static void s4_render_pool(void *player) {
    if (!player || player!=stock_owner || !local_pool.queued) return;
    static unsigned sequence;
    int list=-2;
    unsigned accepted=0,failed=0,mask=0;
    for (unsigned j=0;j<96;++j) {
        S4Instance *a=&local_pool.slots[j];
        if (!a->row || !a->started || a->age>=2*a->row->life) continue;
        if (a->sent==255) continue;
        const unsigned key=s4_proof_id(a->row)-2000u;
        if (key>=146) continue;
        const uint8_t *ends=s4_ends[key];
        unsigned stage=a->sent;
        if (stage && a->age<2.0f*ends[stage-1]) continue;
        while (ends[stage] && a->age>=2.0f*ends[stage]) ++stage;
        if (!ends[stage]) {a->sent=255;continue;}
        if (!a->sent) a->seed=(++sequence*2654435761u)^(a->row->row*65537u)^a->instance;
        if (list==-2) list=s4_proof_list();
        a->sent=stage+1;
        mask|=1u<<a->row->event;
        if (list>=0 && s4_native_spawn(player,(unsigned)list,a,stage)) ++accepted;
        else ++failed;
    }
    if (mask) STYLE_TRACE("[S4Proof] list=%d mask=%u emitted=%u failed=%u",list,mask,accepted,failed);
}
#endif
