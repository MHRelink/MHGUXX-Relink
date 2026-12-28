/* Display only. The update thread publishes equipment colours, never player pointers. */
static const char *const song_name[FX_COUNT]={
    [FX_self]="自我强化",[FX_clairvoyance]="千里眼",
    [FX_attack_s]="攻击力提升（小）",[FX_attack_l]="攻击力提升（大）",
    [FX_defense_s]="防御力提升（小）",[FX_defense_l]="防御力提升（大）",
    [FX_hp_m]="体力提升（中）",[FX_hp_l]="体力提升（大）",
    [FX_stamina_s]="耐力消耗无效（小）",[FX_stamina_l]="耐力消耗无效（大）",
    [FX_recovery_s]="红血恢复速度×2",[FX_recovery_l]="红血恢复速度×4",
    [FX_element]="属性攻击强化",[FX_status]="异常攻击强化",[FX_stun]="气绝值提升",
    [FX_paralysis_guard]="麻痹无效",[FX_stun_guard]="气绝无效",
    [FX_wind_s]="风压小无效",[FX_wind_l]="风压大无效",
    [FX_ear_s]="耳栓",[FX_ear_l]="高级耳栓",[FX_quake]="耐震",
    [FX_cold]="耐寒",[FX_heat]="耐暑",[FX_goddess]="精灵王的加护",[FX_flinch]="后仰无效",
    [FX_heal_s]="体力恢复（小）",[FX_heal_m]="体力恢复（中）",[FX_heal_l]="体力恢复（大）",
    [FX_antidote_s]="解毒与恢复（小）",[FX_antidote_m]="解毒与恢复（中）",[FX_deodorize]="消臭与恢复",
    [FX_sharpen_s]="锋利度恢复（小）",[FX_sharpen_l]="锋利度恢复（大）",
    [FX_fire_s]="火耐性提升（小）",[FX_fire_l]="火耐性提升（大）",
    [FX_water_s]="水耐性提升（小）",[FX_water_l]="水耐性提升（大）",
    [FX_thunder_s]="雷耐性提升（小）",[FX_thunder_l]="雷耐性提升（大）",
    [FX_ice_s]="冰耐性提升（小）",[FX_ice_l]="冰耐性提升（大）",
    [FX_dragon_s]="龙耐性提升（小）",[FX_dragon_l]="龙耐性提升（大）"
};
static W repertoire(W colors,U *list){
    W mask=1u<<SAKURA,n=0;
    for(W i=0;i<3;i++){
        W c=(colors>>(i*4))&15;
        if(!c||c>8)return 0;
        mask|=1u<<c;
    }
    for(W i=0;i<70;i++){
        if(!song_name[songs[i].effect])continue;
        W p=songs[i].pattern;
        while(p&&(mask&(1u<<(p&15))))p>>=4;
        if(!p)list[n++]=(U)i;
    }
    return n;
}
static void caption(float k,float x,float y,W col,const char *s){
    Point a={(float)(W)(x*k+.5f),(float)(W)(y*k+.5f)};
    relink_label(a,col,s,((U)*s>=128?17:14)*k);
}
static void scorecard(float k,W bits,W pad,W colors){
    U list[70]; W n=repertoire(colors,list);
    if(!n||n>16)return;
    const Song *match=lookup_song(bits&65535,false);
    W x=16+pad,h=54+n*22,y=702-h;
    const W gold=0xff9adfff,white=0xfffffcf4;
    rect(k,x,y,250,h,0xbf100e0c);
    ink(k,x,y,250,1,0xc582b6d0);
    ink(k,x,y+25,250,1,0x77678da5);
    caption(k,x+10,y+5,gold,"可演奏旋律");
    for(W i=0;i<3;i++){
        W c=(colors>>(4*i))&15;
        caption(k,x+139+36*i,y+5,white,i==0?"1":i==1?"2":"3");
        glyph(k,x+150+36*i,y+5,note,color[c]);
    }
    y+=27;
    for(W j=0;j<n;j++,y+=22){
        const Song *r=songs+list[j];
        if(match==r){
            ink(k,x,y,250,22,0x604c966b);
            ink(k,x,y,3,22,0xff91ffbb);
        }
        caption(k,x+10,y+4,match==r?0xffadffbf:white,song_name[r->effect]);
        W p=r->pattern;
        for(W t=p>4095?12:p>255?8:4,u=x+143;;t-=4,u+=27){
            if(u!=x+143){
                ink(k,u-9,y+10,7,1,0xffd3d1c9);
                ink(k,u-6,y+7,1,7,0xffd3d1c9);
            }
            glyph(k,u,y+3,note,color[(p>>t)&15]);
            if(!t)break;
        }
    }
    ink(k,x,y,250,1,0x77678da5);
    W hits=(bits>>16)&31;
    char count[]="00/20";
    count[0]=hits<10?' ':'0'+hits/10;count[1]='0'+hits%10;
    W tint=(bits&(1u<<24))?0xffadffbf:gold;
    caption(k,x+10,y+6,tint,"音响攻击");
    caption(k,x+78,y+6,tint,count);
    W u=x+125,seen=0;
    for(W j=0;j<4;j++){
        W c=j<3?(colors>>(j*4))&15:SAKURA;
        if((seen&(1u<<c))||!lookup_song(c*17,true))continue;
        seen|=1u<<c;
        glyph(k,u,y+6,note,color[c]);glyph(k,u+11,y+6,note,color[c]);u+=31;
    }
}
