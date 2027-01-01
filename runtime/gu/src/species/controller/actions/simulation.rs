//! Actions owned by the simulation actor, not by an attack slot.
use super::super::ACTORS;
use super::{Active, Frame, MonsterContext, REACTION};
use crate::gu::{gu, read, set};
use gu_bindings::{combat::damage::HunterDamage, monster::hit::HunterHit, scene::Scene, stage};
use serde::Deserialize;

const REINFORCE: u32 = 21;
const RELOCATE: u32 = 22;
const WITHDRAW: u32 = 23;
const REINFORCE_QUEUED: u32 = 256;
const RELOCATE_REQUESTED: u32 = 512;
const WITHDRAW_REQUESTED: u32 = 1024;
const FLYING: u32 = 1;
const BLOCKED: u32 = 2;
const FLOOR: u32 = 4;
const PROBED: u32 = 8;
const HIT: u32 = 16;
const PROBE_FLOOR: u32 = 32;
const FLIGHT: u32 = 24;
const PROBE: u32 = 25;
const TARGET: u32 = 26;
const TAKEOFF: u32 = 1;
const HOVER: u32 = 3;
const LAND: u32 = 4;
// GU A23xx, A27C8, A2B10, A2E18, A30E4: buildup and current threshold, signed words.
pub(crate) const COUNTERS: [(u32, u32); 5] = [
    (23700, 23712),
    (23704, 23702),
    (23726, 23724),
    (23926, 23928),
    (23938, 23940),
];

#[repr(C)]
#[derive(Deserialize, Clone, Copy)]
#[serde(deny_unknown_fields)]
pub(crate) struct Flight {
    mode: u32,
    #[serde(default)]
    velocity: [f32; 3],
    #[serde(default)]
    radius: f32,
    #[serde(default)]
    relative: u32,
}

fn terrain(area: u32) -> Option<stage::TerrainProbe> {
    u8::try_from(area)
        .ok()
        .and_then(|a| stage::TerrainProbe::new(a, 2 | 16 | 32, 0))
}

fn floor(ctx: &MonsterContext<'_>, position: [f32; 3]) -> Option<f32> {
    ctx.character()
        .floor_at(position)
        .filter(|y| (-100_000.0..=1_000_000.).contains(y))
}

impl Flight {
    pub(crate) fn valid(self) -> bool {
        let [x, y, z] = self.velocity;
        (TAKEOFF..=LAND).contains(&self.mode)
            && self.relative <= 1
            && (0.0..=2048.).contains(&self.radius)
            && x * x + y * y + z * z <= 96. * 96.
            && (self.mode != TAKEOFF || y > 0.)
            && (self.mode != LAND || y < 0.)
            && (self.mode != HOVER || self.velocity == [0.; 3])
    }

    pub(crate) fn vertical_landing(self) -> bool {
        self.mode == LAND && self.velocity[0] == 0. && self.velocity[2] == 0.
    }

