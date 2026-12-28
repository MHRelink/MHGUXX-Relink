/* Private hammer PEL, grouped by source trigger. Native FX own their lifetimes.
   Frame phase and owner are reset on every state change or interruption. */
#include "particles.inc"
typedef union {uint32_t u[64];float f[64];} HMArgs;
static int fx_list(void){
    uint8_t *g=mainbase,*mgr=P(g,0x188a0d4);
    if(!mgr||U(g,0x40980)!=0xe1a05000||U(g,0x40988)!=0xe1a07003||
       U(g,0x40b18)!=0xe59f002c||U(g,0x40b58)!=0xe59f0018)return -1;
    const char path[]="effect\\pel\\pl\\w02_000";
    unsigned count=U(mgr,92);
    uint8_t *table=P(mgr,96);
    if(count>1024||!table)return -1;
    for(unsigned i=0;i<count;i++){
        uint8_t *o=P(table,i*4);
        if(!o||U(o,92)!=0x5a525c16||U(o,124)!=FHMR_PEL_COUNT||!P(o,136))continue;
        unsigned k=0;
        while(k<sizeof(path)&&o[8+k]==path[k])k++;
        if(k==sizeof(path))return (int)i;
    }
    return -1;
}
/* GU binary yaw, zero toward +Z. No libm in the guest. */
static float hammer_sin(unsigned a){
    unsigned k=a&32767u;
    float x=(float)(k>16384?32768-k:k)*0.00009587379924f;
    float t=x*x;
    float y=x*(1.f+t*(-.1666666667f+t*(.00833333333f+t*(-.000198412698f+t*.000002755732f))));
    return (a&32768u)?-y:y;
}
static void fx_point(uint8_t *p,float dst[3],float reach,float height,float side){
    unsigned yaw=W(p,0xfec);
    float x=hammer_sin(yaw),z=hammer_sin(yaw+16384);
    dst[0]=F(p,0xe0)+reach*x+side*z;
    dst[1]=F(p,0xe4)+height;
    dst[2]=F(p,0xe8)+reach*z-side*x;
}
static bool fx_emit(uint8_t *p,unsigned list_id,unsigned id,const float xyz[3],float scale,float angle){
    typedef void (*Init)(HMArgs*);
    typedef void *(*Emit)(const unsigned*,unsigned,unsigned,HMArgs*,unsigned);
    uint8_t *vt=P(p,0),*g=mainbase;
    if(U(g,0x1850a50)>=136||!vt||P(vt,304)!=g+0x6be88)return false;
    HMArgs args __attribute__((aligned(16)))={0};
    const unsigned list[2]={0,list_id};
    ((Init)(g+0x40b10))(&args);
    args.u[2]=3;
    ((uint8_t*)&args)[12]=p[0x1054];
    /* Actor reference is required by the hammer PEL. Place the layer in
       the owner's local frame while preserving its original rotation. */
    args.u[5]|=0x40000001u;args.u[7]|=3u;
    args.u[52]=((uintptr_t (*)(void*))(g+0x6be88))(p);
    unsigned yaw=W(p,0xfec);
    float x=hammer_sin(yaw),z=hammer_sin(yaw+16384);
    float dx=xyz[0]-F(p,0xe0),dz=xyz[2]-F(p,0xe8);
    args.f[8]=dx*z-dz*x;
    args.f[9]=xyz[1]-F(p,0xe4);
    args.f[10]=dx*x+dz*z;
    if(angle>=0){args.u[5]|=2;args.f[13]=angle;}
    for(unsigned i=0;i<3;i++){args.f[16+i]=scale;args.f[48+i]=xyz[i];}
    if(id==2239){args.f[16]*=.66f;args.f[17]*=.66f;args.f[18]*=1.62f;}
    if(id==2204||id==2223||id==2296)args.f[17]*=1.17f;
    void *out=((Emit)(g+0x40978))(list,1,id,&args,0);
    ((Init)(g+0x40b50))(&args);
    return out!=0;
}
static bool fx_spawn(uint8_t *p,unsigned list_id,unsigned id,const float xyz[3],float scale){
    return fx_emit(p,list_id,id,xyz,scale,-1.f);
}
/* Non-planar 4024 geometries 49, 385, 425 and layered 59. Grip and
   torso pulses. The angle advances in animation time, not wall time. */
