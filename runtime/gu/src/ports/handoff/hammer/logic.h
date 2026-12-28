/* 60 Hz GU cursor. Charge units are 30 Hz Frontier updates.
 * Animation starts, hit windows and cancel gates in Plan are GU preview values.
 * They are never asserted to be the MHF-Z action table. */
#ifndef HAMMER_LOGIC
#define HAMMER_LOGIC
#include <stdint.h>
#include <stdbool.h>
typedef enum {
    idle, run, charge, sprint, spin,
    draw, one_hand, swing, vertical1, vertical2, vertical3, side, charge_up,
    charge1, charge2, charge3, flurry_first, flurry_loop, charge4, charge5,
    spin1, spin2, spin3, move_count
} Move;
typedef struct {unsigned mv,ko,plus1,plus2;} Hit;
typedef struct {unsigned motion,start,gate,end,at[3];} Plan;
#include "values.inc"
static const Plan plan[move_count]={
    [run]={0x138c,0,30,0,{0}},
    [charge]={0x140b,0,0,0,{0}},
    [sprint]={0x140b,0,0,0,{0}},
    [spin]={0x13ef,0,0,78,{54}},
    [draw]={0x140e,8,44,84,{24}},
    [one_hand]={0x13ee,0,70,110,{52}},
    [swing]={0x13f7,0,78,130,{48}},
    [vertical1]={0x13ee,0,62,110,{52}},
    [vertical2]={0x13f8,0,48,96,{32}},
    [vertical3]={0x13f7,0,74,132,{48}},
    [side]={0x13ed,0,36,80,{22}},
    [charge_up]={0x140f,0,42,92,{24}},
    [charge1]={0x13f1,0,40,90,{24}},
    [charge2]={0x140f,0,58,100,{20,42}},
    [charge3]={0x13f2,0,94,146,{18,76}},
    [flurry_first]={0x13ee,18,46,92,{34}},
    [flurry_loop]={0x13f8,0,46,92,{32}},
    [charge4]={0x13f2,0,104,164,{18,64,80}},
    /* Two GU motions. A single attack slot must expire before issuing the next. */
    [charge5]={0x13ee,0,170,220,{52,90,148}},
    [spin1]={0x13f2,0,100,160,{18,64,80}},
    [spin2]={0x13f2,0,100,160,{18,64,80}},
    [spin3]={0x13f2,0,100,160,{18,64,80}},
};
enum { X=0x20,R=0x40,B=0x80,A=0x100 };
typedef struct {unsigned rank;bool over,just;} Level;
static inline Level rank_at(unsigned ticks,unsigned span){
    unsigned n=0;
    while(n<5 && ticks>=(n+1)*span)n++;
    return (Level){n==5?2:n+1,n==5,n>=2&&n<5&&ticks<=n*span+6};
}
static inline Move release(Level l,bool isrun,bool moving){
    if(l.rank==3&&(isrun||moving))return flurry_first;
    const Move m[]={idle,charge1,charge2,charge3,charge4,charge5};
    return m[l.rank];
}
/* Client IDs describe transitions only. No implicit MHF attack IDs. */
static inline unsigned frontier_id(Level l,bool running,bool moving){
    static const unsigned mapping[3][5]={{15,6,7,25,46},{16,17,20,25,46},{51,52,53,54,55}};
    return mapping[running?2:moving?1:0][l.rank-1];
}
static inline Move exit_charge(Level l,bool running,bool moving,bool blocked,bool empty,bool released){
    if(empty)return release(l,running,moving);
    if(running&&(!moving||blocked))return idle;
    if(released)return release(l,running,moving);
    return running?sprint:charge;
}
static inline bool spends(Move m){return m==charge||m==sprint||m==run;}
static inline Move link_attack(Move from,unsigned key){
    if(key&X){
        switch(from){
        case draw:case charge2:return one_hand;
        case charge_up:case side:return vertical1;
        case vertical1:return vertical2;
        case vertical2:return vertical3;
        case flurry_first:case flurry_loop:return flurry_loop;
        default:break;
        }
    }
    if(key&A){
        switch(from){
        case draw:case charge2:case flurry_first:case flurry_loop:return swing;
        case charge1:case charge_up:return side;
        default:break;
        }
    }
    return idle;
}
typedef struct {unsigned phase,angle;float remaining;} Tap;
static inline bool tap(Tap *t,int mag,unsigned angle,float dt){
    if((t->remaining-=dt)<=0)t->phase=0;
    if(mag<48){
        if(t->phase==2){t->phase=3;t->remaining=24;}
        /* While centered, keep the first push armed. Only the two
           intervals AFTER the first push have a deadline. */
        if(t->phase<=1){t->phase=1;t->remaining=24;}
    }else if(mag>=80){
        if(t->phase==3){
            unsigned a=(angle-t->angle)&65535;
            t->phase=0;
            return a<=0x1000||a>=0xe000;
        }
        if(t->phase==1){t->phase=2;t->angle=angle;t->remaining=24;}
    }
    return false;
}
#endif
