use crate::gu::{gu, read, set};
use alloc::{boxed::Box, collections::BTreeMap};
use core::sync::atomic::{AtomicBool, Ordering};
use gu_bindings::{
    monster::{
        ActionId, MonsterKind,
        ailments::{self, AilmentRules, HitAilment},
        context::MonsterContext,
    },
    service::on_game_thread,
    sync::Shared,
};

// Keep the legacy AilmentRules ABI intact. Manifest entries use the same hooks,
// with per-kind scaling instead of an executable address supplied by the mod.
#[derive(serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub(crate) struct Manifest {
    buildup_percent: Option<[u16; 5]>,
    #[serde(default)]
    base_thresholds: bool,
    allow_ground_hold: Option<bool>,
    allow_capture: Option<bool>,
    #[serde(default)]
    first_poison_tick: u16,
    #[serde(default)]
    hold_poison_threshold: bool,
}

impl Manifest {
    pub(crate) fn valid(&self, kind: MonsterKind) -> bool {
        self.buildup_percent
            .is_none_or(|p| p.into_iter().all(|v| v <= 1000))
            && self.first_poison_tick <= i16::MAX as u16
            && !RULES.with(|rules| rules.contains_key(&kind))
    }

    pub(crate) fn install(self, kind: MonsterKind) -> bool {
        let rules = AilmentRules {
            buildup: None,
            base_thresholds: self.base_thresholds,
            allow_ground_hold: self.allow_ground_hold.unwrap_or(true),
            allow_capture: self.allow_capture.unwrap_or(true),
            first_poison_tick: self.first_poison_tick,
            hold_poison_threshold: self.hold_poison_threshold,
            on_reaction_enter: None,
        };
        insert(
            kind,
            Box::leak(Box::new(rules)),
            self.buildup_percent.unwrap_or([100; 5]),
        )
    }
}

#[derive(Clone, Copy)]
struct Tuning {
    rules: &'static AilmentRules,
    percent: [u16; 5],
}
static RULES: Shared<BTreeMap<MonsterKind, Tuning>> = Shared::new(BTreeMap::new());
static INSTALLED: AtomicBool = AtomicBool::new(false);

fn rules(actor: u32) -> Option<&'static AilmentRules> {
    tuning(actor).map(|t| t.rules)
}

fn tuning(actor: u32) -> Option<Tuning> {
    if actor == 0 || !on_game_thread() {
        return None;
    }
    let kind = MonsterKind(unsafe { read(actor, 46576) });
    RULES.with(|rules| rules.get(&kind).copied())
}

// The fifth ARM argument is the signed status dose. The fourth and sixth also
// feed the ordinary part-damage branches and must reach them untouched.
gu_hook! { 0x9d8b4,
unsafe fn queue_hit(
    actor: u32,
    part: u32,
    channel: u32,
    power: i32,
    dose: i32,
    source: u32,
) -> u32 {
    let ailment = match channel {
        11 => HitAilment::Sleep,
        12 => HitAilment::Poison,
        13 => HitAilment::Paralysis,
        14 => HitAilment::Tranq,
        15 => HitAilment::Blast,
        _ => return original!(actor, part, channel, power, dose, source),
    };
    let dose = tuning(actor).map_or(dose, |t| {
        if let Some(adjust) = t.rules.buildup {
            return i32::from(adjust(ailment, dose as i16));
        }
        let percent = i32::from(t.percent[(channel - 11) as usize]);
        match (dose, percent) {
            (1..=32767, 0) => 0,
            (1..=32767, _) => (dose * percent / 100).clamp(1, i16::MAX.into()),
            _ => dose,
        }
    });
    original!(actor, part, channel, power, dose, source)
}}

// Engine callers retain the returned row across other GU calls. Intern copies
// by value so neither a later lookup nor a quest reload can invalidate them.
static DIFFICULTIES: Shared<BTreeMap<[u32; 8], Box<[u32; 8]>>> = Shared::new(BTreeMap::new());

gu_hook! { 0xbaaac,
unsafe fn difficulty(actor: u32, category: u32) -> u32 {
    let row = original!(actor, category);
    if category != 2 || row == 0 || !rules(actor).is_some_and(|r| r.base_thresholds) {
        return row;
    }
    let mut values = unsafe { read::<[u32; 8]>(row, 0) };
    let unit = 1f32.to_bits();
    if values[5] == unit && values[7] == unit {
        return row;
    }
    values[5] = unit;
    values[7] = unit;
    DIFFICULTIES.with(|rows| {
        rows.entry(values)
            .or_insert_with(|| Box::new(values))
            .as_ptr() as u32
    })
}}