    /// Replaces graph root translation and V2 travel, never the GU terrain pass.
    pub(crate) fn step(self, ctx: &mut MonsterContext<'_>, f: Frame) -> bool {
        if !(f.delta > 0.) || !self.valid() {
            return false;
        }
        let from = f.position;
        ctx.set_local_motion([0.; 3], [0.; 3]);
        ctx.set_motion_position(from); // discard root motion even when the following sweep fails
        // A landing clip may continue for several ticks after touchdown.
        if !ctx.is_flying() && self.mode == LAND {
            return false;
        }
        let Some(probe) = terrain(f.area) else {
            return true;
        };
        let delta = self.velocity.map(|v| v * f.delta);
        let mut next = if self.relative == 1 {
            gu_bindings::geometry::world_offset(
                from,
                gu_bindings::geometry::Angle::from_units(ctx.yaw()),
                delta,
            )
        } else {
            core::array::from_fn(|i| from[i] + delta[i])
        };
        if !next.iter().chain(&from).all(|p| p.abs() <= 1_000_000.)
            || (!ctx.is_flying() && self.mode != TAKEOFF)
        {
            return true;
        }
        let mut at_floor = false;
        if self.velocity[1] < 0. {
            let Some(ground) = floor(ctx, [next[0], from[1], next[2]]) else {
                return true;
            };
            if ground > from[1] {
                return true;
            }
            if next[1] <= ground {
                next[1] = ground;
                at_floor = true;
            }
        }
        // A floor contact at the end of a landing segment is not an obstruction.
        if next != from
            && let Some(hit) = stage::trace_segment(f.area as u8, from, next, 2 | 16 | 32, 0)
            && !(at_floor
                && self.mode == LAND
                && (0..3).all(|i| (hit.position[i] - next[i]).abs() < 0.5))
        {
            return true;
        }
        if at_floor && self.mode != LAND {
            return true;
        }
        if self.radius > 0. {
            // The root is at the feet. Clear flat floor contact but keep wings and ceilings in the sweep.
            let center = |[x, y, z]: [f32; 3]| [x, y + self.radius + 0.5, z];
            let start = center(from);
            if probe.sweep(start, start, self.radius).is_some()
                || (next != from && probe.sweep(start, center(next), self.radius).is_some())
            {
                return true;
            }
        }
        if !ctx.is_flying() && (!ctx.take_off(0.) || !ctx.is_flying()) {
            return true;
        }
        ctx.set_motion_position(next);
        if self.mode == LAND && ctx.check_landing(0.) {
            if ctx.set_flying(false) && !ctx.is_flying() {
                return false;
            }
            ctx.set_motion_position(from);
            return true;
        }
        if at_floor {
            ctx.set_motion_position(from);
        }
        at_floor
    }
}

#[repr(C)]
#[derive(Clone, Copy)]
pub(super) struct Vitals {
    hp: u32,
    attack: f32,
    defense: f32,
    min_hp: u32,
}
#[repr(C)]
#[derive(Clone, Copy)]
pub(super) struct Follow {
    species: u32,
    set_id: u32,
    revision: u32,
    joint: u32,
    mirror_hp: u32,
}
#[repr(C)]
#[derive(Default, Clone, Copy)]
struct Member {
    species: u32,
    set_id: u32,
    revision: u32,
    slot: u32,
    area: u32,
    hp: u32,
    max_hp: u32,
    action: u32,
    local: u32,
    position: [f32; 3],
}
#[repr(C)]
#[derive(Default, Clone, Copy)]
struct Contact {
    kind: u32,
    hunter: u32,
    part: u32,
    amount: u32,
    hitzone: u32,
    serial: u32,
    reaction: u32,
    position: [f32; 3],
}
#[repr(C)]
#[derive(Default)]
pub(super) struct World {
    size: u32,
    version: u32,
    instance: u32,
    pub(super) flags: u32,
    set_id: u32,
    revision: u32,
    target: u32,
    hunters: u32,
    airborne: u32,
    detected: u32,
    terrain: u32,
    count: u32,
    event_count: u32,
    dropped: u32,
    ailments: u32,
    palicos: u32,
    target_kind: u32,
    ground: f32,
    floor: f32,
    probe_floor: f32,
    point: [f32; 3],
    hunter: [[f32; 3]; 4],
    roster: [Member; 10],
    events: [Contact; 16],
    palico: [[f32; 3]; 4],
    buildup: [i32; 5],
    threshold: [i32; 5],
    poison_elapsed: f32,
    ailment_frames: f32,
}

