#include "relink.h"
#include "../registry.h"
#include "../logic.h"
#include "../skills.h"
#include "jungle_ids.h"
#include "dispatch.h"
int hammer_hit(void*,uint8_t*,unsigned,unsigned,unsigned,unsigned);
typedef int (*Block)(void*);
typedef void (*Change)(void*,uint16_t,uint16_t,uint16_t);
typedef void (*Submit)(void*,const Motion*);
typedef void (*State)(void*,unsigned);
typedef void (*Prep)(void*,unsigned,unsigned,unsigned);
typedef void (*End)(void*,unsigned,unsigned,unsigned,unsigned);
typedef void (*Face)(void*);
typedef void (__attribute__((pcs("aapcs-vfp"))) *Spend)(void*,float);
typedef bool (*Skill)(void*,unsigned);
typedef struct {
    uint8_t *p;
    Move m;
    float elapsed,units,buf;
    unsigned next,turns,span,level,pending,motion,slot;
    unsigned clip,seen,area;
    float previous,fxAge[13];
    unsigned fxMask;
    float ground[2][3],nextGlow,spinClock;
    bool release,just,tag,linked_side,tail,stopped,end_pending,recharge;
} Session;
static Session s;
static Tap tapstate;
static uint8_t *last;
static bool owned(uint8_t *p){
    return p && W(p,0x2506)==16 && (unsigned)(W(p,0x250a)-0x8000)<2;
}
#include "voice.h"
#include "native4024.h"
static bool supported(void){
    return U(mainbase,0x2a25a8)==0xe302274a && U(mainbase,0x2a25f0)==0xe302274a &&
        U(mainbase,0x2a5ce4)==0xe92d4830 && U(mainbase,0x2a5ce8)==0xed2d8b06 &&
        U(mainbase,0x27f678)==0xe92d4010 && U(mainbase,0x2f1900)==0xe3021898 &&
        U(mainbase,0x2a98ac)==0xe92d4800 && U(mainbase,0x282fd8)==0xe92d48f0 &&
        U(mainbase,0x283238)==0xe3021510 && U(mainbase,0x1176c6c)==0xe12fff1e;
}
static void clear_tag(uint8_t *p){
    if(s.tag && s.p==p && (p[0x2749]&2))((State)(mainbase+0x2a25f0))(p,1);
    s.tag=false;
}
static void reset(void *p,unsigned reason){
    if(reason==RETIRED){
        if(last==p){last=NULL;tapstate=(Tap){0};}
        if(s.p==p)s=(Session){0};
    }else if(p && p==s.p && !owned(p)){
        clear_tag(p);
        s=(Session){0};
    }
}
static unsigned span(uint8_t *p){
    Skill has=(Skill)(mainbase+0x2864c4);
    if(has(p,0x98)||has(p,0x10a)||has(p,0x11c)||has(p,0x125))return 24;
    if(has(p,0x99))return 36;
    return 30;
}
static void submit_clip(uint8_t *p,unsigned id){
    const Clip *c=&bank[id];
    unsigned motion=c->motion,start=c->start;
    int blend=4;
    if(s.m==vertical2 && id==M1412)blend=10;
    if(s.m==vertical2 && id==M1402){start=61;blend=2;}
    if(s.m==vertical3 && id==M1413)blend=0;
    if(s.m==vertical3 && id==M1411){start=30;blend=1;}
    s.clip=id;s.previous=(float)start-1;s.seen=0;s.end_pending=false;
    STYLE_TRACE("[Hammer] request %s slot=%u start=%u offset=%u",names[s.m],motion-5000,start,(unsigned)c->offset);
    Motion row={motion,blend,(int)start,0,0,0};
    ((Submit)(mainbase+0x2a8d10))(p,&row);
    s.motion=motion;
}
static bool playback(uint8_t *p){
    const Clip *c=&bank[s.clip];
    unsigned raw=W(p,0x4b4),lastframe=(unsigned)F(p,0x504);
    float now=F(p,0x500);
    if(raw!=(unsigned)(0x500+c->motion-5000)||!(now>=0 && now<=4096)||
       (lastframe!=c->frames&&lastframe+1!=c->frames)){
        if(++s.seen<=3)return false;
        relink_warning("[Hammer] mismatch");
        return false;
    }
    if(now>=c->start+1 && s.seen!=100){
        STYLE_TRACE("[Hammer] playback %s slot=%u raw=%x current=%u last=%u expected=%u",names[s.m],
          (unsigned)c->motion-5000,raw,(unsigned)now,lastframe,(unsigned)c->frames);
        s.seen=100;
    }
    fx_tick(p,s.previous,now);
    if(now<s.previous){
        if(s.m==spin){s.next=0;s.previous=37;STYLE_TRACE("[Hammer] loop 1440 rank=%u",s.turns);}
        else if(spends(s.m))s.previous=-1;
    }
    for(unsigned i=0;!s.tail && !(s.m==vertical3 && s.clip==M1411) && i<3;i++)
        if(c->cue[i][1] && crossed(s.previous,now,c->cue[i][0]))cue(p,c->cue[i][1],c->cue[i][0]);
    s.previous=now;
    return true;
}
static int finish(uint8_t *p,const char *why){
    STYLE_TRACE("[Hammer] end %s %s t=%u sta=%d flags=%x",names[s.m],why,(unsigned)s.elapsed,(int)F(p,0x13e0),p[0x2749]);
    clear_tag(p);

    s=(Session){0};
    if(owned(p))((End)(mainbase+0x2b6e94))(p,0,6,0,0);
    if(owned(p))((Change)(mainbase+0x2831e0))(p,1,0,0);
    return 0;
}
static int begin(uint8_t *p,Move m,bool just){
    bool prior=owned(p);
    if(!prior && ((p[0x2515]&4)||((Block)(mainbase+0x2f1900))(p)||((Block)(mainbase+0x2a98ac))(p)))return -1;
    Move old=s.m;
    unsigned last_clip=s.clip;

    STYLE_TRACE("[Hammer] transition %u to %u group=%x sub=%x",(unsigned)old,(unsigned)m,W(p,0x2506),W(p,0x250a));
    unsigned slot=prior&&W(p,0x250a)==0x8000?0x8001:0x8000;
    if(prior)clear_tag(p);
    ((Change)(mainbase+0x2831e0))(p,16,(uint16_t)slot,0);
    if(!owned(p)||W(p,0x250a)!=slot){
        relink_warning("[Hammer] rejected");
        return prior?finish(p,"reject"):-1;
    }
    s=(Session){0};
    s.p=p;s.m=m;s.slot=slot;s.area=p[0x1054];s.just=just;
    s.clip=route_clip(m,old,(int16_t)W(p,0x1410)>=50);
    if(m==vertical3)s.clip=M1413;
    if(m==flurry_first)s.clip=M1414;
    if(m==flurry_loop)s.clip=chain_clip(last_clip);
    s.span=(m==charge||m==sprint)?span(p):30;
    s.linked_side=m==side&&(old==charge1||old==charge_up);
    STYLE_TRACE("[Hammer] begin %s slot=%x span=%u justWindow=%u sta=%d",names[m],slot,s.span,(unsigned)just,(int)F(p,0x13e0));
    return 0;
}
static void hit(uint8_t *p,unsigned n){
    Hit h=values[s.m][n];
    unsigned just=s.m==spin?0:s.just;
    if(s.m==spin&&s.turns>=2)STYLE_TRACE("[Hammer] 42 community candidate, general gate disabled");
    if(HAMMER_LAB){
        unsigned plus=charge_mv(h,2);
        STYLE_TRACE("[Hammer] LAB only power+2 %u -> %u quick=%u",h.mv,plus,just);
        h.mv=quick_raw(plus,just,4);
    }
    /* Default has no artificial equipment. LAB applies MV as a separate,
       explicitly approximate comparison, not a GU skill or true raw hook. */
    unsigned row=hit_row[s.m][n];
    if(!row){relink_warning("[Hammer] invalid row");return;}
    if(hammer_hit(p,mainbase,h.mv,h.ko,row==3||row==9?10:8,row)!=1)
        relink_warning("[Hammer] failed to publish attack");
}
#include "water.h"
#include "traverse.h"
static float drawTap;
static int tick(void *obj,const void *input){
    uint8_t *p=obj;
    if(!hunter(p)){
        crossing=(Crossing){0};drawTap=0;
        if(p && p==s.p){s=(Session){0};tapstate=(Tap){0};}
        return -1;
    }
    if(water_query)switch_water(water_handoff(p));
    if(delegated)return -1;
    /* Registration can precede TK2. Validate again on the active quest path,
       and always submit through the public GU handler. */
    unsigned route=hammer_motion_route((uintptr_t)mainbase);
    if(p!=last){
        last=p;
        crossing=(Crossing){0};drawTap=0;
        s=(Session){0};
        tapstate=(Tap){0};
        STYLE_TRACE("[Hammer] hunter weapon=2 vt=%x supported=%u",U(p,0)-(uintptr_t)mainbase,(unsigned)supported());
        if(!route)relink_warning("[Hammer] unsupported quest motion route");
    }
    if(!supported())return -1;
    bool drawn=p[0x2749]&1;
    bool custom=owned(p);
    if(!route){
        crossing=(Crossing){0};drawTap=0;
        tapstate=(Tap){0};
        if(custom && s.p==p && s.m && s.slot==W(p,0x250a))return finish(p,"motion-peer-changed");
        if(s.p==p)reset(p,0);
        return -1;
    }
    if(!custom&&s.p){
        STYLE_TRACE("[Hammer] interrupted %s",names[s.m]);
        reset(p,0);
    }

    float dt=F(p,0x1c);
    if(!(dt>0&&dt<=8))dt=0;
    unsigned held=U(p,0x13fc),press=U(p,0x1404);
    bool dir=(int16_t)W(p,0x1410)>=50;
    if(!drawn){crossing=(Crossing){0};drawTap=0;tapstate=(Tap){0};return custom?finish(p,"sheathed"):-1;}
    bool dash=input&&tap(&tapstate,(int16_t)W(input,0x22),W(input,0x20),dt);
    if(dash)STYLE_TRACE("[Hammer] double tap dir=%u mag=%u",dir,W(input,0x22));
    bool has=F(p,0x13e0)>0;
    unsigned group=W(p,0x2506),sub=W(p,0x250a);
    bool ground=(group==1||group==2)&&sub==0;
    if(crossing.player){
        bool same=p==crossing.player&&p[0x1054]==crossing.area&&(crossing.remaining-=dt)>0;
        bool travel=(group==4&&(sub==14||sub==1||sub==3))||(group==1&&sub==0x89)||
                    (group==2&&sub==0x1e);
        if(!dir||!has||(held&(X|A|B|R|0x10)))crossing.resume=false;
        if(!same||!travel){
            bool resume=same&&ground&&crossing.resume;
            crossing=(Crossing){0};
            if(same&&ground&&dir&&has&&(held&R)&&!(held&(X|A|B|0x10)))return begin(p,charge,false);
            if(resume)return begin(p,run,false);
        }
    }
    if(group!=16||sub!=6||!dir||!has||(held&(A|B|R))||(press&X))drawTap=0;
    else if(dash)drawTap=22;
    else if(drawTap>0)drawTap-=dt;
    if(!custom){
        /* GU commits 10/1d after a roll, often well after the R edge.
           Respect its recovery window and take only the committed charge. */
        if(group==16&&(sub==7||sub==0x1d)&&(held&R)&&has&&!(p[0x2749]&2))
            return begin(p,dir?charge:spin,false);
        if(drawTap>0&&F(p,0x500)>=event_plan[draw].gate){
            drawTap=0;
            return begin(p,run,false);
        }
        if(!ground)return -1;
        if(dash&&has&&dir)return begin(p,run,false);
        if((press&R)&&has)return begin(p,dir?charge:spin,false);
        if(((press&X)&&(held&A))||((press&A)&&(held&X)))return begin(p,draw,false);
        if(press&X)return begin(p,vertical1,false);
        if(press&A)return begin(p,side,false);
        return -1;
    }
    if(p!=s.p||s.slot!=W(p,0x250a)||!s.m)return finish(p,"stale");
    if(p[0x1054]!=s.area)return finish(p,"area");
    Move m=s.m;
    const Plan *a=&event_plan[m];
    if(repeat_source(m)||(m==spin&&s.release)||m==one_hand||m==side||m==draw||
       m==swing||m==vertical1||m==vertical2||m==vertical3)
        s.recharge=repeat_input(s.recharge,press,held);
    bool first_tick=!s.motion;
    if(first_tick){
        submit_clip(p,s.clip);
        if(m==run||m==sprint||m==charge){
            ((Prep)(mainbase+0x282fd8))(p,0,0,0);
            ((Prep)(mainbase+0x283238))(p,0,0x40,0x200);
            U(p,0x14a4)=14;
        }
    }else{
        if(!playback(p)){
            if(s.seen>3)return finish(p,"wrong-bank");
            return 0;
        }
        if(!dt)return 0;
        if(spends(m))s.elapsed+=dt;
        else s.elapsed=F(p,0x500);
    }
    if(spends(m)){
        if(s.stopped){
            if(!(held&R)||press&B)return finish(p,"direction-lost");
            if(press&X)return begin(p,vertical1,false);
            if(press&A)return begin(p,side,false);
            if(dash&&dir&&has)return begin(p,run,false);
            return 0;
        }
        if(m==run&&!dir)return finish(p,"direction-lost");
        if(press&B)return finish(p,"cancel-B");
        if(!(p[0x2749]&2)){
            ((State)(mainbase+0x2a25a8))(p,1);
            s.tag=true;
        }
        if(dir)((Face)(mainbase+0x27f678))(p);
        unsigned id=route_clip(m,idle,dir);
        if(s.clip!=id || ((p[0x4b6]&4)&&bank[id].loop<0))submit_clip(p,id);
        F(p,0x14b0)=F(p,0x14b4)=1.0f;
        if(m==run){
            if(!has)return finish(p,"exhausted");
            if(traverse(p))return 0;
            if(s.elapsed>=30){
                if(held&R)return begin(p,sprint,false);
                if(press&X)return begin(p,vertical1,false);
            }
        }else{
            s.units=charge_clock(m,s.elapsed);
            Level l=rank_at((unsigned)s.units,s.span);

            unsigned key=l.over?6:l.rank;
            if(s.level!=key){
                s.level=key;s.nextGlow=0;
                if(!l.over && l.rank>=4)cue(p,l.rank==4?2:5,(unsigned)s.units);
                STYLE_TRACE("[Hammer] level %s rank=%u over=%u units=%u t=%u sta=%d flags=%x",names[m],l.rank,(unsigned)l.over,(unsigned)s.units,(unsigned)s.elapsed,(int)F(p,0x13e0),p[0x2749]);
            }
            if(s.elapsed>=s.nextGlow){
                charge_light(p,key);
                s.nextGlow=s.elapsed+9.f;
            }
            if(has)((Spend)(mainbase+0x2a5ce4))(p,-1.f);
            bool empty=F(p,0x13e0)<=0;
            Move next=exit_charge(l,m==sprint,dir,false,empty,!(held&R));
            if(next==idle){
                if(m==sprint&&(held&R)){
                    clear_tag(p);

                    s.stopped=true;
                    STYLE_TRACE("[Hammer] stopped sprint wait-R-up sta=%d",(int)F(p,0x13e0));
                    submit_clip(p,M1001);
                    return 0;
                }
                return finish(p,"direction-lost");
            }
            if(!empty&&m==charge&&(press&A))return begin(p,charge_up,l.just);
            if(next!=m){
                STYLE_TRACE("[Hammer] release %s -> %s units=%u direction=%u over=%u exhausted=%u refMove=%u",names[m],names[next],(unsigned)s.units,(unsigned)dir,(unsigned)l.over,empty,frontier_id(l,m==sprint,dir));
                return begin(p,next,l.just);
            }
        }
        if(m==run)((Spend)(mainbase+0x2a5ce4))(p,-.5f);
        return 0;
    }
    if(m==spin){
        if(dash&&dir&&has)return begin(p,run,false);
        if(press&B)return finish(p,"cancel-B");
        if(s.elapsed>=20 && !(held&R))s.release=true;
        if(s.elapsed>=54&&s.next==0){hit(p,0);s.next=1;}
        if(s.elapsed>=60&&s.next==1){
            if(s.turns<3)s.turns++;
            s.next=2;
            STYLE_TRACE("[Hammer] spin rank=%u sta=%d",s.turns,(int)F(p,0x13e0));
        }
        s.spinClock+=dt;
        unsigned glowRank=s.turns==0?1:s.turns==1?2:s.turns==2?4:5;
        if(s.level!=glowRank){s.level=glowRank;s.nextGlow=0;}
        if(!s.release&&s.spinClock>=s.nextGlow){
            charge_light(p,glowRank);
            s.nextGlow=s.spinClock+9.f;
        }

        if(s.elapsed>=78){
            if(s.release){
                if(dir)((Face)(mainbase+0x27f678))(p);
                bool repeat=s.recharge;
                int result=begin(p,(Move)(spin1+s.turns-1),s.turns>=3);
                if(s.p==p && s.m>=spin1 && s.m<=spin3)s.recharge=repeat;
                return result;
            }
            /* MOT 1440 loops at 82 -> 38. Never re-submit from zero. */
        }
        return 0;
    }
    /* 1412 ends exactly at the entry pose of 1413. Continue the uppercut
       from 1411:30, without replaying its independent standing wind-up. */
    /* GU signals the end one cursor before the endpoint. Allow the last
       pose to play, with a bounded fallback for a held final sample. */
    bool ended=s.seen==100 && (p[0x4b6]&4);
    bool stalled=ended && s.end_pending;
    s.end_pending=ended;
    if(m==vertical3 && s.clip==M1413){
        if(s.elapsed>=28 || stalled){
            STYLE_TRACE("[Hammer] uppercut bridge end=%u",(unsigned)s.elapsed);
            submit_clip(p,M1411);
            s.elapsed=0;
        }
        return 0;
    }
    if(m==vertical2 && s.tail){
        if(press&B)return finish(p,"cancel-B");
        if(dash&&dir&&has)return begin(p,run,false);
        if(s.recharge&&has&&dir)return begin(p,charge,false);
        if((press&X)&&s.elapsed<=78)return begin(p,vertical3,s.just);
        if(s.elapsed>=168 || (s.seen==100 && (p[0x4b6]&4)))return finish(p,"second-tail");
        return 0;
    }
    if(m==flurry_first||m==flurry_loop){
        if(s.tail){
            Move again=repeat_target(s.recharge,has,dir);
            if(again!=idle && !dash && !(press&B))return begin(p,again,false);
            if(s.elapsed>=bank[s.clip].frames-2 || (p[0x4b6]&4 && s.seen==100))
                return finish(p,"chain-tail");
            if(press&B)return finish(p,"cancel-B");
            if(dash&&dir&&has)return begin(p,run,false);
            return 0;
        }
        if(s.clip==M1414){
            if(s.elapsed>=25 || (p[0x4b6]&4 && s.seen==100)){
                submit_clip(p,M1416);
                s.elapsed=0;
            }
            return 0;
        }
        a=&event_plan[s.clip==M1416?flurry_first:flurry_loop];
    }
    /* A hitch can advance the clip across two hits while GU still owns
       the preceding slot. Leave the cursor on the pending hit. Never
       replace an active hit, and keep the original error at the gate. */
    while(s.next<3 && a->at[s.next] && s.elapsed>=a->at[s.next]){
        if(s.next && p[0x3025] && s.elapsed<a->gate){
            STYLE_TRACE("[Hammer] wait slot %s.%u frame=%u",names[m],s.next+1,(unsigned)s.elapsed);
            break;
        }
        hit(p,s.next);
        s.next++;
    }
    if((s.buf-=dt)<=0)s.pending=0;
    /* A single fresh triangle edge per swing. Ignore the initiating edge
       reported a second time on the first tick of a new custom state. */
    if((press&(X|A|B|R)) && !((m==vertical1||m==vertical2)&&first_tick&&(press&X))){
        s.pending=press;
        s.buf=(m==flurry_first||m==flurry_loop)&&(press&(X|A))?30:18;
        if((m==vertical1||m==vertical2)&&(press&X))s.buf=80;
    }
    if(m==vertical2 && s.elapsed<a->gate && !stalled)return 0;
    if(s.elapsed>=a->gate || (m==vertical2 && stalled)){
        if(dash&&has&&dir)return begin(p,run,false);
        if(s.pending&B)return finish(p,"cancel-B");
        bool direct=repeat_source(m)||m==one_hand||m==side;
        Move again=repeat_target(s.recharge&&(direct||(dir&&m!=swing)),has,dir);
        if(again!=idle){
            STYLE_TRACE("[Hammer] repeat %s -> %s cursor=%u hits=%u",names[m],names[again],(unsigned)s.elapsed,s.next);
            return begin(p,again,false);
        }
        Move next=link_attack(m,s.pending);
        if(m==side&&s.linked_side&&next==vertical1)next=vertical2;
        if(next==vertical2||next==vertical3)
            STYLE_TRACE("[Hammer] combo link %u -> %u at=%u",m,next,(unsigned)s.elapsed);
        if(next!=idle)return begin(p,next,s.just);
        if(m==vertical2){
            s.tail=true;
            submit_clip(p,M1402);
            s.elapsed=0;
            return 0;
        }
    }
    if(s.elapsed>=a->end || (p[0x4b6]&4 && s.seen==100)){
        if(m==flurry_first||m==flurry_loop){
            s.tail=true;
            submit_clip(p,chain_tail(s.clip));
            s.elapsed=0;
            return 0;
        }
        if(m==swing&&s.recharge&&has&&dir)return begin(p,charge,false);
        return finish(p,"recovered");
    }
    return 0;
}

const RelinkStyle HAMMER = {
    2, 0x524d4846, 3, description, tick, reset, passthrough,
    prepare, NULL, hammer_frame, NULL
};