gu_hook! { 0xa2664,
unsafe fn poison_update(actor: u32) -> u32 {
    let first = rules(actor).map_or(0, |r| r.first_poison_tick);
    if first == 0 {
        return original!(actor);
    }
    let status = unsafe { read::<u32>(actor, 5160) };
    let tune = unsafe { read::<u32>(actor, 30188) };
    if status == 0 || tune == 0 || unsafe { read::<u8>(status, 24072) } & 2 == 0 {
        return original!(actor);
    }
    let row = unsafe { read::<u32>(tune, 152) };
    if row == 0 {
        return original!(actor);
    }
    let before = unsafe { read::<f32>(status, 23720) };
    let result = original!(actor);
    let period = unsafe { read::<i16>(row, 14) };
    let duration = f32::from(unsafe { read::<i16>(row, 6) });
    if period > 0 && first <= period as u16 {
        let after = if unsafe { read::<u8>(status, 24072) } & 2 != 0 {
            unsafe { read::<f32>(status, 23720) }
        } else {
            duration
        };
        let ticks = |frame: f32| {
            ((frame.min(duration) + f32::from(period) - f32::from(first)) / f32::from(period))
                as i32
        };
        let damage =
            i32::from(unsafe { read::<i16>(row, 12) }) * (ticks(after) - ticks(before)).max(0);
        unsafe { set(status, 23910, damage.clamp(0, i16::MAX.into()) as i16) };
        if before < duration
            && after >= duration
            && unsafe { read::<u8>(actor, 29728) } != 0
            && unsafe { read::<u8>(status, 24072) } & 2 != 0
        {
            return unsafe { gu!(0xa257c, actor) };
        }
    }
    result
}}

gu_hook! { 0xa2458,
unsafe fn poison_start(actor: u32) -> u32 {
    if !rules(actor).is_some_and(|r| r.hold_poison_threshold) {
        return original!(actor);
    }
    let status = unsafe { read(actor, 5160) };
    let threshold = unsafe { read::<i16>(status, 23712) };
    let result = original!(actor);
    unsafe { set(status, 23712, threshold) };
    result
}}

gu_hook! { 0xa398c,
unsafe fn buildup_decay(actor: u32) -> u32 {
    if !rules(actor).is_some_and(|r| r.hold_poison_threshold) {
        return original!(actor);
    }
    let status = unsafe { read(actor, 5160) };
    if unsafe { read::<u8>(status, 24072) } & 2 == 0 {
        return original!(actor);
    }
    // The native decay routine visits every ailment. Skip just its poison branch.
    let buildup = unsafe { read::<i16>(status, 23700) };
    unsafe { set(status, 23700, 0i16) };
    let result = original!(actor);
    unsafe { set(status, 23700, buildup) };
    result
}}

// 755B4 initializes an accepted native action (including replicated actions).
// Its group-10 cases read the DT tune row before invoking the content reaction.
gu_hook! { 0x755b4,
unsafe fn enter_reaction(actor: u32, group: u32, slot: u32) -> u32 {
    let result = original!(actor, group, slot);
    if group == 10
        && let Some(enter) = rules(actor).and_then(|r| r.on_reaction_enter)
        && let Some(mut ctx) = unsafe { MonsterContext::from_raw(actor) }
    {
        enter(&mut ctx, ActionId::new(10, slot as u8));
    }
    result
}}

gu_hook! { 0x81b2c,
unsafe fn capture_health(actor: u32) -> u32 {
    if rules(actor).is_some_and(|r| !r.allow_capture) {
        0
    } else {
        original!(actor)
    }
}}

gu_hook! { 0x81bb0,
unsafe fn capture_in_trap(actor: u32) -> u32 {
    if rules(actor).is_some_and(|r| !r.allow_capture) {
        0
    } else {
        original!(actor)
    }
}}

extern "C" fn allows_ground_hold(kind: MonsterKind) -> bool {
    RULES.with(|rules| rules.get(&kind).is_none_or(|t| t.rules.allow_ground_hold))
}

pub(super) fn accepts_ground_hold(actor: u32) -> bool {
    rules(actor).is_none_or(|r| r.allow_ground_hold)
}

extern "C" fn register(kind: MonsterKind, tuning: &'static AilmentRules) -> bool {
    insert(kind, tuning, [100; 5])
}

fn insert(kind: MonsterKind, tuning: &'static AilmentRules, percent: [u16; 5]) -> bool {
    if !on_game_thread() || !kind.is_valid_large() {
        return false;
    }
    let registered = RULES.with(|rules| {
        let entry = rules.entry(kind).or_insert(Tuning {
            rules: tuning,
            percent,
        });
        core::ptr::eq(entry.rules, tuning)
    });
    if registered && !INSTALLED.swap(true, Ordering::AcqRel) {
        let base = gu_bindings::memory::text();
        install!(base, queue_hit);
        install!(base, difficulty);
        install!(base, poison_update);
        install!(base, poison_start);
        install!(base, buildup_decay);
        install!(base, enter_reaction);
        install!(base, capture_health);
        install!(base, capture_in_trap);
    }
    registered
}

pub(super) static SERVICE: ailments::Service = ailments::Service {
    register,
    allows_ground_hold,
};