static void charge_light(uint8_t *p,unsigned key){
    int list=fx_list();
    bool rising=s.nextGlow==0;
    float body[3],grip[3];
    fx_point(p,body,0,86,0);
    float clock=s.m==spin?s.spinClock:s.elapsed;
    unsigned az=(unsigned)(clock*1489.f);
    fx_point(p,grip,s.m==spin?48*hammer_sin(az):s.m==sprint?-48:-44,
        s.m==sprint?108:104,s.m==spin?48*hammer_sin(az+16384):15);
    bool red=key==4||key==5;
    bool hand=red&&s.m!=spin;
    /* At 2 GU ticks per charge unit, leave room for the last 8-unit
       native wrist pulse to expire before the overcharge reset. */
    if(hand&&key==5&&!rising&&s.units+8.f>5.f*s.span)return;
    if(hand)fx_point(p,grip,s.m==sprint?-23:-37,s.m==sprint?108:88,7);
    unsigned n=0,want=rising&&key>1?5u:3u;
    float yaw=(float)(((unsigned)clock*5u)%360u);
    if(list>=0){
        if(key==6){
            /* Overcharge drops to rank two. Only yellow torso pulses. */
            if(rising){
                n+=fx_emit(p,list,2327,body,.22f,yaw);
                n+=fx_emit(p,list,2341,body,1.05f,yaw+75);
            }
            n+=fx_emit(p,list,2341,body,.95f,yaw+53);
            n+=fx_emit(p,list,2327,body,.14f,yaw+116);
            n+=fx_emit(p,list,2341,body,.66f,yaw+132);
        }else if(hand){
            /* The high-charge flare belongs to the shaft grip, with a
               dimmer spill on the hunter. Overcharge has its own pulse. */
            if(rising){
                n+=fx_emit(p,list,2327,grip,key==5?.14f:.11f,yaw);
                n+=fx_emit(p,list,2348,grip,.82f,yaw+84);
            }
            n+=fx_emit(p,list,2317,grip,key==5?.25f:.205f,yaw+53);
            n+=fx_emit(p,list,2348,grip,key==5?.93f:.76f,yaw);
            n+=fx_emit(p,list,2316,body,.265f,yaw+132);
        }else{
            if(rising&&key>1){
                n+=fx_emit(p,list,red?2329:key==3?2333:2327,body,key==5?.45f:.30f,yaw);
                n+=fx_emit(p,list,key==3?2333:2348,body,key==3?.35f:key==5?2.1f:1.5f,yaw+84);
            }
            n+=fx_emit(p,list,red?2340:key==3?2334:2339,body,
                       key==1?.90f:key==3?.25f:key==5?1.06f:.98f,yaw+53);
            if(red){
                n+=fx_emit(p,list,2348,body,key==5?1.80f:1.48f,yaw);
                n+=fx_emit(p,list,2316,grip,.32f,yaw+132);
            }else{
                n+=fx_emit(p,list,key==3?2333:2327,body,key==3?.28f:key==1?.13f:.19f,yaw);
                n+=fx_emit(p,list,key==3?2333:2339,grip,key==3?.19f:.64f,yaw+106);
            }
        }
    }
    if(rising||n!=want)STYLE_TRACE("[Hammer] aura key=%u list=%d sent=%u failed=%u move=%s",key,list,n,want-n,names[s.m]);
}
/* Layered 32 dust rises after the shock front, with gaps between lobes. */
static void soil(uint8_t *p,int list,const float pos[3],unsigned phase,bool slam,
                 unsigned *ok,unsigned *failed){
    unsigned count=slam?7:3;
    for(unsigned j=0;j<count;j++){
        unsigned a=(j*65536u)/count+phase*6113u;
        float r=(slam?47.f:78.f)+phase*33.f;
        float y=phase*(12.f+(j%3)*6.f);
        float xyz[3]={pos[0]+r*hammer_sin(a),pos[1]+y,pos[2]+r*hammer_sin(a+16384)};
        float size=(slam?.25f:.18f)+.073f*phase;
        if(list>=0&&fx_emit(p,list,2297,xyz,size,(float)(a&65535)*.005493164f))(*ok)++;
        else (*failed)++;
    }
}
static void fx_tick(uint8_t *p,float old,float now){
    bool slam=s.m==charge3||s.m==charge4||s.m==charge5;
    if(!slam && s.m!=spin && s.m<spin1)return;
    unsigned ok=0,failed=0;int list=-2;
    const bool fin=s.m!=spin;
    /* Advance staged instances only on positive motion delta. Keep tails over 82->38. */
    float step=now>=old?now-old:now+44.f-old;
    if(!(step>0&&step<=12))return;
    if(s.m==spin&&crossed(old,now,54)){
        float foot[3];
        fx_point(p,foot,0,4,0);
        list=fx_list();
        soil(p,list,foot,0,false,&ok,&failed);
    }
    for(unsigned i=0;i<sizeof(triggers)/sizeof(triggers[0]);i++){
        const unsigned char *a=triggers[i];
        if(slam){
            if(i>=(s.m==charge5?2u:1u))continue;
        }else if(a[0]!=fin)continue;
        unsigned at=slam?impact_cursor(s.m,i):a[1];
        unsigned event=slam?(i==1?2:3):a[2];
        bool ground=event==2||event==3;
        float *spot=s.ground[slam?i:0];
        bool ready=fin?(!a[3]||s.m==spin3):(a[1]<60?s.turns>=3:a[1]==60?s.turns>=1:s.turns>=2);
        unsigned bit=1u<<i;
        float before=s.fxAge[i];
        if(s.fxMask&bit)s.fxAge[i]+=step;
        if((slam||ready) && crossed(old,now,at)){
            s.fxMask|=bit;
            before=-1;
            s.fxAge[i]=now-at;
            if(ground){
                fx_point(p,spot,s.m==charge5&&i==0?130.f:160.f,4,0);
                STYLE_TRACE("[Hammer] ground %s at=%u event=%u yaw=%u",names[s.m],at,event,W(p,0xfec));
            }
        }
        if(!(s.fxMask&bit))continue;
        if(ground){
            for(unsigned k=0;k<5;k++)if(crossed(before,s.fxAge[i],k*5)){
                if(list==-2)list=fx_list();
                soil(p,list,spot,k,true,&ok,&failed);
            }
        }
        for(unsigned j=0;j<sizeof(particles)/sizeof(particles[0]);j++){
            const unsigned short *r=particles[j];
            if(r[0]!=event||!crossed(before,s.fxAge[i],r[1]))continue;
            unsigned id=r[2];
            float size=1,body[3];
            if(ground){
                /* Omit the upright quad and oversized flat disk. */
                if(id==2237){id=2239;size=.91f;}
                else if(id==2245||id==2267){id=2223;size=.92f;}
                else if(id==2231||id==2256||id==2234||id==2259)size=.83f;
                else continue;
            }else{
                /* Avoid the 38 disk and stacked opaque passes. Select the
                   low alpha tail of 290 once per sweep, not at every key. */
                if(event==1 && id==2220 && (at==60||at==72||at==20)){id=2223;size=.98f;}
                else if(event==0&&id==2200){id=2204;size=.73f;}
                else if(event==4&&id==2292&&at==78){id=2296;size=1.f;}
                else continue;
                fx_point(p,body,0,event==4?28:88,0);
            }
            if(list==-2)list=fx_list();
            if(list>=0 && fx_spawn(p,(unsigned)list,id,ground?spot:body,size))ok++;
            else failed++;
        }
        if(s.fxAge[i]>100)s.fxMask&=~bit;
    }
    if(ok||failed)STYLE_TRACE("[Hammer] 4024 list=%d sent=%u failed=%u at=%u",list,ok,failed,(unsigned)now);
}
