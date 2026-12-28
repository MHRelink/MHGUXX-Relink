#include "relink.h"
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#define LOG(...) STYLE_TRACE("[Horn] " __VA_ARGS__)
typedef uint8_t U;
typedef uint32_t W;
typedef uint16_t H;
#define READ(t,p,i) (*(t*)((U*)(p)+(i)))
#define word(p,i) READ(W,p,i)
#define ptr(p,i) READ(U*,p,i)
#define half(p,i) READ(H,p,i)
#define val(p,i) READ(float,p,i)
enum { STYLE=51212, HH=12, X=32, A=256, R=64, B=128, Y=16, SPECIAL=0x80000000u };
static U *game,*owner,*quest;
static W questid;
static U *local(void){
    U *ctrl=ptr(game,0x188ca48), *manager=ptr(game,0x1885b58);
    if(!ctrl||!manager||word(ctrl,0x30)>3) return 0;
    return ptr(manager,28+word(ctrl,0x30)*4);
}
/* Optional adapter for the exposed WRT1 descriptor. On the inspected version
 * WaterEntry takes over the player's action group. It owns swimming, recitals,
 * inputs and hit reactions. Never route through a private water function. */
static bool style_bound,water_running;
static U *water_player,*water_quest;
static W water_last;
static bool water_known(W id){
    return id==10011582u||id==10011583u||id==10011584u||id==10011586u;
}
static bool water_core(void){
    W key=((W(*)(const char*,int))(game+0x7cbdb4))("mhgu::WaterRuntimeV1",-1)&0x7fffffff;
    const W *d=((W*(*)(W))(game+0x7aef68))(key);
    if(!d||d[8]!=0x31545257u||!d[9]||(d[9]&3u))return false;
    const W *api=(const W*)d[9];
    if(api[0]!=d[8]||api[1]!=1||api[2]!=0x58u)return false;
    /* af2f71e6 publishes even after failed initialization. Distinguish the
     * installed WaterEntry hook from the bow at the same FB08 function. */
    W mod=api[6]-0x10f0u;
    return !(mod&65535u)&&api[12]==mod+0x23e4u&&
           word(game,0x2a740c)==0xe51ff004u&&word(game,0x2a7410)==mod+0xab3b0u&&
           word(game,0x2f331c)==0xe51ff004u&&word(game,0x2f3320)==mod+0xab720u;
}
static bool water_state(U *p,U *q){
    if(!style_bound||!p||!q||q[80]!=2||!ptr(q,164)||ptr(p,0)!=game+0x174fb80||
       !ptr(p,0x13c4)||ptr(p,0x13c4)[0x4d4]!=HH)return false;
    W group=half(p,0x2506),sub=half(p,0x250a),m=half(p,0x4b4);
    bool swimming=group==0x10u&&sub==0x81e0u;
    /* Do not test only the quest number. Stage 55 also has playable land. */
    if(swimming&&m>=0xe00u&&m<0x1000u)return true;
    if(!water_running)return false;
    if(swimming)return true;
    if(!water_known(word(ptr(q,164),8)))return false;
    if(p[0x1054]==255|| (m>=0xe00u&&m<0x1000u))return true;
    return water_player==p&&water_quest==q&&group==0x40u;
}
static bool yield_water(U *p){
    if(!style_bound||!p||p!=local())return false;
    return water_state(p,ptr(game,0x188ad90));
}

static int map(void *p,const void *row){
    const U *req=row;
    if(yield_water(p))return -1;
    return !req||req[6] ? -1:-2;
}
/* A landing can resume only the local horn's own interrupted sprint. */
enum { DROP_NONE, DROP_AIR, DROP_LAND, STEP_UP };
static W drop_state,drop_clock,run_frame,resume_frame;
static void cancel_drop(void){drop_state=DROP_NONE;resume_frame=0;}
static const char style_info[]="拔刀后按R演奏，A、X、X+A切换音色。\r\n演奏中短按R+A重奏，按住至出音转为樱音。";
static bool motion_entry(void){
    const W *entry=(const W*)(game+0x2a8d10u);
    if(entry[2]!=0xe1a04000u||entry[3]!=0xe30f0fffu||
       entry[4]!=0xe5951000u||entry[5]!=0xe1510000u)return false;
    W branch=entry[0],target=entry[1];
    if(branch==0xe92d4830u)return target==0xe1a05001u;
    if(branch!=0xe51ff004u||(target&3u))return false;
    return (target>=0x03200000u&&target<0x03e00000u)||
           (target>=0xf0100000u&&target<0xf8100000u);
}
static bool score_supported(void), contact_supported(void), damage_supported(void);
static bool prepare(uintptr_t base){
    game=(U*)base;
    if(word(game,0x7aef68)!=0xe1a01000||word(game,0x7aef6c)!=0xe59f0030||
       word(game,0x7cbdb4)!=0xe5d02000||word(game,0x7cbdb8)!=0xe3520000||
       word(game,0x11c307c)!=0xe302150a||word(game,0x11c3080)!=0xe19010b1||
       word(game,0x11c93f0)!=0xe92d4ff0||word(game,0x11c93f4)!=0xe24dd024||
       word(game,0x2831e0)!=0xe92d4800||word(game,0x2831e4)!=0xe3a0cc25||
       !motion_entry()||word(game,0x2b6e94)!=0xe92d4010){
        return false;
    }
    return score_supported() && contact_supported() && damage_supported();
}
#include "../live/menu.h"

#include <stdbool.h>
#include <stdint.h>
typedef struct { unsigned pattern,effect,first,add,cap; } Song;
#include "scores.inc"
enum { SAKURA=9, CHARGE=20, SONIC_EVENT=11, ACOUSTIC_EVENT=12, ENCORE_EVENT=10 };
typedef struct {
    unsigned notes, hits, hold;
    unsigned left[FX_COUNT]; /* 60 game ticks per second */
    unsigned char rank[FX_COUNT];
    bool converted;
} Score;
static inline const Song *lookup_song(unsigned bits,bool acoustic){
    const Song *best=0;
    for(unsigned i=acoustic?70:0;i<(acoustic?78u:70u);++i){
        const Song *r=songs+i;
        unsigned mask=r->pattern>4095?65535:r->pattern>255?4095:255;
        if((bits&mask)==r->pattern && (!best||best->pattern<r->pattern)) best=r;
    }
    return best;
}
static inline void age_score(Score *s,unsigned elapsed){
    for(unsigned i=1;i<FX_COUNT;i++){
        if(s->left[i]>elapsed) s->left[i]-=elapsed;
        else {s->left[i]=0;s->rank[i]=0;}
    }
}
static inline void contact(Score *s,bool weapon,bool settled){
    if(weapon&&settled&&s->hits<CHARGE) ++s->hits;
}
static inline bool acoustic_ready(const Score *s){
    return s->hits>=CHARGE&&lookup_song(s->notes,true)!=0;
}
static inline void stop_recital(Score *s){
    s->hold=0;s->converted=false;
}
static inline void sheathe(Score *s){
    stop_recital(s);s->notes=0;
}
static inline void hold_special(Score *s,unsigned dt){
    s->hold+=dt;
    if(s->hold>24)s->hold=24;
}
static inline bool short_release(Score *s){
    bool ok=s->hold>0&&s->hold<24&&!s->converted;
    stop_recital(s);return ok;
}
static inline const Song *append(Score *s,unsigned color){
    if(s->hold&&!s->converted){color=SAKURA;s->converted=true;}
    if(!color||color>SAKURA)return 0;
    s->notes=(s->notes<<4)|color;
    return lookup_song(s->notes,false);
}
/* Two local editions agree on +120 for self. Preserve the source table separately.
   The three contradictory cap=120 records never reduce a longer active buff. */
static inline void apply_song(Score *s,const Song *r,bool maestro){
    if(!r||!r->first)return;
    unsigned k=r->effect,scale=(maestro&&k<FX_physical)?90u:60u;
    if(k>=FX_physical||!s->left[k]){
        s->left[k]=scale*r->first;s->rank[k]=1;
    }else{
        unsigned add=(k==FX_self?120:r->add)*scale, limit=r->cap*scale;
        unsigned next=(k==FX_ear_s||k==FX_ear_l||k==FX_wind_s)?add:s->left[k]+add;
        if(next>limit)next=limit;
        if(next>s->left[k])s->left[k]=next;
        s->rank[k]=2;
    }
}
static inline const Song *release_event(Score *s,unsigned event){
    const Song *r=0;
    if(event==ENCORE_EVENT) r=lookup_song(s->notes,false);
    if(event==ACOUSTIC_EVENT&&acoustic_ready(s)){r=lookup_song(s->notes,true);s->hits=0;}
    if(r)sheathe(s);
    return r;
}
enum Action { IDLE,DRAW,RIGHT,LEFT,HILT,SLAM,RAISE,THRUST,KICK,RUN,SPIN,
              BEGIN,PLAY1,PLAY2,PLAY3,END,WAIT1,WAIT2,WAIT3,ENCORE,SONIC,ACOUSTIC };
