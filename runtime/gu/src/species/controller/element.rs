//! Per-contact elemental share, before GU defense, guard and rounding.
//! Keep both the source HDE and the monster attack coefficient immutable.
use super::{CONTROLLERS, MonsterContext, MonsterKind};
use crate::gu::read;
use core::sync::atomic::{AtomicBool, Ordering};
use gu_bindings::{monster::direction, service::on_game_thread, sync::Shared};

static ENABLED: AtomicBool = AtomicBool::new(false);
static CURRENT: Shared<Option<(u32, f32)>> = Shared::new(None);

// GU uses the same resistance selector in normal and guarded settlement.
// Only a single live element bit qualifies. No guess for mixed/custom flags.
fn resistance_offset(flags: u32) -> Option<u32> {
    match flags & 0xf4 {
        0x04 => Some(844), // fire
        0x10 => Some(846), // water
        0x40 => Some(848), // thunder
        0x80 => Some(850), // ice
        0x20 => Some(852), // dragon
        _ => None,
    }
}

unsafe fn split(hit: u32, hunter: u32) -> Option<f32> {
    // Ignore healing, linked weapon hits and non-monster collision records.
    if hit == 0
        || hunter == 0
        || unsafe { read::<u8>(hit, 16) } != 1
        || unsafe { read::<u8>(hit, 109) } != 2
        || matches!(unsafe { read::<u8>(hit, 58) }, 29 | 65)
        || unsafe { read::<u32>(hit, 48) } & 0x200000 != 0
    {
        return None;
    }
    let offset = resistance_offset(unsafe { read(hit, 64) })?;
    let row = unsafe { direction::source_row(hit) }?;
    let ctx = unsafe { MonsterContext::from_raw(read(hit, 12)) }?;
    let kind = ctx.kind();
    let c = CONTROLLERS.with(|all| all.get(&kind).map(|&(c, _)| c))?;
    let power = unsafe { read::<u16>(hit, 56) };
    let &[_, total, element] = c
        .elemental_damage
        .iter()
        .find(|&&[id, expected, _]| id == row && expected == power)?;
    let equipment = unsafe { read::<u32>(hunter, 5060) };
    if equipment == 0 {
        return None;
    }
    let resist = unsafe { read::<i16>(equipment, offset) }.clamp(-50, 50);
    let rate = ctx.attack_rate();
    if c.trace {
        info!(
            "monster element row={} total={} element={} resistance={} rate100={}",
            row,
            total,
            element,
            resist,
            (rate * 100.) as i32
        );
    }
    if resist == 0 || !rate.is_finite() || rate <= 0. {
        return None;
    }
    // GU applies (100 - resistance)/100 to the entire hit. Compensate
    // the physical fraction only, then leave the original settlement intact.
    let physical = f32::from(total - element);
    let numerator = physical * 100. + f32::from(element) * f32::from(100 - resist);
    let denominator = f32::from(total) * f32::from(100 - resist);
    Some(rate * (numerator / denominator))
}

pub(crate) unsafe fn with_hunter(hit: u32, hunter: u32, run: impl FnOnce() -> u32) -> u32 {
    if !ENABLED.load(Ordering::Relaxed) || !on_game_thread() {
        return run();
    }
    let next = unsafe { split(hit, hunter) }.map(|rate| (hit, rate));
    let previous = CURRENT.with(|active| core::mem::replace(active, next));
    let result = run();
    CURRENT.with(|active| *active = previous);
    result
}

// Share the existing S0 return adapter. Scope ends at the current hunter,
// even for a projectile simultaneously overlapping other receivers.
pub(crate) fn rate(hit: u32) -> Option<f32> {
    if !ENABLED.load(Ordering::Relaxed) || !on_game_thread() {
        return None;
    }
    CURRENT.with(|active| active.filter(|(h, _)| *h == hit).map(|(_, rate)| rate))
}

gu_hook! { 0x175ff4,
unsafe fn guarded(manager: u32, hit: u32, hunter: u32, point: u32, from: u32, to: u32) -> u32 {
    unsafe { with_hunter(hit, hunter, || original!(manager, hit, hunter, point, from, to)) }
}}

pub(super) fn install(kind: MonsterKind) {
    direction::observe_rows(kind);
    if !ENABLED.swap(true, Ordering::Relaxed) {
        install!(gu_bindings::memory::text(), guarded);
    }
}
