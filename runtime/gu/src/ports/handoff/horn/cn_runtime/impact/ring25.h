/* Private HH PEL, one local particle at the actual converted note. */
typedef union {W u[64];float f[64];} PinkParams;
static int pink_list(void){
    if(word(game,0x40980)!=0xe1a05000||word(game,0x40988)!=0xe1a07003||
       word(game,0x40b18)!=0xe59f002c||word(game,0x40b58)!=0xe59f0018)return -1;
    U *mgr=ptr(game,0x188a0d4);
    if(!mgr)return -1;
    W n=word(mgr,92);U *table=ptr(mgr,96);
    if(!table||n>1024)return -1;
    static const char path[]="effect\\pel\\pl\\w12_000";
    for(W i=0;i<n;i++){
        U *obj=ptr(table,i*4);
        if(!obj||word(obj,92)!=0x5a525c16||word(obj,124)!=56||!ptr(obj,136))continue;
        W j=0;
        while(j<sizeof(path)&&obj[8+j]==path[j])j++;
        if(j==sizeof(path))return (int)i;
    }
    return -1;
}
static void local_fx(U *p,W id,float size,float height){
    if(!ours(p)||water_state(p,quest)||word(game,0x1850a50)>=136)return;
    int list=pink_list();
    if(list<0||word(ptr(p,0),304)!=0x6be88+(W)game){LOG("pink unavailable list=%d",list);return;}
    typedef void(*Init)(PinkParams*);
    typedef void*(*Spawn)(const W*,W,W,PinkParams*,W);
    PinkParams args __attribute__((aligned(16)));
    for(W j=0;j<64;j++)((volatile W*)args.u)[j]=0;
    W table[2]={0,(W)list};
    ((Init)(game+0x40b10))(&args);
    args.u[2]=3;
    ((U*)&args)[12]=p[0x1054];
    args.u[5]|=0x40000000;
    args.u[7]|=3;
    args.u[52]=((W(*)(U*))(game+0x6be88))(p);
    for(W i=0;i<3;i++){
        args.f[16+i]=size;
        args.f[48+i]=val(p,0xe0+i*4);
    }
    args.f[49]+=height;
    void *spawn=((Spawn)(game+0x40978))(table,1,id,&args,0);
    ((Init)(game+0x40b50))(&args);
    if(id!=145){LOG("brass effect=%u spawned=%u",id,spawn!=0);return;}
    LOG("pink list=%d effect=145 spawned=%u",list,spawn!=0);
}
static W ring_key,ring_step;
static float ring_age;
static bool ring_success;
static void pulse(U *p,float dt){
    if(!ring_key)return;
    if(!ours(p)||water_state(p,quest)){ring_key=0;return;}
    ring_age+=dt;
    if(ring_age>=36){ring_key=0;return;}
    if(ring_age<ring_step*12)return;
    local_fx(p,ring_key,.14f+.092f*ring_step,72);
    if(ring_success&&ring_step==1)local_fx(p,155,.18f+.029f*ring_step,5);
    ring_step++;
}
static void brass(U *p,W color,bool success){
    if(color<1||color>9)return;
    ring_key=145+color;ring_age=0;ring_step=0;ring_success=success;
    pulse(p,0);
}