static inline bool reciting(unsigned a){return a>=WAIT1&&a<=WAIT3;}
static inline unsigned into_song(unsigned a){
    if(a==DRAW||a==LEFT||a==RIGHT)return PLAY3;
    if(a==SLAM||a==THRUST)return PLAY2;
    return a==HILT?PLAY1:BEGIN;
}
static inline unsigned chain(unsigned a,unsigned count,bool x,bool y,bool r,bool move){
    if(reciting(a)){
        if(r)return END;
        return x&&y?PLAY3:x?PLAY2:y?PLAY1:IDLE;
    }
    if(r&&a==RAISE)return PLAY2; /* Buffer until the thrust has actually played. */
    if(r&&a!=KICK&&a!=END) return into_song(a);
    if(a==RUN)return y?SPIN:x?RIGHT:IDLE;
    if(a==SPIN)return x&&y?THRUST:x?LEFT:IDLE;
    if(a==THRUST||a==RAISE)return x&&y?THRUST:IDLE;
    if(a==KICK||a==END)return IDLE;
    if(x&&y)return move||a==HILT?RAISE:SLAM;
    if(x)return a==RIGHT||a==DRAW?LEFT:RIGHT;
    if(y&&(a!=HILT||count<3))return HILT;
    return IDLE;
}

#include "../motion.h"
/* GU FB08 only. Calls and ownership follow the shared Forge audio interface.
   Keys are private to cn_horn. Sample assignments are listening candidates. */
static void horn_audio(U *p,W sample,W at,bool inspect_only){
    if(sample>=18||sample==5||p!=local()||p!=owner||!quest||quest[80]!=2)return;
    if(word(game,0x4eeabc)!=0xe1a07000||word(game,0x4eeac0)!=0xe3560000||
       word(game,0x887660)!=0xe1a01000||word(game,0x887664)!=0xe59f0010||
       word(game,0xb68284)!=0xe59230a4||word(game,0xb68288)!=0xe3530000){LOG("audio ABI mismatch");return;}
    U *mgr=ptr(game,0x2126a64),*audio=ptr(game,0x1896f5c);
    if(!mgr||!audio||!ptr(mgr,0)||!ptr(ptr(mgr,0),48)){LOG("no audio manager");return;}
    typedef void* (*Resolve)(void*,void*,const char*,unsigned);
    typedef const H* (*Lookup)(void*,unsigned);
    typedef void (*Queue)(void*,unsigned,void*,unsigned,void*,const void*);
    const char *path="sound\\se\\pl\\cn_horn\\we08";
    W key=6200+sample;
    void *sr=((Resolve)ptr(ptr(mgr,0),48))(mgr,game+0x2125bec,path,1);
    if(!sr){LOG("no SRQR id=%u",key);return;}
    if(inspect_only){
        /* No playback or retained resource pointer during the quest check. */
        W mask=0;
        for(W i=0;i<18;i++){
            if(i==5)continue;
            const H *entry=((Lookup)(game+0xb68280))(sr,6200+i);
            if(entry&&*entry==6200+i)mask|=1u<<i;
        }
        LOG("cue bank present=%x expected=3ffdf",mask);
        ((void(*)(void*))(game+0x887660))(sr);
        return;
    }
    const H *row=((Lookup)(game+0xb68280))(sr,key);
    if(row&&*row==key){
        ((Queue)(game+0x4eeaa4))(audio,11,sr,key,p,p+64);
        LOG("queued id=%u at=%u clip=%x cursor=%u",key,at,half(p,0x4b4),(W)val(p,0x500));
    }else LOG("missing SRQR id=%u",key);
    ((void(*)(void*))(game+0x887660))(sr);
}

static void voice(U *p,W sample,W at){horn_audio(p,sample,at,false);}

static Score score;
static unsigned move;
static W adjusted_ko(W,W);
/* Isolated local hits only. Observe the post-filter damage queue, never count presses. */
static const void *predecessor;
static bool ours(U *p){
    return p&&p==owner&&quest&&quest==ptr(game,0x188ad90)&&quest[80]==2&&
           p==local()&&ptr(p,0)==game+0x174fb80&&ptr(p,0x13c4)&&ptr(p,0x13c4)[0x4d4]==HH&&
           (p[0x13cc]&5)==1&&(int16_t)half(p,0x13d6)>0&&
           half(p,0x2506)==0x10&&(unsigned)(half(p,0x250a)-0x8000)<2;
}
/* GU horn-specific successful contact callback. It follows the native collision filter.
   A creature can only credit one given hit serial once. */
typedef int (*Callback)(U*,U*,U*,int);
static U *seen[16];
static H serial;
static void reset_targets(void){for(W i=0;i<16;i++)seen[i]=0;}
static int observe(U *p,U *hit,U *enemy,int kind){
    int result=((Callback)predecessor)(p,hit,enemy,kind);
    if(kind!=1||!ours(p)||hit!=p+0x3020||ptr(hit,12)!=p||hit[16]||hit[109]!=1||
       !enemy||!ptr(enemy,0x1428)||move==ACOUSTIC||move==SONIC)return result;
    if(serial!=half(hit,52)){serial=half(hit,52);reset_targets();}
    for(W i=0;i<16;i++){
        if(seen[i]==enemy)break;
        if(!seen[i]){
            seen[i]=enemy;
            contact(&score,true,true);
            voice(p,2,(W)val(p,0x500));
            LOG("contact move=%u serial=%u target=%x charge=%u",move,serial,(W)enemy,score.hits);
            break;
        }
    }
    return result;
}
/* Local HH only. FB08 cUIOWeaponPipe / +4c -> 649c48 -> 649c60.
   Run the real panel first. Restore only the layers our previous frame hid. */
static const void *pipe_prev;
static U *last_gui,*hidden_layers[64];
static W panel_active,reported;
static W pipe_frame(U *panel){
    typedef W (*Pipe)(U*);
    typedef void (*Visible)(U*,W,W);
    Visible visible=(Visible)(game+0x5455c4);
    bool pipe=panel&&ptr(panel,0)==game+0x1778c20;
    U *gui=pipe?ptr(panel,36):NULL;
    W n=gui?word(gui,664):0;
    if(gui&&gui==last_gui&&n<=64&&ptr(gui,248))
        for(W i=0;i<n;i++)
            if(hidden_layers[i]&&hidden_layers[i]==ptr(ptr(gui,248),i*4))visible(gui,i,1);
    last_gui=NULL;
    for(W i=0;i<64;i++)hidden_layers[i]=NULL;
    W ret=((Pipe)pipe_prev)(panel);
    if(!pipe||!owner||owner!=local()||!quest||quest!=ptr(game,0x188ad90)||
       quest[80]!=2||water_state(owner,quest)||!ptr(owner,0x13c4)||ptr(owner,0x13c4)[0x4d4]!=HH){
        panel_active=0;return ret;
    }
    gui=ptr(panel,36);
    n=gui?word(gui,664):0;
    if(!reported){LOG("pipe layers=%u panel=%x",n,(W)panel);reported=1;}
    if(!gui||!ptr(gui,248)||!n||n>64){panel_active=0;return ret;}
    last_gui=gui;
    panel_active=1;
    for(W i=0;i<n;i++){
        U *layer=ptr(ptr(gui,248),i*4);
        if(layer&&(word(layer,0x54)&1)){hidden_layers[i]=layer;visible(gui,i,0);}
    }
    return ret;
}
static bool score_supported(void){
    return word(game,0x649c48)==0xe92d4010&&word(game,0x649c4c)==0xe1a04000&&word(game,0x649c60)==0xe92d4830&&word(game,0x649c64)==0xe1a04000&&
       word(game,0x649c5c)==0xeaffffff&&word(game,0x649f30)==0xe5940024&&
       ptr(game,0x1778c6c)==game+0x649c48&&word(game,0xa33e88)==0xe5902054&&
       word(game,0x5455c4)==0xe5903298&&word(game,0x5455c8)==0xe1530001;
}
static bool contact_supported(void){
    return word(game,0x11cac78)==0xe92d4830 && word(game,0x11cac7c)==0xe1a05003 &&
           ptr(game,0x174fb80+0x94)==game+0x11cac78;
}
/* Each event builds a single private GU hit. Verify row identity before use.
   No writes to HDP templates, no detours on native attack/skill/hitzone lookups. */
