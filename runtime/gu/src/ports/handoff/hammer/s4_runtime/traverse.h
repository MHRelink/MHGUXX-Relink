/* Keep the native hunter responsible for collisions and the air/landing states. */
typedef int (__attribute__((pcs("aapcs-vfp"))) *StepAhead)(void*,float*,unsigned,float,float);
typedef struct {uint8_t *player;unsigned area;float remaining;bool resume;} Crossing;
static Crossing crossing;
static bool traverse(uint8_t *p){
    if(U(mainbase,0x2831e0)!=0xe92d4800 || U(mainbase,0x283204)!=0xe12fff1c ||
       U(mainbase,0x2a8458)!=0xe92d4830 || U(mainbase,0x2a84a0)!=0xebffff4d ||
       U(mainbase,0x2a84d0)!=0xe8bd8830 || U(mainbase,0x2a84d4)!=0xc2700000)return false;
    /* Gunlance run uses the forward, zero-offset version of the drop probe. */
    bool down=p[0x2505]==2 || ((Block)(mainbase+0x2a8458))(p)==1;
    if(!down && !(U(mainbase,0x2a8384)==0xe92d4070 && U(mainbase,0x2a83ac)==0xebffff8a &&
        U(mainbase,0x2a83e8)==0x1d850a00 && U(mainbase,0x2a83f8)==0xe8bd8070 &&
        ((StepAhead)(mainbase+0x2a8384))(p,NULL,0,60.f,120.f)))return false;
    unsigned yaw=U(p,0xfec),target=U(p,0x14a0);
    if(down)U(p,0xfec)=U(p,0x14a0)=(uint16_t)yaw;
    unsigned group=down?4:1,sub=down?14:0x89;
    ((Change)(mainbase+0x2831e0))(p,group,sub,down?12:0);
    if(W(p,0x2506)!=group || W(p,0x250a)!=sub){
        if(down){U(p,0xfec)=yaw;U(p,0x14a0)=target;}
        return !owned(p);
    }
    reset(p,0);
    crossing=(Crossing){p,p[0x1054],180,true};
    tapstate=(Tap){0};
    STYLE_TRACE("[Hammer] traverse %s %x/%x",down?"drop":"up",group,sub);
    return true;
}