impl World {
    pub(super) fn observe(&mut self, ctx: &MonsterContext<'_>, f: Frame, status: u32) {
        self.size = size_of::<Self>() as u32;
        self.version = 1;
        self.instance = f.instance;
        self.set_id = ctx.spawn().set_id.into();
        self.revision = ctx.spawn().revision.into();
        self.ground = ctx.ground_height();
        if ctx.is_flying() {
            self.flags |= FLYING;
        }
        if terrain(f.area).is_some()
            && let Some(y) = floor(ctx, f.position)
        {
            self.flags |= FLOOR;
            self.floor = y;
        }
        (self.target_kind, self.target) = if let Some(i) = ctx.primary_hunter() {
            (1, i.into())
        } else if let Some(i) = ctx.primary_palico() {
            (2, i.into())
        } else {
            (0, 255)
        };
        self.detected = ctx.detected_hunters().into();
        let airborne = ctx.airborne_hunters();
        for (i, target) in ctx.hunters_in_area().into_iter().enumerate() {
            if let Some(p) = ctx.palico_position(i as u8) {
                self.palicos |= 1 << i;
                self.palico[i] = p;
            }
            if let Some(p) = target {
                self.hunters |= 1 << i;
                self.hunter[i] = p;
                if airborne[i].is_some() {
                    self.airborne |= 1 << i;
                }
            }
        }
        if let Some(Scene::Quest(q)) = Scene::current() {
            for (dst, m) in self.roster.iter_mut().zip(q.monsters()) {
                let (hp, max_hp) = m.health();
                let action = m.current_action();
                *dst = Member {
                    species: m.kind().0.into(),
                    set_id: m.spawn().set_id.into(),
                    revision: m.spawn().revision.into(),
                    slot: m.local_slot().into(),
                    area: m.area().into(),
                    hp,
                    max_hp,
                    action: (u32::from(action.group) << 8) | u32::from(action.slot),
                    local: m.locally_owned().into(),
                    position: m.position(),
                };
                self.count += 1;
            }
        }
        // Same live status counters as monster_ailments; never expose the address.
        unsafe {
            self.ailments = read::<u8>(status, 24072).into();
            self.buildup = COUNTERS.map(|(at, _)| read::<i16>(status, at).into());
            self.threshold = COUNTERS.map(|(_, at)| read::<i16>(status, at).into());
            self.poison_elapsed = read(status, 23720);
            self.ailment_frames = ctx.ailment_frames();
        }
    }

    pub(super) fn allow_sync(&mut self) {
        self.flags |= 128;
    }
    pub(super) fn replica(&mut self, slot: u32, phase: u32, state: u32, position: [f32; 3]) {
        self.push(Contact {
            kind: 5,
            hunter: 255,
            part: slot,
            amount: 0,
            hitzone: 255,
            serial: phase,
            reaction: state,
            position,
        });
    }

    fn push(&mut self, event: Contact) {
        if let Some(slot) = self.events.get_mut(self.event_count as usize) {
            *slot = event;
            self.event_count += 1;
        } else {
            self.dropped = self.dropped.saturating_add(1);
        }
    }
}

pub(crate) fn install() {
    use core::sync::atomic::{AtomicBool, Ordering};
    static INSTALLED: AtomicBool = AtomicBool::new(false);
    if !INSTALLED.swap(true, Ordering::AcqRel) {
        install!(gu_bindings::memory::text(), settle);
    }
}

// Only a live independent parent of this mod may receive a child's HP loss.
fn relay_target(parent: &MonsterContext<'_>, owner: u32, max: u32) -> Option<(u32, u32)> {
    let actor = parent.actor_address();
    let status = unsafe { read::<u32>(actor, 5160) };
    ACTORS.with(|all| {
        let s = all.get(&actor)?;
        let a = s.actions.as_ref()?;
        if s.owner != owner
            || s.suspended
            || s.spawn != parent.spawn()
            || s.status != status
            || a.following
            || parent.health().1 != max
            || parent.current_action().group == 11
        {
            return None;
        }
        let ratio = unsafe { read::<f32>(status, 896) };
        if !(0.0..=1.0).contains(&ratio) {
            return None;
        }
        // Keep the final blow and the quest's death/reward sequence on the parent.
        let floor = a.min_hp.max((ratio * max as f32) as u32).max(1);
        Some((s.frame.instance, floor))
    })
}