typedef struct{W row,delay,duration,base,stun;} Template;
static const Template templates[]={
    {1,48,18,33,20},{2,50,12,30,20},{3,16,6,10,0},{4,28,14,30,20},
    {5,24,6,15,5},{6,26,32,45,25},{15,42,20,35,22},{16,26,20,30,25},
    {18,18,18,25,22},{14,26,16,20,15},{20,18,14,12,6},{21,10,14,22,8}
};
/* Keep the actual dispatch and the water module's predecessor intact. */
static bool compatible_motion_query(void){
    W op=word(game,0x53a058);
    if(op==0xe1a01000u)return true;
    if(op!=0xe51ff004u||!water_running||!water_core())return false;
    W target=word(game,0x53a05c);
    if(target!=word(game,0x2a7410)+0x300u)return false;
    const U *stub=(const U*)target;
    if(word(stub,0)!=0xe92d5000u||word(stub,4)!=0xe300c043u||
       word(stub,8)!=0xeafffea7u||word(stub,12)!=0xe320f000u)return false;
    static bool verified;
    if(!verified){LOG("water motion query verified=%x",target);verified=true;}
    return true;
}
static bool publish(U *p,W id,W mv,W ko,W delay,W life){
    if(!ours(p)||!ptr(game,0x1857830)||!ptr(p,0x3198)||!ptr(p,0x319c)||p[0x3025]||
       half(p,0x4b4)==65535||word(game,0x168960)!=0xe92d48f0||word(game,0x168964)!=0xe1a04000||
       word(game,0x1696c4)!=0xe590c030||word(game,0x1696c8)!=0xe38ccc01||
       word(game,0x2b76cc)!=0xe92d4ff0||word(game,0x2b76d0)!=0xe24dd01c||
       !compatible_motion_query()||word(game,0x162891c)!=7||
       ptr(ptr(p,0),0x7c8)!=game+0x2b7ed4||ptr(ptr(p,0),0x7c4)!=game+0x11c9308)return false;
    const Template *t=0;
    for(unsigned i=0;i<sizeof(templates)/sizeof(*templates);++i)
        if(templates[i].row==id)t=templates+i;
    if(!t)return false;
    W check=word(game,0x2a8a88);
    if(check!=0xe3032198&&(check!=0xe51ff004||word(game,0x2a8a8c)<0x03200000))return false;
    U *row=((U*(*)(U*,W))(game+0x2a8a88))(p,id);
    if(!row||half(row,0)!=t->delay||half(row,2)!=t->duration||half(row,4)!=t->base||
       row[8]!=1||word(row,12)!=(id==3?2u:1u)||row[32]!=(id==3)||row[34]!=t->stun){
        if(row) LOG("row mismatch %u %x %x %x %x %x",id,word(row,0),word(row,4),word(row,8),word(row,12),word(row,32));
        return false;
    }
    U *slot=p+0x3020;
    ((void(*)(U*,int,U*,U*,U*,int,int,int))(game+0x168960))(slot,0,p,row,ptr(p,0x319c),row[32],15,1);
    word(slot,48)=0x02000628;
    W motion=((W(*)(U*))(game+0x53a058))(p);
    ((void(*)(U*,W,int,int,int))(game+0x1696c4))(slot,motion,0,0,0);
    half(slot,56)=(H)mv; slot[86]=(U)adjusted_ko(ko,score.left[FX_stun]);val(slot,92)=(float)delay;val(slot,96)=(float)life;
    ((void(*)(U*,U*,U*,W))(game+0x2b76cc))(p,slot,row,7u|((p[0x2749]&1)?16u:0u));
    reset_targets();word(p,0x31b4)=1;
    LOG("publish move=%u row=%u mv=%u ko=%u delay=%u active=%u mot=%x",move,id,half(slot,56),slot[86],delay,life,half(p,0x4b4));
    return true;
}

#include "songs.h"
#include "../live/tone.h"
static float notice;
/* FB08. Bind to the actual GU shell collision. Never change the original hitzone data. */
typedef struct {
    U *enemy,*status;
    W id,serial,zone,seen[3],until[3],bonus,last_wave;
} Affected;
static Affected victims[10];
static W wave_serial,wave_token,wave_at,wave_kind,inside,applied_count;
static const void *prior_damage;
typedef W (*CalcDamage)(W,U*,U*,U*,W,W,U*,W);
static void clear_impact(void){
    for(W i=0;i<10;i++)victims[i].enemy=0;
    wave_token=0;applied_count=0;
}
static int family(unsigned kind){
    return kind==FX_physical?0:kind==FX_elemental?1:kind==FX_no_escape?2:-1;
}
static W remain(Affected *v,int i,W now){
    return v->seen[i]>=now&&now>v->until[i]?now-v->until[i]:0;
}
static W raw_active(U *enemy,U *status){
    return enemy&&status&&owner&&owner[0x1054]==enemy[0x1054]&&(int32_t)word(status,0x370)>0;
}
static Affected *find_victim(U *enemy,U *status,W now,bool create){
    Affected *unused=0;
    for(W i=0;i<10;i++){
        Affected *v=victims+i;
        if(v->enemy==enemy){
            if(v->status==status&&v->id==word(enemy,0xb5f0)&&v->serial==half(status,0x1b6)&&v->zone==enemy[0x1054])return v;
            v->enemy=0;
        }
        if(!v->enemy||!(remain(v,0,now)||remain(v,1,now)||remain(v,2,now)))unused=v;
    }
    if(!create||!unused)return 0;
    unused->last_wave=unused->bonus=0;
    unused->enemy=enemy;unused->status=status;unused->id=word(enemy,0xb5f0);
    unused->serial=half(status,0x1b6);unused->zone=enemy[0x1054];
    for(W i=0;i<3;i++)unused->seen[i]=unused->until[i]=0;
    return unused;
}
static bool in_quest(void){
    return owner&&quest&&quest==ptr(game,0x188ad90)&&quest[80]==2&&owner==local()&&
        ptr(owner,0x13c4)&&ptr(owner,0x13c4)[0x4d4]==HH&&(int16_t)half(owner,0x13d6)>0;
}
static W impact_calc(W ctx,U *hit,U *enemy,U *pos,W fifth,W sixth,U *collision,W eighth){
    CalcDamage original=(CalcDamage)prior_damage;
    if(inside||!hit||!enemy||!collision||!in_quest()||hit[109]!=1||hit[58]==66)
        return original(ctx,hit,enemy,pos,fifth,sixth,collision,eighth);
    U *status=ptr(enemy,0x1428);
    if(!raw_active(enemy,status))return original(ctx,hit,enemy,pos,fifth,sixth,collision,eighth);
    W now=word(quest,28);
    U *shell=hit[16]==2?ptr(hit,12):0;
    bool mine=wave_token&&wave_at>=now&&wave_at-now<=120&&shell&&
        (W)shell==wave_token&&hit==shell+0x13a8&&!hit[110]&&ptr(hit,112)==owner&&
        ptr(shell,0)==game+0x1762294&&ptr(shell,0x136c)&&word(ptr(shell,0x136c),4)==57&&
        ptr(ptr(shell,0x136c),12)==owner;
    Affected *v=find_victim(enemy,status,now,false);
    W phys=v?remain(v,0,now):0,elem=v?remain(v,1,now):0;
    W index=collision[6];
    U *cell=index<8?status+0x418+4*index:0;
    U *row=cell?ptr(cell,0):0;
    bool adjust=row&&!mine&&phys&&elem&&v->bonus;
    U copy[12] __attribute__((aligned(4)));
    inside=1;
    if(adjust){
        for(W i=0;i<10;i++){
            W bonus=i<8?v->bonus:0;
            W z=(W)row[i]+bonus;
            copy[i]=z>255?255:z;
        }
        ptr(cell,0)=copy;
    }
    W result=original(ctx,hit,enemy,pos,fifth,sixth,collision,eighth);
    if(adjust){
        if(ptr(cell,0)==copy)ptr(cell,0)=row;
        else LOG("zone pointer changed during native call");
        if(applied_count++<24)LOG("resonance row target=%x part=%u left=%u/%u blunt=%u->%u fire=%u->%u restored=%u serial=%u",
            (W)enemy,index,phys,elem,row[1],copy[1],row[3],copy[3],ptr(cell,0)==row,half(hit,52));
    }
    if(mine&&status==ptr(enemy,0x1428)&&raw_active(enemy,status)){
        int k=family(wave_kind);
        v=find_victim(enemy,status,now,true);
        /* One application per monster per emitted shell, including pink.
           Wall clock is the GU countdown. Reapply inside 90s for +3 per cast up to +10.
           Refresh at cap. Keep the separate pink timer independent. */
        if(v&&k>=0&&wave_serial&&v->last_wave!=wave_serial){
            v->last_wave=wave_serial;
            W duration=5400;
            W raised=(remain(v,0,now)?v->bonus:0)+3;
            v->bonus=raised>10?10:raised;
            for(W i=0;i<2;i++){
                v->seen[i]=now;v->until[i]=now>duration?now-duration:0;
            }
            if(k==2){v->seen[2]=now;v->until[2]=now>18000?now-18000:0;}
            applied_count=0;
            LOG("wave contact target=%x status=%x instance=%u type=%u duration=%u result=%u part=%u wave=%u all=%u",
                (W)enemy,(W)status,v->serial,(W)k,duration,result,index,wave_serial,v->bonus);
        }
    }
    inside=0;return result;
}
static bool damage_supported(void){
    return word(game,0x176ad0)==0xe92d4ff0 && word(game,0x176ad4)==0xe24dd004 &&
           word(game,0x176ad8)==0xed2d8b10 && word(game,0xbab80)==0xe5900418;
}
static void activate(void){
    relink_attach(game+0x649c48,pipe_frame,&pipe_prev);
    relink_attach(game+0x11cac78,observe,&predecessor);
    relink_attach(game+0x176ad0,impact_calc,&prior_damage);
    style_bound=true;
}

