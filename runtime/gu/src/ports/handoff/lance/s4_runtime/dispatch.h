/* Only in a build paired with the extended, hash-checked w03.arc.
 * The style's logical state machine and collision timeline are independent of LMT IDs. */
static uint16_t s4_attack(uint8_t action)
{
    switch(action) {
    case 0: case 9: case 10: case 19: return S4_MOT_1405;
    case 1: case 12: case 13: case 18: return S4_MOT_1406;
    case 17: case 20: case 21: case 22: return S4_MOT_1418;
    case FRONTIER_RUN_THRUST: return S4_MOT_1412;
    case FRONTIER_FINISH: return S4_MOT_1440;
    case FRONTIER_DASH_SHIELD: return S4_MOT_1033;
    case FRONTIER_CHARGE: return S4_MOT_1419;
    case FRONTIER_EVADE_THRUST: return S4_MOT_1436;
    case FRONTIER_ROLL: return S4_MOT_1441;
    case FRONTIER_JUMP_THRUST: return S4_MOT_1438;
    case 24: case 25: case 26: case 31: case 36: case 41: return S4_MOT_1420;
    case 27: case 28: case 32: case 33: case 37: case 38: case 42: case 43: return S4_MOT_1421;
    case 29: case 30: case 34: case 35: case 39: case 40: case 44: case 45: return S4_MOT_1429;
    default: return 0;
    }
}
enum { S4_STOP_INDEX=27 };
static const FlRemoteMotion remote_motions[32] = {
    [S4_STOP_INDEX] = {.motion=S4_MOT_1031,.blend=2},
    [0] = {S4_MOT_1010,2,0,S4_MOT_1405,2,34},
    [FL_DRAW_HIGH_INDEX] = {S4_MOT_1426,2,0,S4_MOT_1406,2,30},
    [FL_ROLL_INDEX] = {.motion=S4_MOT_1441,.blend=2},
    [BACK_INDEX] = {.motion=S4_MOT_1016,.blend=2},[BACK_INDEX+1] = {.motion=S4_MOT_1016,.blend=2},
    [BIG_BACK_INDEX] = {.motion=S4_MOT_1016,.blend=2},
    [SHIELD_INDEX] = {.motion=S4_MOT_1422,.blend=4},
    [RIGHT_INDEX] = {.motion=S4_MOT_1014,.blend=2},[RIGHT_INDEX+1] = {.motion=S4_MOT_1014,.blend=2},
    [LEFT_INDEX] = {.motion=S4_MOT_1015,.blend=2},[LEFT_INDEX+1] = {.motion=S4_MOT_1015,.blend=2},
    [FL_CUSTOM_STOCK_INDEX] = {.motion=S4_MOT_1435,.blend=2},[FL_RUN_INDEX] = {.motion=S4_MOT_1030,.blend=4},
    [FINISH_INDEX] = {.motion=S4_MOT_1440,.blend=2},
    [THRUST_ODD_INDEX] = {.motion=S4_MOT_1405,.blend=2},[THRUST_EVEN_INDEX] = {.motion=S4_MOT_1405,.blend=2,.start=10},
    [DASH_SHIELD_INDEX] = {.motion=S4_MOT_1033,.blend=2},[FL_JUMP_INDEX] = {.motion=S4_MOT_1438,.blend=4,.start=2},
    [EVADE_THRUST_INDEX] = {.motion=S4_MOT_1436,.blend=2},
    [HIGH_ODD_INDEX] = {.motion=S4_MOT_1406,.blend=2},[HIGH_EVEN_INDEX] = {.motion=S4_MOT_1406,.blend=2,.start=10},
    [CEILING_ODD_INDEX] = {.motion=S4_MOT_1418,.blend=2},[CEILING_EVEN_INDEX] = {.motion=S4_MOT_1418,.blend=2},
    [BRACE_INDEX] = {.motion=S4_MOT_1420,.blend=2},[BRACE_STILL_INDEX] = {.motion=S4_MOT_1421,.blend=2},
    [BRACE_FORWARD_INDEX] = {.motion=S4_MOT_1429,.blend=2},[CHARGE_INDEX] = {.motion=S4_MOT_1419,.blend=2},
};
