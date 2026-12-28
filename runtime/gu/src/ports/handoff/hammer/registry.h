#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "shared_motion.h"
typedef struct {unsigned motion; int blend,start,yaw; const void *a,*b;} Motion;
_Static_assert(sizeof(Motion)==24,"GU motion row");
static uint8_t *mainbase;
typedef unsigned (*Hash)(const char *, int);
typedef const unsigned *(*Find)(unsigned);
static int tick(void *,const void *);
static void reset(void *,uint32_t);
static int passthrough(void *p,const void *r){
    (void)p;
    return !r||((const uint8_t*)r)[6]?-1:-2;
}
static const char description[]="持锤原地按住R挥转，推摇杆按住R蓄力。\r\n五档松开使出双连砸，同向双推可拔刀跑。";
#define U(p,n) (*(uint32_t*)((uint8_t*)(p)+(n)))
#define F(p,n) (*(float*)((uint8_t*)(p)+(n)))
#define W(p,n) (*(uint16_t*)((uint8_t*)(p)+(n)))
#define P(p,n) (*(uint8_t**)((uint8_t*)(p)+(n)))
static bool hunter(uint8_t *p){
    uint8_t *q=P(mainbase,0x188ad90), *m=P(mainbase,0x1885b58),*ctl=P(mainbase,0x188ca48);
    return p && q && q[80]==2 && ctl && m && U(ctl,0x30)<4 && P(m,28+4*U(ctl,0x30))==p &&
           P(p,0)==mainbase+0x174ac20 && P(p,0x13c4) && P(p,0x13c4)[0x4d4]==2 &&
           (p[0x13cc]&5)==1 && (int16_t)W(p,0x13d6)>0;
}
static bool prepare(uintptr_t base){
    mainbase=(uint8_t*)base;
    if(U(mainbase,0x7aef68)!=0xe1a01000||U(mainbase,0x7aef6c)!=0xe59f0030||
       U(mainbase,0x7cbdb4)!=0xe5d02000||U(mainbase,0x7cbdb8)!=0xe3520000||
       U(mainbase,0x2831e0)!=0xe92d4800||U(mainbase,0x283204)!=0xe12fff1c||
       U(mainbase,0x2b6e94)!=0xe92d4010||
       P(mainbase,0x174ac20+0x7c4)!=mainbase+0x1176c6c||P(mainbase,0x174ac20+0x7c8)!=mainbase+0x2b7ed4){
        return false;
    }
    return hammer_motion_route(base) != 0;
}