/* Local acoustic wave. GU art event 57, level 0. Never keep a shell or event pointer.
   0 = no shell. 1 = GU shell submitted, unmodified. 2 = private slot adjusted.
   30/0 are attack parameters, not a promise of final damage. */
static unsigned wave(U *p){
    U *manager=ptr(game,0x1892550);
    if(!ours(p)||(move!=ACOUSTIC&&move!=SONIC)||!manager||!ptr(manager,0x100)||
       word(game,0x49ae60)!=0xe92d4070||word(game,0x49ae64)!=0xe1a05000||
       word(game,0x47ecb0)!=0xe92d4ff0||word(game,0x47ecb4)!=0xe28db01c||
       !ptr(game,0x1748954+20)){
        LOG("wave unavailable manager=%x alloc=%x init=%x",(W)manager,word(game,0x49ae60),word(game,0x47ecb0));
        return 0;
    }
    W first=word(game,0x48c4f0),target=word(game,0x48c4f4);
    if(!(first==0xe92d41f0&&target==0xe24dd008)&&
       !(first==0xe51ff004&&target>=0x3200000u&&target<((W)wave&~65535u)&&!(target&3)))return 0;
    W *event=((W*(*)(int,int))(game+0x49ae60))(16,16);
    if(!event)return 0;
    event[0]=(W)(game+0x1748954);event[1]=57;event[2]=0;event[3]=(W)p;
    U *shell=((U*(*)(U*,W*,int,int))(game+0x48c4f0))(manager,event,0,0);
    if(!shell)return 0;
    if(ptr(shell,0)!=game+0x1762294||ptr(shell,0x136c)!=(U*)event||
       event[1]!=57||event[3]!=(W)p){
        LOG("wave type=%x event_match=%u",word(shell,0)-(W)game,ptr(shell,0x136c)==(U*)event);
        return 1;
    }
    U *slot=shell+0x13a8;
    if(slot[5]!=1||slot[16]!=2||ptr(slot,12)!=shell||ptr(slot,112)!=p||slot[110]||
       !ptr(slot,132)||!word(slot,60)){
        LOG("wave slot active=%u kind=%u owner=%u source=%u origin=%u data=%x mask=%x",
            slot[5],slot[16],ptr(slot,12)==shell,ptr(slot,112)==p,slot[110],word(slot,132),word(slot,60));
        return 1;
    }
    unsigned before=half(slot,56),ko=slot[86];
    half(slot,56)=move==SONIC?300:300;slot[86]=0;
    LOG("wave event=57 power=%u->%u ko=%u->%u",before,half(slot,56),ko,slot[86]);
    if(move==SONIC)return 2; /* same damage carrier, no debuff or charge use */
    if(!++wave_serial)++wave_serial;
    wave_token=(W)shell;wave_at=word(quest,28);
    return 2;
}

/* Local-only approximate GU equivalents. No multiplayer dispatch. */
typedef struct {U score_id, timer_plus_one;} Binding;
static const Binding equivalents[FX_COUNT]={
    [FX_self]={0,1},[FX_attack_s]={2,2},[FX_attack_l]={6,2},
    [FX_defense_s]={21,3},[FX_defense_l]={22,3},[FX_clairvoyance]={23,7},
    [FX_hp_m]={9,4},[FX_hp_l]={10,4},[FX_stamina_s]={11,6},[FX_stamina_l]={14,6},
    [FX_recovery_s]={31,8},[FX_recovery_l]={33,8},[FX_goddess]={34,9},
    [FX_wind_s]={17,5},[FX_wind_l]={20,5},[FX_cold]={36,10},[FX_heat]={37,11},
    [FX_ear_s]={38,12},[FX_ear_l]={41,12},[FX_stun_guard]={42,13},
    [FX_paralysis_guard]={43,14},[FX_quake]={45,15},[FX_element]={56,16},
    [FX_fire_s]={46,17},[FX_fire_l]={47,17},[FX_water_s]={48,18},[FX_water_l]={49,18},
    [FX_thunder_s]={50,19},[FX_thunder_l]={51,19},[FX_ice_s]={52,20},[FX_ice_l]={53,20},
    [FX_dragon_s]={54,21},[FX_dragon_l]={55,21},[FX_flinch]={60,22},[FX_status]={67,24},
    [FX_heal_s]={25,0},[FX_heal_l]={27,0},[FX_antidote_s]={28,0},
    [FX_antidote_m]={29,0},[FX_deodorize]={30,0}
};
static bool native_song(U *p,unsigned song){
    if(song>74||word(game,0x2aff84)!=0xe92d4ff0||word(game,0x2aff88)!=0xe24dd004||!ours(p))return false;
    ((void(*)(U*,int,int))(game+0x2aff84))(p,(int)song,0);
    return true;
}
static void sharp(U *p,int delta){
    W ins=word(game,0x2ad288), dest=word(game,0x2ad28c);
    if((ins==0xe92d48f0&&dest==0xe1a06002)||
        (ins==0xe51ff004&&dest>=0x3200000u&&dest<((W)sharp&~65535u)&&!(dest&3)))
        ((void(*)(U*,int,int))(game+0x2ad288))(p,delta,0);
}
static void perform(U *p,const Song *song){
    if(!song)return;
    unsigned k=song->effect;
    apply_song(&score,song,false);
    Binding b=equivalents[k];
    if(k==FX_self&&song->pattern==0x22)b.score_id=1;
    LOG("song=%s pattern=%x rank=%u ticks=%u",labels[k],song->pattern,score.rank[k],score.left[k]);
    if(restore_note(p,k))return;
    if(k==FX_stun){LOG("stun note active ticks=%u",score.left[k]);return;}
    if(k==FX_sharpen_s||k==FX_sharpen_l){sharp(p,k==FX_sharpen_s?75:150);return;}
    if(!b.score_id&&!b.timer_plus_one){ LOG("model only effect=%s",labels[k]);return; }
    unsigned idx=b.timer_plus_one?b.timer_plus_one-1u:0;
    float old=val(p,0x29fc+idx*4);
    if(!native_song(p,b.score_id))return;
    if(b.timer_plus_one){
        float *timer=&val(p,0x29fc+idx*4);
        float *cap=&val(p,0x2a70+idx*4);
        /* Leave other hunters' longer timers alone. GUI cap follows the selected duration. */
        if(*timer>0&&*timer<=36000&&old>=0&&old<=36000){
            float wanted=(float)score.left[k];
            if(wanted<old)wanted=old;
            if(wanted<=36000&&*cap>0&&*cap<=36000){
                *timer=wanted;
                if(*cap<wanted)*cap=wanted;
            }
        }
        LOG("GU song=%u index=%u level=%u old=%u timer=%u cap=%u",b.score_id,idx,p[0x29dc+idx],(W)old,(W)*timer,(W)*cap);
    }else LOG("GU instant=%u",b.score_id);
}
static float chime;
#include "ring25.h"
static void emit(U *p,unsigned index){
    U *equip=ptr(p,0x13c4);
    unsigned color=half(equip,0x356+index*2);
    if(!color||color>8)return;
    const Song *song=append(&score,color);
    LOG("note=%u color=%u queue=%x ready=%u",index+1,score.notes&15,score.notes,acoustic_ready(&score));
    equipped(p,index);
    if((score.notes&15)==SAKURA)local_fx(p,145,1,0);
    brass(p,score.notes&15,song!=0);
    if(song)chime=22;
    perform(p,song);
}
static void special(U *p){
    if(move==ENCORE){
        const Song *song=release_event(&score,ENCORE_EVENT);
        LOG("encore matched=%u remaining=%x",song!=0,score.notes);
        if(!song){notice=78;voice(p,3,(W)val(p,0x500));}
        if(song){voice(p,6,(W)val(p,0x500));brass(p,1,true);}
        perform(p,song);
    }else if(move==SONIC){
        /* GU high-frequency event. Sharpness field uses GU units. */
        W before=word(p,0x2774);
        bool sonic_applied=native_song(p,58);
        wave_token=0;
        W issued=wave(p);
        LOG("sonic blast mv=300 issued=%u",issued);
        voice(p,0,(W)val(p,0x500));
        if(sonic_applied){
            sharp(p,-10);
            LOG("sonic GU=58 sharp=%u->%u charge=%u notes=%x",before,word(p,0x2774),score.hits,score.notes);
        }
    }else if(move==ACOUSTIC){
        const Song *song=release_event(&score,ACOUSTIC_EVENT);
        if(song){
            bool cue=native_song(p,58);
            wave_token=0;wave_kind=song->effect;unsigned issued=wave(p);
            voice(p,1,(W)val(p,0x500));
            LOG("acoustic release=%s charge=%u notes=%x cue=%u wave=%u await collision",labels[song->effect],score.hits,score.notes,cue,issued);
            if(song->effect==FX_no_escape)LOG("no escape pending");
        }
    }
}

