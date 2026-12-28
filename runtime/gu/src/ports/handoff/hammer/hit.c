#include "relink.h"
/* Local port of the workspace's reviewed GU SDK lookup guards
 * (lance_attack.c SHA256 0e8033fc7b797593aab3d4cf9239108842ffcf8dcc68ff9d137723517c86e107).
 * Scope this port to the Hammer vtable, w02 blunt HDP row and owned slots.
 */
#include <stdint.h>
#include <stdbool.h>
/* GU 1.4.0 PC, FB08F1D20FD1204FE7070672777F869B. Use the native helpers
 * inside main+2b72d4. No code hooks, table edits or shared template writes. */
enum {
    CONTROL = 0x188ca48, PLAYERS = 0x1885b58, QUEST = 0x188ad90,
    HIT_MANAGER = 0x1857830, HAMMER_VTABLE = 0x174ac20,
    ATTACK_OPTIONS = 0x162891c, DRAWN = 0x2a263c, MOTION = 0x53a058,
    LOOKUP = 0x2a8a88, CREATE = 0x168960, BIND_MOTION = 0x1696c4,
    APPLY_OPTIONS = 0x2b76cc,
    HIT_SLOT = 0x3020, HIT_DATA = 0x3198, HIT_SIZE = 0x319c, PUBLISHED = 0x31b4,
    ACTIVE = 5, FLAGS = 48, POWER = 56, STUN = 86, DELAY = 92, DURATION = 96,
    GU_PER_FRONTIER_TICK = 2,
};

typedef uint8_t Byte;
typedef const Byte *(*GetRow)(Byte *, int);
typedef unsigned (*GetValue)(Byte *);
typedef void (*Create)(Byte *, int, Byte *, const Byte *, const Byte *, int, int, int);
typedef void (*BindMotion)(Byte *, unsigned, int, int, int);
typedef void (*ApplyOptions)(Byte *, Byte *, const Byte *, uint32_t);

static const Byte *ptr(const Byte *base, unsigned offset)
{
    return *(const Byte *const *)(base + offset);
}

static uint32_t word(const Byte *base, unsigned offset)
{
    return *(const uint32_t *)(base + offset);
}

static uint16_t half(const Byte *base, unsigned offset)
{
    return *(const uint16_t *)(base + offset);
}

/* Relink dispatches the HDP lookup without rewriting the retail code words. */
static bool lookup_supported(const Byte *game)
{
    return word(game, LOOKUP) == 0xe3032198 && word(game, LOOKUP + 4) == 0xe7900002;
}

static bool motion_supported(const Byte *game)
{
    if (word(game,MOTION)==0xe1a01000) return true;
    if (word(game,MOTION)!=0xe51ff004 || word(game,0x2a740c)!=0xe51ff004 ||
        word(game,0x7aef68)!=0xe1a01000 || word(game,0x7cbdb4)!=0xe5d02000) return false;
    typedef unsigned (*HashName)(const char *,int);
    typedef const uint32_t *(*LookupName)(unsigned);
    const unsigned key=((HashName)(game+0x7cbdb4))("mhgu::WaterRuntimeV1",-1)&0x7fffffff;
    const uint32_t *d=((LookupName)(game+0x7aef68))(key);
    if (!d || d[8]!=0x31545257 || !d[9] || (d[9]&3)) return false;
    const uint32_t *api=(const uint32_t*)d[9];
    if (api[0]!=d[8] || api[1]!=1 || api[2]!=0x58 || api[6]<0x32010f0) return false;
    uintptr_t image=api[6]-0x10f0;
    const bool revised=d[9]==image+0x22e028;
    const unsigned shift=revised ? 0x38c : 0;
    if ((image&0xffff) || image>0xffd00000u || api[12]!=image+0x23e4 ||
        word(game,MOTION+4)!=image+shift+0xab6b0 || word(game,0x2a7410)!=image+shift+0xab3b0) return false;
    if (revised && (word((const Byte *)image,0x40)!=0xd4fc60d4 ||
                    word((const Byte *)image,0x44)!=0xec53da4a)) return false;
    const Byte *b=(const Byte *)(image+shift);
    return word(b,0xab6b0)==0xe92d5000 && word(b,0xab6b4)==0xe300c043 && word(b,0xab6b8)==0xeafffea7 &&
           word(b,0xab3b0)==0xe92d5000 && word(b,0xab3b4)==0xe300c013 && word(b,0xab3b8)==0xeaffff67 &&
           word(b,0xab15c)==0xe24ddb02 && word(b,0xab160)==0xe24ddc02 && word(b,0xab164)==0xe88d0fff;
}

