/* Common GU menu ownership on FB08. No weapon motion or sound offsets here. */
static bool menu_active(void){
    U *m=ptr(game,0x18991a0),*ui=ptr(game,0x1899458),*c=ptr(game,0x188ca48);
    if((m&&(m[0x19]||m[0x1a]))||(c&&word(c,0xa0)))return true;
    if(!ui)return false;
    U *start=ptr(ui,0x154);
    if(ui[0x1a2]||(start&&(start[0x370]||word(start,0x69c)==1)))return true;
    U *item=ptr(ui,0x148);
    if(item)item=ptr(item,0x34);
    if(item)item=ptr(item,0x1c);
    return item&&word(item,0x4c)!=0xff;
}