/* Four most recent notes, twenty contact ticks, and event readiness. */
static W display,inventory_colors;
static void snapshot(Score *s,bool active){
    W value=active?(0x80000000u|(s->notes&65535)|(s->hits<<16)|(acoustic_ready(s)?1u<<24:0)):0;
    if(active&&notice>0&&notice<=70)value|=1u<<25;
    if(active&&panel_active)value|=1u<<26;
    W colors=0;
    U *equip=active?ptr(owner,0x13c4):0;
    if(equip&&equip[0x4d4]==HH){
        for(W i=0;i<3;i++){
            W c=half(equip,0x356+i*2);
            if(c<1||c>8){colors=0;break;}
            colors|=c<<(4*i);
        }
    }
    __atomic_store_n(&inventory_colors,colors,__ATOMIC_RELAXED);
    __atomic_store_n(&display,value,__ATOMIC_RELEASE);
}
static void rect(float k,float x,float y,float w,float h,W color){
    Point a={k*x,k*y},b={k*(x+w),k*(y+h)};
    relink_rect(a,b,color,k*1.8f);
}
/* Pixel glyphs based on the player's 158 x 33 HUD reference. Use actual
   note colours. The black staff remains transparent between the rules. */
static void ink(float k,W x,W y,W w,W h,W rgba){
    Point a={(float)(W)(k*x+.5f),(float)(W)(k*y+.5f)};
    Point b={(float)(W)(k*(x+w)+.5f),(float)(W)(k*(y+h)+.5f)};
    if(b.x<=a.x)b.x=a.x+1;
    if(b.y<=a.y)b.y=a.y+1;
    relink_rect(a,b,rgba,0);
}
static void glyph(float k,W x,W y,const char *const *rows,W color){
    for(W j=0;rows[j];j++){
        const char *r=rows[j];
        for(W i=0;r[i];){
            W start=i;char v=r[i++];
            while(r[i]==v)i++;
            if(v!='.')ink(k,x+start,y+j,i-start,1,v=='#'?0xff000000:color);
        }
    }
}
    static const char *const note[]={
        ".....######",".....#oooo##",".....##oooo#####",".....##oooooooo#",
        "......#o##oooo##","......#o#######","......#o#","......#o#",
        "#######o##","##oooo#o##","#oo##o#oo#","#oo#oo#oo#","#oo####oo#",
        "##oooooo##","##########",0};
    static const W color[]={0,0xffffffff,0xffff70bf,0xff2020ff,0xffff722c,
        0xff00ff00,0xff00ffff,0xffffff00,0xff008cff,0xffcb92ff};

#include "card25.h"
static void staff(float k,W bits,W pad){
    static const char *const horn[]={
        "######","#o.#o#","#oo#o#","######",".#oo#.......####",
        ".#oo#......##.....#",".####......#...####",".#oo#......#..##",
        ".####",".#oo############",".#oo#oooooooooo#",".#oo#.ooooo##.oo#",
        ".#ooo#.ooo#.o#.oo##","###.oo#.o###oo#.oo#","#oo#ooo#.ooooo.#oo#",
        "#.o#oooo#.ooo.#ooo#",".##.ooooo#.o.#ooo##","..###.oooo###ooo##",
        "...#o#oo.##.ooo#","...#oo#.o#oo#oo#","..#######.o#######","........###",0};
    W x=113+pad,y=64;
    if(!(bits&(1u<<26)))x=312+pad; /* keep native HUD if the ABI is unrecognised */
    for(W i=0;i<3;i++)ink(k,x,y+2+i*8,128,2,0xff000000);
    glyph(k,x+6,y,horn,0xffffffff);
    W used=0;
    for(W i=0;i<4;i++){
        W c=(bits>>(12-4*i))&15;
        if(c&&c<=9){
            glyph(k,x+35+24*used,y+6*(used&1),note,color[c]);
            used++;
        }
    }
    W count=(bits>>16)&31;
    if(count){
        ink(k,x+6,y+24,121,4,0xd0000000);
        for(W i=0;i<count&&i<20;i++)
            ink(k,x+7+6*i,y+25,5,2,bits&(1u<<24)?0xff4c50ff:count==20?0xffffffff:0xff48cbff);
    }
}

static void draw_horn(float w,float h){
    W bits=__atomic_load_n(&display,__ATOMIC_ACQUIRE);
    if(!bits)return;
    float k=h/720;
    if(bits&(1u<<25)){
        float mid=w*.5f/k;
        rect(k,mid-42,249,84,23,0xffb79d76);
        rect(k,mid-41,250,82,21,0xf0121212);
        Point pos={mid*k-28.f,260.5f*k-7.f};
        relink_label(pos,0xffffffff,"旋律无效",14);
    }
    float width=w/k;
    W pad=(width>1280 && width<16384)?(W)((width-1280)*.5f+.5f):0;
    staff(k,bits,pad);
    scorecard(k,bits,pad,__atomic_load_n(&inventory_colors,__ATOMIC_RELAXED));
}

typedef struct { W motion,blend,start,yaw; const void *evt,*weapon; } Motion;
typedef struct {
    const char *name;
    H motion,row,mv,ko,delay,life,open,last;
} Clip;
/* GU presentation & timing candidates. Delays and life are in GU units.
   The 4 directional recital attacks use separate presentation for left/right. */
static const Clip clips[]={
    [IDLE]={"idle",0,0,0,0,0,0,0,0},
    [DRAW]={"draw",0,4,58,20,28,14,50,104},
    [RIGHT]={"right",0,4,58,20,28,14,46,104},
    [LEFT]={"left",0,2,58,20,50,12,64,104},
    [HILT]={"hilt",0,3,40,0,16,6,26,76},
    [SLAM]={"slam",0,5,40,8,24,6,142,216},
    [RAISE]={"raise",0,1,80,24,62,18,104,106},
    [THRUST]={"thrust",0,3,44,24,14,6,22,58},
    [KICK]={"kick",0,6,38,30,86,20,106,144},
    [RUN]={"run",0,0,0,0,0,0,0,0},
    [SPIN]={"spin",0,20,50,20,18,14,130,228},
    [BEGIN]={"begin",0,15,26,26,42,20,80,118},
    [PLAY1]={"play1",0,16,51,26,42,16,128,158},
    [PLAY2]={"play2",0,15,58,26,38,38,112,164},
    [PLAY3]={"play3",0,18,75,26,26,32,92,132},
    [END]={"end",0,14,169,30,26,16,46,86},
    [WAIT1]={"wait1",0,0,0,0,0,0,20,0},
    [WAIT2]={"wait2",0,0,0,0,0,0,20,0},
    [WAIT3]={"wait3",0,0,0,0,0,0,20,0},
    [ENCORE]={"encore",0,0,0,0,0,0,0,162},
    [SONIC]={"sonic",0,0,0,0,0,0,0,200},
    [ACOUSTIC]={"acoustic",0,0,0,0,0,0,0,180}
};
static const Clip reverse={"play1-reverse",0,14,51,26,24,30,108,120};
static const Clip second_spin={"spin2",0,21,50,20,10,14,0,0};
static const Clip second_slam={"slam2",0,6,70,30,18,24,0,0};
static W last_clock, pending, hilt;
static float edge_at;
static int edge_dir;
static float elapsed,wait_note,tap,run_budget;
static bool unsheathing,landed;
static bool cycle_locked,submitted,part2,released,moving,reverse_one;
static void change(U *p,H group,H sub){
    ((void(*)(U*,H,H,H))(game+0x2831e0))(p,group,sub,0);
}
/* Input is local to this HH. Wait up to three GU ticks for a second
 * edge or a short left flick. Do not publish a speculative first attack. */
