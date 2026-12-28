/* FB08 +11c94d0..9500. Use the current player's own SRQR slot 2.
   This is the sound request only. Do not update the native GU note queue twice. */
static void equipped(U *p,W idx){
    if(idx>=3||p!=local()||p!=owner||!quest||quest[80]!=2)return;
    if(word(game,0x11c9500)!=0xebcc9919||word(game,0x4ef96c)!=0xe92d4bf0||
       word(game,0x4ef970)!=0xe1a04003||word(game,0x4ef99c)!=0xebff991c||
       word(game,0xb68284)!=0xe59230a4){LOG("GU tone ABI mismatch");return;}
    U *audio=ptr(game,0x1896f5c), *sr=ptr(p,0x111c+0x170+2*4);
    W id=15+idx;
    if(!audio||!sr){LOG("GU tone unavailable idx=%u",idx);return;}
    typedef const H* (*Lookup)(void*,W);
    const H *entry=((Lookup)(game+0xb68280))(sr,id);
    if(!entry||*entry!=id){LOG("GU tone missing id=%u sr=%x",id,(W)sr);return;}
    typedef void (*Sound)(void*,W,W,void*,W,W,int);
    ((Sound)(game+0x4ef96c))(audio,2,id,p,0,p[0x1054],-2);
    W observed=0;
    for(W i=0;i<64;i++){
        U *q=audio+0xec+36*i;
        if(q[0]&&q[2]==7&&word(q,16)==id&&ptr(q,20)==p&&ptr(q,32)==sr){observed=1;break;}
    }
    LOG("GU equipped tone id=%u sr=%x observed=%u area=%u",id,(W)sr,observed,p[0x1054]);
}