static bool supported(const Byte *game)
{
    return word(game, CREATE) == 0xe92d48f0 && word(game, CREATE + 4) == 0xe1a04000 &&
           lookup_supported(game) &&
           word(game, BIND_MOTION) == 0xe590c030 && word(game, BIND_MOTION + 4) == 0xe38ccc01 &&
           word(game, APPLY_OPTIONS) == 0xe92d4ff0 && word(game, APPLY_OPTIONS + 4) == 0xe24dd01c &&
           motion_supported(game) && word(game, DRAWN) == 0xe3021749 &&
           word(game, 0x2b737c) == 0xebfac577 && word(game, 0x2b74f8) == 0xeb000073 &&
           word(game, ATTACK_OPTIONS) == 7 && word(game, 0x2b7ed4) == 0xe12fff1e;
}

static bool local_slot(const Byte *p, const Byte *game)
{
    const Byte *players = ptr(game, PLAYERS), *control = ptr(game, CONTROL);
    const Byte *quest = ptr(game, QUEST);
    if (!players || !control || !quest || quest[80] != 2 || !ptr(game, HIT_MANAGER))
        return false;
    const unsigned slot = word(control, 0x30);
    if (slot >= 4 || ptr(players, 0x1c + 4 * slot) != p ||
        (p[0x13cc] & 5) != 1 || (int16_t)half(p, 0x13d6) <= 0 ||
        half(p, 0x2506) != 0x10 || (unsigned)(half(p, 0x250a) - 0x8000) >= 2 ||
        half(p, 0x4b4) == 0xffff || p[HIT_SLOT + ACTIVE])
        return false;
    const Byte *equip = ptr(p, 0x13c4), *vt = ptr(p, 0);
    return equip && equip[0x4d4] == 2 && vt == game + HAMMER_VTABLE &&
           ptr(vt, 0x7c4) == game + 0x1176c6c && ptr(vt, 0x7c8) == game + 0x2b7ed4;
}

int hammer_hit(void *player, uint8_t *base, unsigned power, unsigned ko, unsigned duration, unsigned id) {
    Byte *p = player;
    if (!p || !power || !duration || !supported(base)) return -1;
    if (!local_slot(p,base)) return p[HIT_SLOT+ACTIVE] ? -2 : -3;
    const Byte *data=ptr(p,HIT_DATA), *size=ptr(p,HIT_SIZE);
    if (!data || !size || !ptr(data,0) || !ptr(data,0x64) || !ptr(data,0x68) ||
        ptr(ptr(data,0),0x40)!=base+0x270d8c || ptr(ptr(data,0),0x44)!=base+0x270d98) return -4;
    static const struct {unsigned timing,pow,kind,shape,stun;} checked[10]={
        [1]={0x80016,15,1,3,22}, [2]={0x80034,42,1,0,15},
        [3]={0xa0022,90,3,4,50}, [9]={0xa0000,76,2,1,27},
    };
    if(id>=10 || !checked[id].pow)return -5;
    const Byte *row=((GetRow)(base+LOOKUP))(p,id);
    if(!row || word(row,0)!=checked[id].timing || half(row,4)!=checked[id].pow ||
        row[8]!=checked[id].kind || word(row,12)!=1 || row[32]!=checked[id].shape ||
        row[33]!=2 || row[34]!=checked[id].stun) return -5;
    Byte *hit=p+HIT_SLOT;
    unsigned opts=word(base,ATTACK_OPTIONS)|(((GetValue)(base+DRAWN))(p)?0x10:0);
    ((Create)(base+CREATE))(hit,0,p,row,size,row[32],15,1);
    *(uint32_t*)(hit+FLAGS)=0x02000628;
    ((BindMotion)(base+BIND_MOTION))(hit,((GetValue)(base+MOTION))(p),0,0,0);
    *(uint16_t*)(hit+POWER)=power;
    hit[STUN]=ko>127?127:ko; /* +2b78a0 signed read. Never wrap 130. */
    *(float*)(hit+DELAY)=0;
    *(float*)(hit+DURATION)=(float)duration;
    ((ApplyOptions)(base+APPLY_OPTIONS))(p,hit,row,opts);
    if(hit[STUN]>127)hit[STUN]=127;
    *(uint32_t*)(p+PUBLISHED)=1;
    return 1;
}