static W first_key, key_rank;
static float key_age;
static int first_dir;
static H first_yaw;
static void clear_keys(void){first_key=key_rank=0;key_age=0;}
static W chord(U *p,W held,W press,int *dir,float dt,bool special){
    W edge=press&(X|A|R);
    if(press&(B|Y)){first_key=0;return 0;}
    if(press&SPECIAL){first_key=0;return special?SPECIAL:0;}
    if(first_key){
        key_age+=dt;
        if(*dir&&first_key==X){
            int angle=(int16_t)(((W(*)(U*))(game+0x27f5d0))(p)-first_yaw);
            if(angle>=0x2000&&angle<0x6000)first_dir=2;
            else if(!first_dir)first_dir=*dir;
        }
        if((edge|first_key)==(X|A) && (held&first_key)){
            *dir=first_dir?first_dir:*dir;first_key=0;return X|A;
        }
        if(key_age<3.f)return 0;
        W key=first_key;first_key=0;*dir=first_dir;return key;
    }
    if(!edge)return 0;
    if((held&(X|A))==(X|A))return X|A;
    first_key=(edge&R)?R:(edge&X)?X:A;
    first_dir=*dir;key_age=0;first_yaw=half(p,0x14a0);
    return 0;
}
static void reset(void){
    cycle_locked=false;
    clear_keys();
    cancel_drop();
    move=IDLE;pending=0;hilt=0;elapsed=0;tap=0;moving=false;
    stop_recital(&score);
    chime=0;notice=0;
}
static void cleanup(void *p,W why){
    if(p && p!=owner)return;
    cancel_drop();
    if(why==RETIRED || why==REPLACED || why==INELIGIBLE){
        reset();clear_impact();reset_targets();owner=0;quest=0;
        snapshot(&score,false);
    }
}
static int finish(U *p,bool evade){
    LOG("exit move=%u cursor=%u notes=%x charge=%u evade=%u",move,(W)elapsed,score.notes,score.hits,evade);
    if(move==RUN)val(p,0x14b0)=val(p,0x14b4)=1;
    reset();
    if(evade&&val(p,0x13e0)>=150)change(p,1,6);
    if(ours(p))((void(*)(U*,int,int,int,int))(game+0x2b6e94))(p,0,6,0,0);
    if(ours(p))change(p,1,0);
    LOG("recovered group=%x/%x",half(p,0x2506),half(p,0x250a));
    return 0;
}
static void plan(W prev,W next);
static int route(U *p,W next,bool reverse_dir){
    if(!next||next>ACOUSTIC)return -1;
    if((p[0x2515]&4)||((int(*)(U*))(game+0x2f1900))(p)||((int(*)(U*))(game+0x2a98ac))(p))
        return ours(p)?finish(p,false):-1;
    W prev=move,cur=half(p,0x250a);
    H requested=cur==0x8000?0x8001:0x8000;
    if(prev==RUN)val(p,0x14b0)=val(p,0x14b4)=1;
    change(p,0x10,requested);
    if(!ours(p)||half(p,0x250a)!=requested)return ours(p)?finish(p,false):-1;
    reverse_one=next==PLAY1&&reverse_dir;
    plan(prev,next);
    hilt=next==HILT?hilt+1:0;
    resume_frame=0;
    if(next==RUN){run_frame=0;run_budget=val(p,0x13e0);}
    cycle_locked=false;clear_keys();move=next;submitted=false;part2=false;released=false;pending=0;

    if(!reciting(next))stop_recital(&score);
    wait_note=(prev==HILT||prev==SLAM||prev==LEFT||prev==RIGHT||prev==DRAW||prev==THRUST)?36:80;
    LOG("route %u -> %s slot=%x at=%u stamina=%u",prev,reverse_one?reverse.name:clips[next].name,requested,(W)elapsed,(W)val(p,0x13e0));
    elapsed=0;
    return 0;
}
_Static_assert(sizeof(Motion)==24 && offsetof(Motion,start)==8 &&
               offsetof(Motion,evt)==16 && offsetof(Motion,weapon)==20,"HH request ABI");
/* Inputs from GU V4. MHFCN raw 0x193bb38 for lead/main pairs. */
static const H *turn;
static bool in_lead,played;
static W source_wait,area;
static W motion_of(W a){
    switch(a){
    case DRAW:case RIGHT:return CN_1401;
    case LEFT:return CN_1402;
    case HILT:return CN_1404;
    case SLAM:return CN_1403;
    case RAISE:case THRUST:return CN_1433;
    case KICK:return CN_1434;
    case RUN:return CN_1030;
    case SPIN:return CN_1442;
    case BEGIN:return CN_1412;
    case PLAY1:return reverse_one?CN_1410:CN_1409;
    case PLAY2:return CN_1408;
    case PLAY3:return CN_1411;
    case END:return CN_1413;
    case WAIT1:return CN_1405;
    case WAIT2:return CN_1406;
    case WAIT3:return CN_1407;
    case ENCORE:
        /* A failed encore retains the score. Dedicated native PSL tracks alone own these FX. */
        if(!lookup_song(score.notes,false))return source_wait==WAIT2?5085:source_wait==WAIT3?5086:5084;
        return source_wait==WAIT2?CN_1440:source_wait==WAIT3?CN_1441:CN_1439;
    case SONIC:return CN_1435;
    case ACOUSTIC:return CN_1445;
    default:return 0;
    }
}
static W intro(W id){
    switch(id){
    case 1417:return CN_1417;case 1418:return CN_1418;
    case 1419:return CN_1419;case 1420:return CN_1420;
    case 1421:return CN_1421;case 1422:return CN_1422;
    case 1423:return CN_1423;case 1424:return CN_1424;
    default:return 0;
    }
}
static void plan(W prev,W next){
    unsheathing=false;landed=false;turn=0;in_lead=false;played=false;source_wait=prev;
    if(reciting(prev)&&next>=PLAY1&&next<=PLAY3){
        W col=next==PLAY2?0:next==PLAY3?3:reverse_one?2:1;
        turn=turn_rows[4*(prev-WAIT1)+col];in_lead=turn[1]!=0;
        LOG("turn action=%u lead=%u main=%u start=%u attack=%u cue=%u",turn[0],turn[1],turn[2],turn[3],turn[4],turn[5]);
    }
}
static bool cn_submit(U *p,W motion,W blend,W start){
    if(!motion||!ours(p))return false;
    Motion request={motion,blend,start,0,0,0};
    ((void(*)(U*,Motion*))(game+0x2a8d10))(p,&request);
    if(!ours(p))return false;
    W actual=half(p,0x4b4);
    LOG("bank request=%u slot=%u actual=%x start=%u observed=%u end=%u",motion,motion-5000,actual,start,(W)val(p,0x500),(W)val(p,0x504));
    return actual==0x500+motion-5000&&val(p,0x504)>0;
}
static void cn_attack(U *p,const Clip *c,W motion){
    LOG("clip=%s request=%x actual=%x end=%u cursor=%u",c->name,motion,half(p,0x4b4),(W)val(p,0x504),(W)elapsed);
    if(c->row&&!publish(p,c->row,c->mv,c->ko,c->delay,c->life))
        LOG("rejected clip=%s busy=%u",c->name,p[0x3025]);
}
static void submit(U *p,const Clip *c){
    W motion=in_lead?intro(turn[1]):motion_of(move);
    W start=turn&&!in_lead?turn[3]:move==THRUST?92:0;
    if(!cn_submit(p,motion,move==THRUST?0:turn&&turn[1]&&!in_lead?0:4,start)){
        LOG("bank rejected %u",motion);finish(p,false);return;
    }
    if(!in_lead)cn_attack(p,c,motion);
}

static void draw(U *p){
    U *vt=ptr(p,0);
    ((void(*)(U*,int))ptr(vt,0x46c))(p,1);
    ((void(*)(U*,int,int,int))(game+0x282fd8))(p,0,1,0);
    ((void(*)(U*,int))(game+0x2a264c))(p,1);
}
static int direction(U *p){
    if((int16_t)half(p,0x1410)<50)return 0;
    W world=((W(*)(U*))(game+0x27f5d0))(p);
    int angle=(int16_t)(world-half(p,0x14a0));
    if(angle>=0x6000||angle< -0x6000)return 4;
    if(angle>=0x2000)return 2;
    if(angle< -0x2000)return 3;
    return 1;
}
/* GU FB08F1D2. A walking HH on this step enters 01/89, motion 53d.
 * Leave the movement, elevation and landing entirely to that action. */
