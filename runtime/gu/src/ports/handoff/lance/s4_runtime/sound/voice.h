/* Local Extreme Lance only. The S4 ARC owns the SRQR, SBKR and DSP resources.
 * Recomp FB08F1D2. Resolve through the resource manager, queue at the hunter
 * position and drop the lookup reference. The sound queue retains its own. */
/* Action bank keys use the corresponding we03 dbsT row, not a WAV ordinal. */
static void s4_play(void *player, unsigned slot, unsigned sample, unsigned action_id, unsigned at)
{
    const void *base=(const void *)game;
    /* WH285 may already have registered the queue entry with Forge. Check the function body. */
    if (read_word(base,0x4eeabc)!=0xe1a07000 || read_word(base,0x4eeac0)!=0xe3560000 ||
        read_word(base,0x887660)!=0xe1a01000 || read_word(base,0x887664)!=0xe59f0010) return;
    uintptr_t mgr=read_word(base,0x2126a64);
    uintptr_t sound=read_word(base,0x1896f5c);
    if (!mgr || !sound || sample>12 || read_word(base,0xb68284)!=0xe59230a4 ||
        read_word(base,0xb68288)!=0xe3530000) return;
    typedef const uint16_t *(*Lookup)(void*,unsigned);
    typedef void *(*Resolve)(uintptr_t,uintptr_t,const char*,unsigned);
    typedef void (*Queue)(uintptr_t,unsigned,void*,unsigned,void*,const void*);
    typedef void (*Release)(void*);
    Resolve resolve=(Resolve)read_word((const void*)read_word((const void*)mgr,0),48);
    if (!resolve) return;
    const char *path=action_id ? "sound\\se\\pl\\s4lance\\action" : "sound\\se\\pl\\s4lance\\we03";
    const unsigned id=action_id ? 4096+action_id : 4097+sample;
    void *bank=resolve(mgr,game+0x2125bec,path,1);
    if (!bank) {
        static bool warned;
        if (!warned) relink_warning("[S4Voice] missing SRQR");
        warned=true;
        return;
    }
    const uint16_t *row=((Lookup)(game+0xb68280))(bank,id);
    if (row && *row==id) {
        STYLE_TRACE("[S4Voice] slot=%u we03=%u bank=%u id=%u at=%u",slot,sample,!!action_id,id,at);
        ((Queue)(game+0x4eeaa4))(sound,11,bank,id,player,(const uint8_t*)player+64);
    } else {
        relink_warning("[S4Voice] missing ID");
    }
    ((Release)(game+0x887660))(bank);
}

static void s4_voice_tick(void *hunter)
{
    /* Slot, animation cursor, we03 Vagi. Motion sync is a working mapping.
     * Retain material-specific footsteps, hunter voices and impacts in native MSS. */
    static const uint8_t cues[][3]={
        {27,8,9},{27,30,5},{70,10,9},{70,33,6},
        {29,5,11},{30,5,11},{31,6,12},{35,8,11},{36,3,12},
        {38,7,10},{42,9,2},{43,8,12},{46,24,5},{47,17,6},
        {55,10,5},{62,16,6},
        /* R1+X, PC 46/MOT 1419. Distinguish shield lead (163) and follow-up
         * thrust (170). Anchor to attack cursors, not a single delayed sweep. */
        {63,4,10},{63,86,5},
        {64,12,0},
        {66,3,8},{67,3,9},{75,45,7},{76,5,9},{77,5,9},
        {78,4,10},{79,67,7},{81,12,4},{83,9,6},{85,30,1},{86,12,11},
        {87,67,2},{88,14,3},{89,26,3}
    };
    /* Slot, cursor, sample, private action ID low byte. 66 ends guard;
     * attack slots use the same 12/24 and 36 cursors as actions 27..45/51. */
    static const uint8_t stages[][4]={
        {63,66,3,3}, {65,12,5,5}, {73,24,6,6},
        {88,12,5,5}, {89,24,6,6}, {85,36,5,5}
    };
    static void *owner;
    static unsigned prev;
    static unsigned prev_area;
    static float cursor;
    if (!hunter || fl_native_half(hunter,0x2506)!=0x10 ||
        (fl_native_half(hunter,0x250a)&0xffe0)!=0x8000) {
        owner=0;
        return;
    }
    unsigned motion=fl_native_half(hunter,0x4b4);
    float now=fl_custom_frame_value(hunter,0x500);
    if (!(now>=0 && now<=4096) || motion<0x51b || motion>0x559) {
        owner=0;
        return;
    }
    unsigned slot=motion-0x500;
    const unsigned area=((const uint8_t*)hunter)[0x1054];
    bool restart=owner!=hunter || prev_area!=area || prev!=slot || now+.5f<cursor;
    float last=restart ? (now<6 ? -1 : now-5) : cursor;
    if (restart && slot==35 && now>=48) last=49;
    owner=hunter;prev=slot;prev_area=area;cursor=now;
    /* Merge in cursor order even when an update crosses two events. */
    unsigned i=0,j=0;
    const unsigned nc=sizeof cues/sizeof cues[0], ns=sizeof stages/sizeof stages[0];
    for (;;) {
        while (i<nc && cues[i][0]!=slot) ++i;
        while (j<ns && stages[j][0]!=slot) ++j;
        if (i==nc && j==ns) break;
        bool extra=j<ns && (i==nc || stages[j][1]<cues[i][1]);
        const uint8_t *e=extra ? stages[j++] : cues[i++];
        if (last<e[1] && now>=e[1])
            s4_play(hunter,slot,e[2],extra ? e[3] : 0,e[1]);
    }
}