// 97DDC clamps poison and accumulated damage using trunc(max_hp * status[896]).
// Scope the requested floor to this settlement only; never weaken a quest's floor.
gu_hook! { 0x97ddc,
unsafe fn settle(actor: u32) -> u32 {
    if !gu_bindings::service::on_game_thread() { return original!(actor); }
    let Some(ctx) = (unsafe { MonsterContext::from_raw(actor) }) else { return original!(actor) };
    let spawn = ctx.spawn();
    let status = unsafe { read::<u32>(actor, 5160) };
    let extra = crate::monster::rm::ops::group_floor(&ctx);
    let Some((mut min_hp, relay, owner)) = ACTORS.with(|all| {
        let s = all.get(&actor)?;
        if s.status != status || s.spawn != spawn || !ctx.locally_owned() { return None; }
        let active = s.actions.as_ref()?;
        Some((active.min_hp, active.relay, s.owner))
    }).or_else(|| extra.map(|floor| (floor, None, 0))) else { return original!(actor) };
    min_hp = min_hp.max(extra.unwrap_or(0));
    let (before, max) = ctx.health();
    let parent = || {
        let (slot, spawn, instance) = relay?;
        let (_, parent) = ctx.parent_pose(slot, spawn, 255)?;
        let (id, floor) = relay_target(&parent, owner, max)?;
        (id == instance).then_some((parent, floor))
    };
    if let Some((_, floor)) = parent() {
        min_hp = min_hp.max(floor);
    }
    let old = unsafe { read::<f32>(status, 896) };
    let floor = min_hp.min(before).min(max);
    let mut ratio = floor as f32 / max.max(1) as f32;
    if ratio * (max as f32) < floor as f32 {
        ratio = f32::from_bits(ratio.to_bits() + 1);
    }
    let guarded = floor > 0 && ratio > old;
    if guarded { unsafe { set(status, 896, ratio) } }
    let result = original!(actor);
    if unsafe { read::<u32>(actor, 5160) } == status && ctx.spawn() == spawn {
        if guarded && unsafe { read::<f32>(status, 896) } == ratio {
            unsafe { set(status, 896, old) };
        }
        let amount = before.saturating_sub(ctx.health().0);
        crate::monster::rm::ops::settled(&ctx, amount);
        if amount > 0 {
            if let Some((mut peer, floor)) = parent() {
                let hp = peer.health().0;
                peer.set_health(hp.saturating_sub(amount).max(floor.min(hp)));
            }
            record(&ctx, Contact {
                kind: 4, hunter: 255, part: 255, hitzone: 255, amount, ..Contact::default()
            });
        }
    }
    result
}}

fn record(ctx: &MonsterContext<'_>, mut event: Contact) -> Option<[u32; 3]> {
    let actor = ctx.actor_address();
    let area = u32::from(ctx.character().area());
    let status = unsafe { read::<u32>(actor, 0x1428) };
    let spawn = ctx.spawn();
    ACTORS.with(|all| {
        let state = all.get_mut(&actor)?;
        if state.status != status || state.spawn != spawn {
            return None;
        }
        let active = state.actions.as_mut()?;
        // Share the accepted-damage path. The totals remain complete even
        // when the bounded event queue has to drop individual records.
        if event.kind == 1 && active.updated && !state.suspended && state.frame.area == area {
            active.packet.combat.credit(event.part, event.amount);
        }
        // Older controllers expect the original sentinel on projectile hits.
        if event.kind == 3 && !active.report_rows {
            event.hitzone = 255;
        }
        active.packet.world.push(event);
        active.impact
    })
}

pub(crate) fn incoming(ctx: &MonsterContext<'_>, part: u8, amount: u32, hit: Option<HunterDamage>) {
    record(
        ctx,
        Contact {
            kind: 1,
            hunter: hit.map_or(255, |h| h.hunter_slot.into()),
            part: part.into(),
            amount,
            hitzone: hit.map_or(255, |h| h.hitzone.into()),
            position: hit.map_or([0.; 3], |h| h.position),
            ..Contact::default()
        },
    );
}

pub(crate) fn outgoing(ctx: &MonsterContext<'_>, hit: &mut HunterHit<'_>) {
    let row = hit.explicit_contact_row();
    let impact = record(
        ctx,
        Contact {
            kind: if row.is_some() { 3 } else { 2 },
            hunter: unsafe { read::<u8>(hit.hunter().actor_address(), 4177) }.into(),
            part: 255,
            amount: hit.hit_power().into(),
            hitzone: row.map_or(255, u32::from),
            serial: hit.hit_serial().into(),
            reaction: hit.reaction().into(),
            position: hit.hunter_position(),
        },
    );
    if let Some([stun, thunder, reaction]) = impact {
        hit.set_stun(hit.stun().saturating_add(stun as i16));
        hit.set_thunder(hit.thunder().saturating_add(thunder as i16));
        if let Ok(v) = u8::try_from(reaction) {
            hit.set_reaction(v);
        }
    }
}