static bool climb_ahead(U *p){
    typedef int (__attribute__((pcs("aapcs-vfp"))) *Probe)(U*,float*,W,float,float);
    if(word(game,0x2a8384)!=0xe92d4070u||word(game,0x2a83ac)!=0xebffff8au||
       word(game,0x2a83e8)!=0x1d850a00u||word(game,0x2a83f8)!=0xe8bd8070u||
       word(game,0x2831e0)!=0xe92d4800u||word(game,0x283204)!=0xe12fff1cu)return false;
    if(!((Probe)(game+0x2a8384))(p,NULL,0,60.f,120.f))return false;
    change(p,1,0x89);
    if(half(p,0x2506)!=1||half(p,0x250a)!=0x89)return !ours(p);
    reset();drop_state=STEP_UP;drop_clock=last_clock;
    LOG("climb begin state=1/89 frame=%u",run_frame);
    return true;
}
static int dash(U *p,W held,W press,int dir,float dt){
    if(!dir||val(p,0x13e0)<2)return finish(p,false);
    if(press&B)return finish(p,true);
    W runkey=chord(p,held,press,&dir,dt,true);
    if(runkey==SPECIAL)return route(p,acoustic_ready(&score)?ACOUSTIC:SONIC,false);
    if(runkey)return route(p,chain(RUN,0,runkey&X,runkey&A,runkey&R,true),false);
    ((void(*)(U*))(game+0x27f678))(p);
    if(!submitted){
        submitted=true;
        W start=resume_frame;resume_frame=0;
        if(start){
            W motion=motion_of(RUN);
            if(!cn_submit(p,motion,4,start)){
                LOG("bank rejected %u",motion);return finish(p,false);
            }
            cn_attack(p,&clips[RUN],motion);
        }else submit(p,&clips[RUN]);
        if(!ours(p))return 0;
        ((void(*)(U*,int,int,int))(game+0x282fd8))(p,0,0,0);
        ((void(*)(U*,W,W,W))(game+0x283238))(p,0,0x40,0x200);
        word(p,0x14a4)=14;
    }
    /* Carry the actual HH run cursor across a ledge, never a peer weapon's slot. */
    float frame=val(p,0x500);
    run_frame=frame>=1 && frame<val(p,0x504)-1 ? (W)frame:0;
    if((p[0x2749]&1)&&!(held&(A|X|R|B|Y|SPECIAL))&&!first_key&&climb_ahead(p))return 0;
    val(p,0x14b0)=val(p,0x14b4)=1.25f;
    typedef void (__attribute__((pcs("aapcs-vfp"))) *Spend)(U*,float,int);
    /* GU regenerates before the next V4 update. Offset that small recovery here,
       without changing the Lance stamina hook or another hunter. Treat a large
       credit as an external refill. Candidate drain is 5 HUD points per second. */
    float now=val(p,0x13e0);
    if(!(now>=0&&now<=10000))return finish(p,false);
    if(now<run_budget||now>run_budget+24)run_budget=now;
    if(val(p,0x2a10)>0){run_budget=now;return 0;}
    if(dt>0){
        elapsed+=dt;
        run_budget-=.5f*dt;
        if(run_budget<1)run_budget=1;
        ((Spend)(game+0x2a3e50))(p,run_budget-now,0);
    }
    if(run_budget<=1)return finish(p,false);
    return 0;
}
static int play(U *p,W held,W press,int dir,float dt){
    pulse(p,dt);
    if(move==RUN)return dash(p,held,press,dir,dt);
    const Clip *c=reverse_one?&reverse:clips+move;
    if(!submitted){
        submitted=true;
        if(move==DRAW){
            draw(p);
            unsheathing=cn_submit(p,CN_1006,3,0);
            if(unsheathing){voice(p,15,0);return 0;}
            if(!ours(p))return 0;
        }
        submit(p,c);
        if(!ours(p))return 0;
    }else elapsed+=dt;
    if(unsheathing){
        if(press&SPECIAL){pending=acoustic_ready(&score)?ACOUSTIC:SONIC;key_rank=4;}
        if((press&X)&&!key_rank&&elapsed>=5){pending=LEFT;key_rank=1;}
        if(val(p,0x500)+dt<val(p,0x504)&&!(p[0x4b6]&4))return 0;
        LOG("unsheathe done cursor=%u",(W)val(p,0x500));
        unsheathing=false;elapsed=0;submit(p,c);
        if(!ours(p))return 0;
    }
    if(in_lead){
        if(val(p,0x500)+dt<val(p,0x504)&&!(p[0x4b6]&4))return 0;
        LOG("lead done action=%u cursor=%u",turn[0],(W)val(p,0x500));
        in_lead=false;elapsed=0;submit(p,c);
        if(!ours(p))return 0;
    }
    float cursor=val(p,0x500);
    if(!(cursor>=0&&cursor<4096))return finish(p,false);
    if(notice>0&&dt>0)notice-=dt;
    if(chime>0&&dt>0){
        chime-=dt;
        if(chime<=0){voice(p,6,(W)cursor);chime=0;}
    }
    if(reciting(move)){
        if(press&B)return finish(p,true);
        if(held&SPECIAL){if(dt>0)hold_special(&score,dt>=1?(W)dt:1);}
        else if(score.hold&&short_release(&score))return route(p,ENCORE,false);
        if(elapsed>=wait_note){
            emit(p,move-WAIT1);
            wait_note+=120;
        }
        /* Give separately delivered edges two GU ticks to form a chord. */
        if(held&SPECIAL)pending=0;
        if(elapsed>=17 && !(held&SPECIAL) && (press&(X|A|R))){
            if(!pending){edge_at=elapsed;edge_dir=dir;}
            pending|=held&(X|A|R);
        }
        if(pending && elapsed-edge_at>=3){
            held=pending;pending=0;dir=edge_dir;
            W next=chain(move,0,held&X,held&A,held&R,dir!=0);
            LOG("perform dir=%d next=%u",dir,next);
            return route(p,next,dir==3);
        }
        /* All three supplied holds loop in LMT. */
        return 0;
    }
    if(move==SONIC||move==ACOUSTIC||move==ENCORE){
        if(!released&&cursor>=(move==SONIC?91:move==ENCORE?75:42)){released=true;special(p);}
        if(cursor+dt>=val(p,0x504)||(p[0x4b6]&4))return finish(p,false);
        return 0;
    }
    /* Enter the thrust without restarting the raise. Keep GU's physical cursor.
       Further cycles use 1433's own loop point. Never replay its first attack. */
    if(move==RAISE&&cursor>=92){
        move=THRUST;c=clips+THRUST;elapsed=cursor-92;played=false;
        LOG("route %u -> thrust slot=%x at=%u stamina=%u",RAISE,half(p,0x250a),(W)cursor,(W)val(p,0x13e0));
        cn_attack(p,c,motion_of(move));
    }
    W cue=turn?turn[5]:(c->delay>8?c->delay-8:4);
    if(move==BEGIN)cue=18;
    if(move==SLAM)cue=8;
    if(move==RIGHT||move==DRAW)cue=12;
    /* 1433 attacks at 106. Audio is on the physical clip clock. */
    if(move==THRUST)cue=98;
    if(c->row&&!played&&cursor>=cue){
        played=true;
        W sound=move==LEFT?8:move==DRAW||move==RIGHT?9:move==HILT?10:
            move==RAISE?11:move==THRUST?12:move==SLAM?13:move==SPIN?17:
            move==KICK?7:16;
        voice(p,sound,cue);
    }
    if(move==BEGIN&&cursor>=33&&!landed){landed=true;voice(p,4,(W)cursor);}
    if((move==SLAM||move==SPIN)&&!part2&&cursor>=(move==SLAM?84:78)){
        part2=true;cn_attack(p,move==SLAM?&second_slam:&second_spin,motion_of(move));
        voice(p,move==SLAM?13:17,(W)cursor);
    }
    if(move==SLAM&&part2&&!landed&&cursor>=102){
        landed=true;voice(p,14,(W)cursor);
    }
    if((turn?(cursor>=turn[6]&&cursor<turn[7]):elapsed>=c->open)&&(press&B))return finish(p,true);
    if(move==BEGIN&&cursor<12&&(press&SPECIAL)&&(word(p,0x13fc)&(R|A))==(R|A))
        return route(p,acoustic_ready(&score)?ACOUSTIC:SONIC,false);
    if(move>=BEGIN&&move<=PLAY3){
        if(cursor+dt>=val(p,0x504)||(p[0x4b6]&4))return route(p,move==BEGIN?WAIT1:WAIT1+(move-PLAY1),false);
        return 0;
    }
    bool swing=move==DRAW||move==LEFT||move==RIGHT;
    bool stab=move==RAISE||move==THRUST;
    /* Preserve a single intent, not a queue of stale mashes. Special beats
       a partially collected R/A even when the two buttons arrive separately. */
    if((press&SPECIAL)&&move!=END&&move!=KICK){
        clear_keys();key_rank=4;pending=acoustic_ready(&score)?ACOUSTIC:SONIC;
    }
    if(stab){
        if(key_rank<4){
            if(press&R){pending=WAIT2;key_rank=2;}
            if(pending!=WAIT2&&cursor>=12&&(press&(X|A))&&(held&(X|A))==(X|A)&&!cycle_locked)
                pending=THRUST;
        }
        if(move==RAISE||cursor<114)return 0;
        if(!cycle_locked){
            if(pending&&pending!=THRUST)return route(p,pending,false);
            cycle_locked=pending==THRUST||(held&(X|A))==(X|A);
            LOG("1433 branch cursor=%u repeat=%u held=%x",(W)cursor,cycle_locked,held);
            if(!cycle_locked)return route(p,KICK,false);
            pending=0;
        }
        if(cursor+dt>=150||(p[0x4b6]&4))
            return route(p,pending?pending:THRUST,false);
        return 0;
    }
    float lead=c->open>36?34:16;
    if(move!=END && (elapsed+lead>=c->open||first_key||(swing&&elapsed>=5&&(press&X)))){
        W key=chord(p,held,press,&dir,dt,false);
        if(key){
            W next=chain(move,hilt,key&X,key&A,key&R,dir!=0);
            W rank=(key==(X|A))?3:key==R?2:1;
            if(next && rank>key_rank){
                pending=next>=PLAY1&&next<=PLAY3?WAIT1+(next-PLAY1):next;
                key_rank=rank;
            }
        }
    }
    bool end=(swing?cursor:elapsed)>=c->last||(p[0x4b6]&4);
    bool cross=swing&&(pending==LEFT||pending==RIGHT);
    if(pending && elapsed>=c->open && (!cross||cursor>=88||end)){
        if(cross)LOG("swing continue cursor=%u",(W)cursor);
        return route(p,pending,false);
    }
    if(end)return finish(p,false);
    return 0;
}
static void renew(U *q,U *p,W id){
    ring_key=0;clear_impact();note_random=0;area=p[0x1054];owner=p;quest=q;questid=id;last_clock=word(q,28);reset();
    for(W i=0;i<sizeof(score);i++)((volatile U*)&score)[i]=0;
    U *e=ptr(p,0x13c4);
    LOG("active id=%u weapon=%u vt=%x colors=%u/%u/%u",id,e[0x4d4],word(p,0)-(W)game,half(e,0x356),half(e,0x358),half(e,0x35a));
}
static int update(void *actor,const void *input){
    U *p=actor;
    (void)input;
    U *q=ptr(game,0x188ad90);
    if(!p||!q||q[80]!=2||!ptr(q,164)||local()!=p||!ptr(p,0x13c4)||
       ptr(p,0)!=game+0x174fb80||ptr(p,0x13c4)[0x4d4]!=HH||(int16_t)half(p,0x13d6)<=0)return -1;
    if(water_state(p,q)){cancel_drop();return -1;}
    W id=word(ptr(q,164),8),now=word(q,28);
    if(owner!=p||q!=quest||id!=questid||now>last_clock){
        bool ok=motion_entry();
        LOG("quest id=%u motion=%u entry=%x submit=%x",id,ok,word(game,0x2a8d10),word(game,0x2a8d14));
        if(!ok)return -1;
        renew(q,p,id);
        horn_audio(p,0,0,true);
    }
    age_score(&score,last_clock-now);last_clock=now;
    W press=word(p,0x1404),held=word(p,0x13fc),group=half(p,0x2506),sub=half(p,0x250a);
    float dt=val(p,0x1c);
    if(!(dt>=0&&dt<=8))dt=1;
    int dir=direction(p);
    if(menu_active()){
        cancel_drop();
        clear_keys();pending=0;tap=0;moving=false;
        if(!ours(p))return -1;
        press=0;held=0;dir=0;stop_recital(&score);
    }
    bool drawn=p[0x2749]&1;
    /* GU special attack is 0x2000 with this control type. Keep the sheathed kick. */
    held&=~SPECIAL;press&=~SPECIAL;
    if(drawn&&(held&0x2000)){
        held=(held&~(0x2000|R|A|X))|SPECIAL;
        if(press&0x2000)press|=SPECIAL;
        press&=~(0x2000|R|A|X);
    }else if(drawn&&(held&(R|A|X|B|Y))==(R|A)){
        held=(held&~(R|A))|SPECIAL;
        if(press&(R|A))press=(press&~(R|A))|SPECIAL;
    }
    if(press)LOG("input press=%x held=%x dir=%d state=%x/%x time=%u",press,held,dir,group,sub,(W)elapsed);
    if(group==1&&sub==6&&p[5]<2)LOG("roll phase=%u drawn=%u stamina=%u notes=%x",p[5],drawn,(W)val(p,0x13e0),score.notes);
    if(press)LOG("drawn=%u phase=%u",drawn,p[5]);
    if(area!=p[0x1054]){clear_impact();area=p[0x1054];if(ours(p))return finish(p,false);reset();}
    bool collecting=ours(p)&&!move&&first_key;
    if(ours(p)&&!collecting)return move?play(p,held,press,dir,dt):finish(p,false);
    /* 04/01 is HH's natural drop, 04/0e the running jump. Do not take
       control of either or force a transition out of GU's 04/03 landing. */
    bool falling=group==4 && (sub==1||sub==0xe);
    bool landing=group==4 && sub==3;
    bool free_ground=(group==1||group==2)&&sub==0;
    bool keep=drawn&&dir&&val(p,0x13e0)>2&&!((held|press)&(A|X|R|B|Y|SPECIAL));
    if(move==RUN && submitted && falling && keep){
        reset();drop_state=DROP_AIR;drop_clock=now;
        LOG("ledge begin state=%x/%x frame=%u",group,sub,run_frame);
        return -1;
    }
    if(drop_state){
        if(keep && drop_clock>=now && drop_clock-now<240){
            if(falling&&drop_state==DROP_AIR)return -1;
            if(landing&&drop_state!=STEP_UP){drop_state=DROP_LAND;return -1;}
            bool up=drop_state==STEP_UP;
            if(up&&group==1&&sub==0x89)return -1;
            bool top=free_ground||(group==2&&sub==0x1e);
            if((free_ground&&drop_state==DROP_LAND)||(up&&top)){
                W start=run_frame;
                cancel_drop();tap=0;moving=true;
                int rc=route(p,RUN,false);
                if(move==RUN&&ours(p)){
                    resume_frame=start;
                    if(up)LOG("climb resume state=%x/%x frame=%u",group,sub,start);
                    else LOG("ledge resume state=%x/%x frame=%u",group,sub,start);
                }
                return rc;
            }
        }
        if(drop_state==STEP_UP)LOG("climb cancel state=%x/%x dir=%d",group,sub,dir);
        else LOG("ledge cancel state=%x/%x dir=%d",group,sub,dir);
        cancel_drop();tap=0;moving=dir!=0;
    }
    if(move){LOG("interrupted move=%u",move);reset();}
    if(!drawn&&score.notes){sheathe(&score);LOG("sheathe charge=%u",score.hits);}
    /* GU's draw-side special attack may already have claimed 10/2.
       Claim only its first callback with the actual special key down. */
    bool special_entry=sub==2&&p[5]==0&&(word(p,0x1404)&0x2000)&&(press&SPECIAL);
    bool native_r=group==0x10&&drawn&&(special_entry||sub==6||sub==9||sub==11||sub==12||sub==22);
    /* GU 02/01 walk and 02/04 turn are sheathed movement. Never intercept evades or airborne entries. */
    bool walking_draw=!drawn&&group==2&&(sub==1||sub==4)&&(press&X)&&!(held&(R|A|B|Y));
    if(!collecting&&!free_ground&&!native_r&&!walking_draw){clear_keys();return -1;}
    if(!drawn){
        clear_keys();
        if((press&X)&&!(held&R))return route(p,DRAW,false);
        return -1;
    }
    if(press&(B|Y)){clear_keys();return collecting?finish(p,(press&B)!=0):-1;}
    /* A change to the reserved slot can call this function a second time
       with the same input edge. Do not spend the first tick twice. */
    if(collecting&&(press&(X|A|R|SPECIAL))==first_key)return 0;
    if(native_r&&!first_key&&!(press&(R|SPECIAL)))return -1;
    W key=chord(p,held,press,&dir,dt,true);
    if(key==SPECIAL)return route(p,acoustic_ready(&score)?ACOUSTIC:SONIC,false);
    if(key){
        W next=chain(IDLE,0,key&X,key&A,key&R,dir!=0);
        if(next==RIGHT&&dir==2)next=LEFT;
        return route(p,next,false);
    }
    if(first_key){
        if(!collecting){
            if((p[0x2515]&4)||((int(*)(U*))(game+0x2f1900))(p)||((int(*)(U*))(game+0x2a98ac))(p)){
                clear_keys();return -1;
            }
            change(p,0x10,0x8000);
            if(!ours(p)){clear_keys();return -1;}
        }
        return 0;
    }
    tap-=dt;
    if(dir&&!moving){
        moving=true;
        if(tap>0&&val(p,0x13e0)>2){tap=0;return route(p,RUN,false);}
        tap=24;
    }
    if(!dir)moving=false;
    return -1;
}
/* Observe also when the SDK has already delegated all style callbacks.
 * Retire only land-owned data, never write an actor's group, bank or gear. */
