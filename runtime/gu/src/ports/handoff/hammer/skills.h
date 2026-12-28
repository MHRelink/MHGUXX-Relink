#ifndef HAMMER_SKILLS
#define HAMMER_SKILLS
#include "logic.h"
/* Compile-time, isolated comparison preset only. Do not infer Frontier
 * equipment or overwrite GU save bits from unrelated skill IDs. */
#ifndef HAMMER_LAB
#define HAMMER_LAB 0
#endif
typedef struct {unsigned secret,charge_power;bool ko,seal,featured;} Modifiers;
static inline unsigned charge_mv(Hit h,unsigned power){
    if(power==2&&h.plus2)return h.plus2;
    if(power==1&&h.plus1)return h.plus1;
    return h.mv;
}
static inline unsigned quick_raw(unsigned attack,bool eligible,unsigned secret){
    return secret==4&&eligible ? attack*130/100 : attack;
}
/* Integer rounding between community multipliers remains a hypothesis. */
static inline unsigned predicted_stun(unsigned ko,Modifiers mod){
    unsigned num=ko*1000;
    if(mod.ko)num=num*11/10;
    if(mod.seal)num=num*11/10;
    if(mod.featured)num=num*15/10;
    return num/1000;
}
#endif