pub(crate) fn solo_quest(ctx: &MonsterContext<'_>, area: u32) -> bool {
    use gu_bindings::hunter::party::Roster;
    // The native reinforcement queue also calls the network manager, even offline.
    if unsafe { read::<u32>(gu_bindings::memory::text(), 0x18843f0) == 0 || crate::gu::online() } {
        return false;
    }
    let Some(party) = (unsafe { Roster::current() }) else {
        return false;
    };
    party.find(party.local()).is_some()
        && party.iter().count() == 1
        && (1..u32::from(stage::MAX_STAGE_AREAS)).contains(&area)
        && ctx.spawn().set_id != u16::MAX
        && MonsterContext::live_owner(ctx.actor_address(), ctx.spawn())
        && matches!(Scene::current(), Some(Scene::Quest(q)) if u32::from(q.area()) == area)
}

// GU 6A4D8 reserves a dormant quest row. Match the native current-area and set-type filters.
pub(crate) fn reinforce_at(
    ctx: &MonsterContext<'_>,
    [species, set_type, limit]: [u32; 3],
    at: Option<[f32; 3]>,
) -> Option<u16> {
    let parent = u32::from(ctx.spawn().set_id);
    let area = u32::from(ctx.character().area());
    if !(0x0001..0x2000).contains(&species)
        || species < 0x1000 && limit != 1
        || species & 255 == 0
        || set_type > 255
        || !(1..=3).contains(&limit)
    {
        return None;
    }
    unsafe {
        let mgr: u32 = read(gu_bindings::memory::text(), 0x1851fe0);
        if mgr == 0 || read::<u8>(mgr, 9620) != 0 {
            return None;
        }
        let mut vacancy = None;
        for i in 0..10 {
            let slot = mgr + 80 + i * 48;
            if read::<u8>(slot, 10) == 0 {
                vacancy.get_or_insert(slot);
            } else if u32::from(read::<u16>(slot, 0)) == parent {
                return None;
            }
        }
        let slot = vacancy?;
        // Only use a summon row (+15 = 3). Never consume the first match if it belongs to a quest wave.
        let row = (0..64).map(|i| mgr + 4624 + 76 * i).find(|&r| {
            read::<u8>(r, 8) != 0
                && read::<u8>(r, 11) == 1
                && u32::from(read::<u16>(r, 4)) == species
                && u32::from(read::<u8>(r, 10)) == set_type
                && u32::from(read::<u8>(r, 13)) == area
        });
        if row.is_none_or(|r| read::<u8>(r, 15) != 3 || read::<u16>(r, 6) == u16::MAX) {
            return None;
        }
        // Guard before subtracting: GU only tests for zero, not a negative remaining quota.
        let kind = gu_bindings::monster::MonsterKind(species as u16);
        if !crate::species::can_summon(kind) {
            return None;
        }
        // Match GU's own 6B3FC call, including the registered species' alert override.
        let group = gu!(0x6b3fc, mgr, species) & 1;
        let flags = if at.is_some() { 11 } else { 9 };
        let point = at.as_ref().map_or(0, |p| p.as_ptr() as u32);
        if gu!(0x6a960, mgr, parent, area, flags, group) >= limit {
            return None;
        }
        gu!(
            0x6a4d8, mgr, parent, species, set_type, area, 255, 1, limit, flags, 255, point, 0
        );
        (read::<u8>(slot, 10) == 1 && u32::from(read::<u16>(slot, 4)) == species)
            .then(|| read(slot, 2))
    }
}

// Group 12:255 lets GU A6BB8 retire an owned summon without a lethal hit or kill credit.
pub(crate) fn withdraw(
    ctx: &MonsterContext<'_>,
    slot: u8,
    spawn: gu_bindings::entity::MonsterSpawn,
) -> bool {
    if spawn.kind & 0xf000 != 0x1000 || spawn.set_id == u16::MAX {
        return false;
    }
    let Some((_, child)) = ctx.parent_pose(slot, spawn, 255) else {
        return false;
    };
    if !matches!(child.current_action().group, 1 | 3) || child.is_flying() {
        return false;
    }
    let actor = child.actor_address();
    unsafe {
        let status: u32 = read(actor, 5160);
        if read::<u8>(status, 23735) != 3
            || read::<u16>(status, 23752) != ctx.spawn().set_id
            || read::<u8>(status, 424) & 1 != 0
            || read::<u8>(status, 23755) != 0
            || read::<u8>(status, 23745) != 0
            || read::<u32>(gu_bindings::memory::text(), 0x188ae38) == 0
        {
            return false;
        }
        gu!(0x76a10, actor, 12, 255);
    }
    child.current_action() == gu_bindings::monster::ActionId::new(12, 255)
}