static void watch_water(void){
    static U *tested;
    U *q=ptr(game,0x188ad90);
    bool alive=q&&q[80]==2&&ptr(q,164);
    if(!alive){tested=0;water_running=false;}
    else if(tested!=q){
        tested=q;water_running=water_core();
        LOG("water V1 active=%u quest=%u",water_running,word(ptr(q,164),8));
    }
    U *p=alive?local():0;
    if(!water_state(p,q)){
        if(water_player){
            LOG("water leave id=%u",alive?word(ptr(q,164),8):0);
            water_player=0;water_quest=0;water_last=0;
        }
        return;
    }
    if(water_player!=p||water_quest!=q){
        if(owner==p){
            if(move==RUN&&val(p,0x14b0)==1.25f&&val(p,0x14b4)==1.25f)
                val(p,0x14b0)=val(p,0x14b4)=1.0f;
            reset();clear_impact();reset_targets();owner=0;quest=0;
        }
        water_player=p;water_quest=q;water_last=0;
        LOG("water handoff id=%u weapon=12 area=%u",word(ptr(q,164),8),p[0x1054]);
    }
    W m=half(p,0x4b4);
    if(m!=water_last){
        water_last=m;
        LOG("water motion=%x group=%x/%x drawn=%u",m,half(p,0x2506),half(p,0x250a),p[0x2749]&1);
    }
}
static void horn_frame(void){
    if(!style_bound)return;
    watch_water();
    if(owner&&(owner!=local()||ptr(game,0x188ad90)!=quest||quest[80]!=2||(int16_t)half(owner,0x13d6)<=0))owner=0;
    snapshot(&score,owner!=0);
}

const RelinkStyle HORN = {
    HH, 0x4e524f48, 3, style_info, update, cleanup, map,
    prepare, activate, horn_frame, draw_horn
};
