/* Optional V1 service. Resolve it after Forge init, never patch a water hook. */
typedef struct { uint8_t active,mode,stage,area; uint32_t quest,other,flags; } HammerWaterInfo;
_Static_assert(sizeof(HammerWaterInfo)==16,"WaterRuntimeV1 snapshot");
typedef int (*WaterQuery)(HammerWaterInfo *);
static WaterQuery water_query;
static bool delegated;
static void bind_water(void){
    unsigned key=((Hash)(mainbase+0x7cbdb4))("mhgu::WaterRuntimeV1",-1)&0x7fffffff;
    const unsigned *dti=((Find)(mainbase+0x7aef68))(key);
    if(!dti||dti[8]!=0x31545257||!dti[9]||(dti[9]&3))return;
    const unsigned *v=(const unsigned*)dti[9];
    if(v[0]!=0x31545257||v[1]!=1||v[2]!=0x58||!v[12]||(v[12]&3)||
       v[12]!=v[14]+0x30||v[12]!=v[6]+0x12f4)return;
    water_query=(WaterQuery)v[12];
    STYLE_TRACE("[Hammer] WaterRuntimeV1 bound");
}
static bool water_handoff(uint8_t *p){
    /* V1 publishes even when its hooks failed. Require real water playback,
       or its action while changing banks, before querying the quest. */
    unsigned mot=W(p,0x4b4),bank=mot>>8;
    if(bank!=15&&bank!=14&&!(W(p,0x2506)==16&&W(p,0x250a)==0x81e0))return false;
    HammerWaterInfo info={0};
    if(!water_query||water_query(&info)!=0||info.active!=1)return false;
    static unsigned prev;
    if(!delegated||mot!=prev){
        STYLE_TRACE("[Hammer] water quest=%u stage=%u mot=%x action=%x/%x",
            info.quest,info.stage,mot,W(p,0x2506),W(p,0x250a));
        prev=mot;
    }
    return true;
}
static void switch_water(bool wet){
    if(wet==delegated)return;
    /* Never cancel an action or change a tag after the water system takes
       ownership. Only discard our local charge, combo, input and HUD. */

    s=(Session){0};
    tapstate=(Tap){0};
    last=NULL;
    delegated=wet;
    STYLE_TRACE("[Hammer] delegate water=%u",wet);
}
/* WaterRuntime can consume input before StyleRegistryV4 sees the hunter. */
static void hammer_frame(void){
    static bool looked;
    if(!looked){bind_water();looked=true;}
    if(!water_query)return;
    uint8_t *q=P(mainbase,0x188ad90), *m=P(mainbase,0x1885b58),*ctl=P(mainbase,0x188ca48);
    uint8_t *p=(q&&q[80]==2&&m&&ctl&&U(ctl,0x30)<4)?P(m,28+4*U(ctl,0x30)):NULL;
    switch_water(p&&hunter(p)&&water_handoff(p));
}
