static unsigned route_clip(Move m,Move previous,bool moving){
    (void)previous;
    if(m==charge&&!moving)return M1007;
    return base_clip[m];
}
static bool crossed(float prev,float now,unsigned at){return prev<(float)at && now>=(float)at;}
/* The two camp trials place the first count about 0.9 s after ordinary input.
   Keep the run clock and discrete rank/instant windows independent. */
static float charge_clock(Move m,float elapsed){
    float pending=m==charge?54.f:0.f;
    return elapsed>pending?(elapsed-pending)*.5f:0.f;
}
static unsigned chain_clip(unsigned last_clip){
    return last_clip==M1416?M1417:M1416;
}
static unsigned chain_tail(unsigned last_clip){
    return last_clip==M1416?M1418:M1415;
}
static unsigned impact_cursor(Move m,unsigned n){
    if(m==charge5)return n?84:22;
    if(m==charge4)return 80;
    return 76;
}
/* R must be pressed again during a release, then held until the branch
   window. Holding the original input through exhaustion is not a repeat. */
static bool repeat_source(Move m){
    return (m>=charge1 && m<=spin3) || m==charge_up;
}
static bool repeat_input(bool queued,unsigned pressed,unsigned held){
    return (held&R) && !(pressed&(B|X|A)) && (queued || (pressed&R));
}
static Move repeat_target(bool queued,bool stamina,bool direction){
    return queued && stamina ? (direction?charge:spin) : idle;
}
