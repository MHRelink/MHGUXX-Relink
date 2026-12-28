/* Local melody effects for the FB08 build. No global RNG, no modification to the native score table. */
static W note_random;
static W variation(void){
    W r=note_random;
    if(!r)r=word(quest,28)^questid^0x2af837u;
    if(!r)r=1;
    r^=r<<13;r^=r>>17;r^=r<<5;note_random=r;
    return r%3u;
}
static W heal_amount(W k,W roll){
    if(k==FX_heal_s||k==FX_antidote_s)return roll?10:20;
    if(k==FX_heal_m||k==FX_antidote_m||k==FX_deodorize)return roll?10:30;
    if(k==FX_heal_l)return roll?20:40;
    return 0;
}
static bool restore_note(U *p,W k){
    if(!heal_amount(k,0))return false;
    bool antidote=k==FX_antidote_s||k==FX_antidote_m;
    bool deodor=k==FX_deodorize;
    W a=word(game,0x2a451c),b=word(game,0x2a4520);
    if(!ours(p)||!((a==0xe92d48f0&&b==0xe1a05002)||
        (a==0xe51ff004&&b>=0x3200000&&b<((W)restore_note&~65535u)&&!(b&3)))||
        word(game,0x2a4524)!=0xe1a06001||
        (antidote&&(word(game,0x2f51d8)!=0xe92d4010||word(game,0x2f51dc)!=0xe1a04000))||
        (deodor&&(word(game,0x2f54f8)!=0xe30218dc||word(game,0x2f54fc)!=0xe3a02000))){
        LOG("restore unsupported effect=%u",k);
        return false;
    }
    W roll=variation(),amount=heal_amount(k,roll);
    W before=half(p,0x13d6);
    ((int(*)(U*,int,int))(game+0x2a451c))(p,amount,0);
    if(antidote)((int(*)(U*))(game+0x2f51d8))(p);
    if(deodor)((int(*)(U*))(game+0x2f54f8))(p);
    LOG("restore effect=%u roll=%u amount=%u hp=%u->%u antidote=%u deodor=%u",k,roll,amount,before,half(p,0x13d6),antidote,deodor);
    return true;
}
static W adjusted_ko(W ko,W remaining){
    if(!remaining||!ko)return ko;
    W scaled=ko+ko/10;
    return scaled>255?255:scaled;
}