impl Active {
    // 0..3 hunter, 4 deliberately no target, 5..8 Palico. Re-resolve after every roster change.
    pub(crate) fn locked(
        &mut self,
        ctx: &mut MonsterContext<'_>,
        hunters: &[Option<[f32; 3]>; 4],
    ) -> Option<usize> {
        match self.target? {
            i @ 0..=3 if hunters[i].is_some() => {
                if ctx.primary_hunter() != Some(i as u8) {
                    ctx.track_hunter(i as u8);
                }
            }
            4 => ctx.clear_primary_target(),
            i @ 5..=8 if ctx.track_palico((i - 5) as u8).is_some() => {}
            _ => {
                ctx.clear_primary_target();
                self.target = None;
            }
        }
        self.target
    }
    pub(crate) fn blocked(&mut self, yes: bool) {
        if yes {
            self.packet.world.flags |= BLOCKED;
        }
    }
    pub(crate) fn flight(&self) -> Option<Flight> {
        if !self.updated {
            return None;
        }
        self.packet.commands[..self.packet.count as usize]
            .iter()
            .find(|c| c.kind == FLIGHT)
            .map(|c| unsafe { c.data.flight })
    }
    pub(crate) fn apply_world(
        &mut self,
        ctx: &mut MonsterContext<'_>,
        f: Frame,
        zones: &'static [[u8; 10]],
        status: u32,
        owner: u32,
    ) {
        if !self.updated {
            return;
        }
        let w = &mut self.packet.world;
        for c in &self.packet.commands[..self.packet.count as usize] {
            if c.kind == PROBE {
                if terrain(f.area).is_none() {
                    w.flags |= BLOCKED;
                    continue;
                }
                let [from, to] = unsafe { c.data.probe };
                w.flags |= PROBED;
                w.point = to;
                if let Some(hit) = stage::trace_segment(f.area as u8, from, to, 2 | 16 | 32, 0) {
                    w.flags |= HIT;
                    w.point = hit.position;
                    w.terrain = hit.kind;
                }
                if let Some(y) = floor(ctx, to) {
                    w.flags |= PROBE_FLOOR;
                    w.probe_floor = y;
                }
                continue;
            }
            if c.kind <= super::TRAP_BONUS || !(f.delta > 0.) {
                continue;
            }
            // Host validated the command kind, slot and payload. The counters
            // are the same signed 16-bit actor-local values read by View V2.
            let [a, b, _] = unsafe { c.data.words };
            match c.kind {
                REINFORCE | RELOCATE | WITHDRAW
                    if f.flags & REACTION == 0 && solo_quest(ctx, f.area) =>
                {
                    if c.kind == REINFORCE {
                        if unsafe { c.data.words[0] } >= 0x1001
                            && reinforce_at(ctx, unsafe { c.data.words }, None).is_some()
                        {
                            w.flags |= REINFORCE_QUEUED;
                        }
                        continue;
                    }
                    let [kind, set_id, revision] = unsafe { c.data.words };
                    let spawn = gu_bindings::entity::MonsterSpawn {
                        kind: kind as u16,
                        set_id: set_id as u16,
                        revision: revision as u8,
                    };
                    if c.kind == WITHDRAW {
                        if withdraw(ctx, c.slot as u8, spawn) {
                            w.flags |= WITHDRAW_REQUESTED;
                        }
                        continue;
                    }
                    let area = unsafe { c.data.relocate[3] };
                    let allowed = super::super::CONTROLLERS.with(|list| {
                        list.get(&gu_bindings::monster::MonsterKind(spawn.kind)).is_none_or(|(target, _)| {
                            target.stock_slots.is_some() || target.preserve_area && spawn == ctx.spawn()
                        })
                    });
                    if allowed && ctx.request_area(c.slot as u8, spawn, area as u8) {
                        w.flags |= RELOCATE_REQUESTED;
                    }
                }
                TARGET if f.flags & REACTION == 0 => {
                    self.target = match a {
                        1 => {
                            ctx.track_hunter(b as u8);
                            Some(b as usize)
                        }
                        2 => {
                            ctx.clear_primary_target();
                            Some(4)
                        }
                        3 => ctx.track_palico(b as u8).map(|_| b as usize + 5),
                        _ => None,
                    };
                }
                10 => ctx.add_hunter_threat(c.slot as u8, a as i32),
                11 => {
                    let v = unsafe { c.data.vitals };
                    self.min_hp = v.min_hp;
                    if v.hp != 0 && ctx.health().0 != 0 {
                        ctx.set_health(v.hp);
                    }
                    if v.attack > 0. {
                        ctx.set_contact_rates(v.attack, v.defense);
                    }
                }
                12 if c.slot < 8 => unsafe {
                    if a > 0 {
                        set(status, 958 + 12 * c.slot, a as i16);
                    }
                    if b > 0 {
                        set(status, 960 + 12 * c.slot, b as i16);
                    }
                },
                13 => {
                    if let Some(row) = zones.get(a as usize) {
                        ctx.set_static_hit_zone(c.slot as u8, row);
                    }
                }
                14 if c.slot == 6 => {
                    // Native recovery advances resistance and clears the elapsed timer.
                    let actor = ctx.actor_address();
                    if unsafe { read::<u8>(status, 24072) } & 2 != 0
                        && unsafe { read::<u32>(actor, 30188) } != 0
                    {
                        unsafe { gu!(0xa257c, actor) };
                    }
                }
                14 if c.slot == 7 => ctx.set_flash_frames(a as f32),
                14 if c.slot == 8 && ctx.trap_frames() > 0. => ctx.set_trap_frames(a as f32),
                14 if c.slot > 0 => {
                    if let Some(&(meter, limit)) = COUNTERS.get(c.slot as usize - 1) {
                        unsafe {
                            set(status, meter, b as i16);
                            if c.data.words[2] != 0 {
                                set(status, limit, c.data.words[2] as i16);
                            }
                        }
                    }
                }
                14 if unsafe { read::<u8>(status, 24072) } & (1 | 4 | 16) != 0 => {
                    if a == 0 {
                        ctx.finish_timed_ailment();
                    } else {
                        ctx.set_ailment_frames(a as f32);
                    }
                }
                15 if f.flags & REACTION == 0 => self.impact = Some(unsafe { c.data.words }),
                17 if f.flags & REACTION == 0 && (1..50).contains(&c.slot) => {
                    let area = f.area as u8;
                    let id = c.slot as u8;
                    if area < stage::MAX_STAGE_AREAS
                        && let Some(Scene::Quest(q)) = Scene::current()
                        && area == q.area()
                        && a == u32::from(q.map_id().get())
                        && !stage::koware_is_broken(area, id)
                        && !stage::koware_is_triggered(area, id)
                        && stage::trigger_koware(area, id)
                    {
                        w.flags |= 64;
                    }
                }
                16 if f.flags & REACTION == 0 => {
                    let link = unsafe { c.data.follow };
                    let spawn = gu_bindings::entity::MonsterSpawn {
                        kind: link.species as u16,
                        set_id: link.set_id as u16,
                        revision: link.revision as u8,
                    };
                    let slot = c.slot as u8;
                    let Some((p, parent)) = ctx.parent_pose(slot, spawn, link.joint as u16) else {
                        w.flags |= BLOCKED;
                        continue;
                    };
                    let (hp, max) = parent.health();
                    let (current, capacity) = ctx.health();
                    if link.mirror_hp == 2 {
                        let Some((instance, _)) = relay_target(&parent, owner, capacity) else {
                            w.flags |= BLOCKED;
                            continue;
                        };
                        self.relay = Some((slot, spawn, instance));
                    }
                    ctx.set_local_motion([0.; 3], [0.; 3]);
                    ctx.set_motion_position(p);
                    if link.mirror_hp != 0 && current > 0 {
                        let scaled = u64::from(capacity) * u64::from(hp.min(max)) / u64::from(max);
                        let native = unsafe { read::<f32>(status, 896) } * capacity as f32;
                        ctx.set_health(
                            (scaled as u32)
                                .max(1)
                                .max((native as u32).max(self.min_hp).min(current)),
                        );
                    }
                    self.following = true;
                }
                _ => {}
            }
        }
    }
}
