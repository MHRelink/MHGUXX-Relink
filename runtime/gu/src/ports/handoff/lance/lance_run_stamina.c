#include "relink.h"
#include "lance_run_stamina.h"
#include "guard_events/lance_guard_events.h"

typedef int (__attribute__((pcs("aapcs-vfp"))) *ChangeStamina)(void *, float, int);
enum {
    CHANGE_STAMINA = 0x2a3e50, NATIVE_RECOVERY_RETURN = 0x29de64,
    PLAYER_STAMINA = 0x13e0, ACTION_GROUP = 0x2506, ACTION_NUMBER = 0x250a,
    STRONG_GUARD = 0x801a,
};

static uintptr_t game_code;
static const void *original;
static void *owner;
static uint16_t running, shielding, bracing;

static bool is_running(const void *player)
{
    const uint8_t *p = player;
    if (!p || *(const uint16_t *)(p + ACTION_GROUP) != 0x10) {
        return false;
    }
    const uint16_t action = *(const uint16_t *)(p + ACTION_NUMBER);
    if (action != running && action != shielding && action != bracing && action != STRONG_GUARD)
        return false;
    if (!lance_guard_local_player(player))
        return false;
    return relink_lance_selected(player);
}

static __attribute__((pcs("aapcs-vfp"), noinline)) int change(void *player, float amount, int immediate)
{
    const uintptr_t caller = (uintptr_t)__builtin_return_address(0);
    if (player == owner && amount > 0 && caller == game_code + NATIVE_RECOVERY_RETURN &&
        is_running(player)) {
        return (int)((uintptr_t)player + PLAYER_STAMINA);
    }
    return ((ChangeStamina)original)(player, amount, immediate);
}

bool lance_run_stamina_bind(uintptr_t game, uint16_t run_slot, uint16_t shield_slot, uint16_t brace_slot)
{
    const uint32_t *program = (const uint32_t *)(game + CHANGE_STAMINA);
    const uint32_t *recovery = (const uint32_t *)(game + NATIVE_RECOVERY_RETURN - 4);
    if (program[0] != 0xe92d4830 || program[1] != 0xed2d8b02 ||
        recovery[0] != 0xeb0017fa || recovery[1] != 0xe3020904) {
        return false;
    }
    game_code = game;
    running = run_slot;
    shielding = shield_slot;
    bracing = brace_slot;
    return true;
}

void lance_run_stamina_activate(void)
{
    relink_attach((const void *)(game_code + CHANGE_STAMINA), change, &original);
}

void lance_run_stamina_sprint(void *player)
{
    /* Shared Frontier sprint path. GU applies skill modifiers and dt once. */
    typedef void (__attribute__((pcs("aapcs-vfp"))) *SprintCost)(void *, float);
    if (original && is_running(player)) {
        owner = player;
        ((SprintCost)(game_code + 0x2a5ce4))(player, -1.0f);
    }
}

void lance_run_stamina_drain(void *player, float amount)
{
    if (!original || !is_running(player)) {
        return;
    }
    owner = player;
    ((ChangeStamina)original)(player, amount, 0);
}

void lance_run_stamina_tick(void *player)
{
    /* Half a Frontier unit at 30 Hz, three units per HUD point. GU uses six
     * units per point at 60 Hz, so this keeps five HUD points per second.
     */
    lance_run_stamina_drain(player, -0.5f);
}
