/* Recomp FB08F1D2 local resource-manager ABI. The cue namespace belongs to FHMR. */
static void cue(uint8_t *p,unsigned which,unsigned at){
    if(!which || which>5 || !owned(p))return;
    typedef void *(*Get)(void*,void*,const char*,unsigned);
    typedef const uint16_t *(*Lookup)(void*,unsigned);
    typedef void (*Enqueue)(void*,unsigned,void*,unsigned,void*,const void*);
    typedef void (*Release)(void*);
    uint8_t *g=mainbase,*mgr=P(g,0x2126a64),*queue=P(g,0x1896f5c);
    if(!mgr||!queue||!P(mgr,0)||U(g,0x4eeabc)!=0xe1a07000||U(g,0x4eeac0)!=0xe3560000||
       U(g,0x887660)!=0xe1a01000||U(g,0x887664)!=0xe59f0010||
       U(g,0xb68284)!=0xe59230a4||U(g,0xb68288)!=0xe3530000){
        relink_warning("[Hammer] cue unavailable");return;
    }
    Get get=(Get)P(P(mgr,0),48);
    void *res=get?get(mgr,g+0x2125bec,"sound\\se\\pl\\fhmr\\hammer",1):0;
    if(!res){relink_warning("[Hammer] missing SRQR");return;}
    unsigned id=4096+which;
    const uint16_t *r=((Lookup)(g+0xb68280))(res,id);
    if(r&&*r==id){
        ((Enqueue)(g+0x4eeaa4))(queue,11,res,id,p,p+64);
        STYLE_TRACE("[Hammer] cue id=%u at=%u clip=%u",id,at,s.clip);
    }else relink_warning("[Hammer] missing cue");
    ((Release)(g+0x887660))(res);
}
