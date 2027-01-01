//! Bounded monster motion graph for the common GU large actor.
//! State is per spawn. No registry lock is held across a GU or host call.
mod actions;
pub(crate) mod element;
mod field;
pub(crate) use field::preload;
pub(crate) mod manifest;
mod native;
mod observation;
mod replica;
mod stock;
pub(crate) use actions::{COUNTERS, Packet, filter_reaction};
use alloc::{boxed::Box, collections::BTreeMap, string::String, vec::Vec};
use core::sync::atomic::{AtomicU32, Ordering};
use gu_bindings::{
    geometry::{Angle, Bearing},
    monster::{
        self, ActionId, MonsterDefinition, MonsterEntity, MonsterKind, TransitionMode,
        behavior::BehaviorHooks,
        context::{AttackChannel, MonsterContext},
        hit::{CombatHooks, HunterHit},
        species::SpeciesDefinition,
    },
    sync::Shared,
};
pub(crate) use native::Exchange;
use native::notify_state;
use serde::Deserialize;
pub(crate) use stock::Override;

#[derive(Default, Deserialize)]
#[serde(deny_unknown_fields)]
pub(crate) struct Controller {
    initial: u16,
    slain: u16,
    jump_slain: Option<JumpSlain>,
    reaction: Option<u16>,
    air_reaction: Option<u16>,
    air_slain: Option<u16>,
    // Opt in explicitly so the original manifest rejects IDs >= 255 as before.
    #[serde(default)]
    wide_moves: bool,
    #[serde(default)]
    extended_moves: bool,
    #[serde(default, alias = "callback")]
    pub(crate) native: bool,
    #[serde(default)]
    trace: bool,
    #[serde(default)]
    pub(crate) sync: u16,
    #[serde(default)]
    sync_effects: bool,
    #[serde(default)]
    attack_rows: u16,
    #[serde(default)]
    directions: Vec<Direction>,
    #[serde(skip)]
    stock_slots: Option<Vec<u8>>,
    #[serde(default)]
    actions: bool,
    #[serde(default)]
    zones: Vec<[u8; 10]>,
    #[serde(default)]
    combat: bool,
    #[serde(default)]
    pose_joints: Vec<u8>,
    // (HDE row, expected total power, elemental share). The element
    // itself is carried by the live GU contact and still drives blights.
    #[serde(default)]
    elemental_damage: Vec<[u16; 3]>,
    observations: Option<observation::Request>,
    #[serde(default)]
    watch_joints: Vec<u8>,
    // Opt into continuous, contact-bound grip guidance with a hard time limit.
    grip_frames: Option<u16>,
    #[serde(default)]
    grip_pose: bool,
    #[serde(default)]
    grip_tracks: relink_gu::grip_track::Bank,
    // Stationary solo reactions never open a grip or grant movement authority.
    reaction_frames: Option<u16>,
    #[serde(default)]
    reaction_tracks: relink_gu::grip_track::Bank,
    gather: Option<field::Gather>,
    platform: Option<field::Zone>,
    #[serde(default)]
    platforms: Vec<field::Zone>,
    #[serde(default)]
    collisions: Vec<field::Surface>,
    carry: Option<field::Zone>,
    #[serde(default)]
    detachable_tail: bool,
    // Optional V2 lifecycle. A hunter returning from camp can see the
    // same uEnemy and status record again, without a new quest spawn.
    #[serde(default)]
    preserve_area: bool,
    encounter: Option<Encounter>,
    // Motion frame for GU's native leap onto a grounded large target.
    boarding_frame: Option<u16>,
    // GU's ordinary capture result has two terminal animations. The order
    // here is pitfall, then shock; absence preserves the V1 terminal pose.
    captured: Option<[u16; 2]>,
    #[serde(default)]
    rewards: Vec<Bonus>,
    moves: Vec<Move>,
    // Built once on the guest. Resolve sparse logical IDs without per-tick scans.
    #[serde(skip)]
    indices: Vec<u16>,
}

#[derive(Deserialize)]
#[serde(rename_all = "snake_case")]
enum Direction {
    Native,
    Owner(i16),
    Hunter(i16),
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Encounter {
    attack: f32,
    defense: f32,
    #[serde(default)]
    enraged_attack: Option<f32>,
    #[serde(default)]
    flash: Vec<u16>,
    #[serde(default)]
    pitfall: Vec<u16>,
    #[serde(default)]
    shock: Vec<u16>,
    // Fixed-rank initial threshold, increment per ride and ceiling.
    #[serde(default)]
    riding: Option<[u16; 3]>,
}

// Optional per-species capture and break rewards for fixed-rank content. Let
// the game roll its bonus slots and present them in the native results tab.
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Bonus {
    slot: u8,  // 0 capture, 1..=5 break slots
    parts: u8, // mask of DTT parts
    #[serde(default)]
    min_stage: Option<u8>,
    #[serde(default)]
    any_part: bool,
    items: Vec<[u16; 3]>, // chance, count, item
}

impl Encounter {
    fn valid(&self) -> bool {
        (0.01..=30.).contains(&self.attack)
            && self
                .enraged_attack
                .is_none_or(|v| (0.01..=30.).contains(&v))
            && (0.01..=8.).contains(&self.defense)
            && self.riding.is_none_or(|[first, step, cap]| {
                first != 0 && first <= cap && cap <= i16::MAX as u16 && step <= i16::MAX as u16
            })
            && [&self.flash, &self.pitfall, &self.shock]
                .into_iter()
                .all(|v| v.len() <= 20 && v.iter().all(|n| (1..=7200).contains(n)))
    }

    fn apply_rates(&self, ctx: &mut MonsterContext<'_>) {
        let attack = self
            .enraged_attack
            .filter(|_| ctx.is_enraged())
            .unwrap_or(self.attack);
        ctx.set_contact_rates(attack, self.defense);
    }

    fn apply(&self, ctx: &mut MonsterContext<'_>, s: &mut State) {
        self.apply_rates(ctx);
        if let Some(curve) = self.riding {
            ctx.set_riding_curve(curve);
        }
        // Only adjust a status GU has already accepted. The native countdown,
        // escape, immunity and capture branches remain authoritative.
        let counts = ctx.control_counts();
        let blind = ctx.flash_frames();
        let trapping = ctx.trap_frames() > 0.;
        for (i, curve) in [&self.flash, &self.pitfall, &self.shock]
            .into_iter()
            .enumerate()
        {
            if curve.is_empty() || counts[i] == 0 {
                continue;
            }
            let fresh = counts[i] != s.counts[i];
            if i == 0 {
                if blind <= 0. || (!fresh && blind <= s.flash_left + 0.5) {
                    continue;
                }
            } else if !trapping || !fresh {
                continue;
            }
            let use_no = s.uses[i].saturating_add(1).max(counts[i]);
            let index = usize::from(use_no - 1).min(curve.len() - 1);
            let duration = f32::from(curve[index]);
            s.uses[i] = use_no;
            if i == 0 {
                ctx.set_flash_frames(duration);
            } else {
                ctx.set_trap_frames(duration);
                s.shock = i == 2;
                s.trap_entry = true;
            }
        }
        s.counts = counts;
        s.flash_left = ctx.flash_frames();
        if !trapping {
            s.shock = false;
        }
    }
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct JumpSlain {
    #[serde(rename = "move")]
    movement: u16,
    impact: u16,
    gravity: f32,
    speed: f32,
}

// Accept the original triplet, or an ordered list when a recovery
// enters, leaves and re-enters a prone pose in one sequence.
#[derive(Deserialize)]
#[serde(untagged)]
enum SlainWindows {
    One([u16; 3]),
    Many(Vec<[u16; 3]>),
}

impl Move {
    fn slain_windows(&self) -> &[[u16; 3]] {
        match &self.on_slain {
            Some(SlainWindows::One(w)) => core::slice::from_ref(w),
            Some(SlainWindows::Many(ws)) => ws,
            None => &[],
        }
    }
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Move {
    id: u16,
    #[serde(skip)]
    terminal: bool,
    clip: u16,
    next: u16,
    #[serde(default)]
    first: u16,
    end: Option<u16>,
    speed: Option<f32>,
    blend: Option<f32>,
    interrupt: Option<u16>,
    // Half-open [loop, release) for timed, non-attacking reactions.
    sustain: Option<[u16; 2]>,
    // First impact pose after a controller-owned airborne reaction.
    impact: Option<u16>,
    // Mark an unskippable portion of the fall, even on early contact.
    impact_from: Option<u16>,
    // Only permit the pose's own LMT planar motion during a reaction/death.
    #[serde(default)]
    pose_track: bool,
    // If given, keep this stagger on the ground for the specified number of
    // simulation frames after the intro. Status and trap timers still take
    // precedence when the stagger has no authored minimum.
    hold_frames: Option<u16>,
    // A terminal fall for a particular pose, e.g. on the ground or in a pit.
    // [first sample (inclusive), end (exclusive), terminal motion ID]
    on_slain: Option<SlainWindows>,
    #[serde(default)]
    turn: f32,
    #[serde(default)]
    forward: f32,
    flight: Option<actions::Flight>,
    camera: Option<Camera>,
    #[serde(default)]
    track: bool,
    #[serde(default)]
    links: Vec<Link>,
    #[serde(default)]
    hits: Vec<Hit>,
    // [sample, fixed loss] while the local hunter is still held by this actor.
    #[serde(default)]
    grip_hits: Vec<[u16; 2]>,
    grip_slam: Option<Slam>,
    #[serde(default)]
    markers: Vec<Marker>,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Slam {
    at: u16,
    distance: u16,
    frames: u8,
    loss: u8,
    #[serde(default)]
    gravity: f32,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Link {
    to: u16,
    min: Option<f32>,
    max: Option<f32>,
    angle: Option<f32>,
    hp_le: Option<f32>,
    hp_gt: Option<f32>,
    target: Option<bool>,
    enraged: Option<bool>,
    flying: Option<bool>,
    blocked: Option<bool>,
    chance: Option<u8>,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Hit {
    row: u16,
    start: u16,
    stop: u16,
    #[serde(default)]
    channel: u8,
    // A nonzero strike keeps one GU hit serial while the geometry changes.
    #[serde(default)]
    strike: u8,
    #[serde(default)]
    carry: bool,
    // Disjoint variants can share one channel and time range. These are
    // the live actor's u16 collision gates, including GU's native tail bit.
    #[serde(default)]
    require_mask: u16,
    #[serde(default)]
    exclude_mask: u16,
    power: Option<u16>,
    reaction: Option<u8>,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Marker {
    at: u16,
    bit: u8,
}

#[derive(Default, Clone, Copy)]
#[repr(C)]
struct Frame {
    size: u32,
    version: u32,
    species: u32,
    instance: u32,
    flags: u32,
    area: u32,
    movement: u32,
    action: u32,
    hp: u32,
    max_hp: u32,
    broken_parts: u32,
    clip: u32,
    sample: f32,
    delta: f32,
    position: [f32; 3],
    target: [f32; 3],
    distance: f32,
    bearing: f32,
    yaw: f32,
    markers: u32,
    open_channels: u32,
    damage: u32,
}
const _: () = assert!(core::mem::size_of::<Frame>() == 104);

const ENTRY: u32 = 1;
const END: u32 = 2;
const TARGET: u32 = 4;
const DAMAGE: u32 = 8;
const ENRAGED: u32 = 16;
const REACTION: u32 = 32;
const SLAIN: u32 = 64;
const RETIRED: u32 = 128;
const AREA_CHANGED: u32 = 256;
const SPAWN: u32 = 512;
const SUSPEND: u32 = 1024;
const SEEK: u32 = 2048;
const CAPTURED: u32 = 4096;
const RIDING: u32 = 8192;
const REPLICA: u32 = 16384;

#[derive(Default)]
struct State {
    owner: u32,
    invalid: bool,
    suspended: bool,
    counts: [u8; 3],
    uses: [u8; 3],
    flash_left: f32,
    shock: bool,
    trap_entry: bool,
    status: u32,
    spawn: gu_bindings::entity::MonsterSpawn,
    frame: Frame,
    observed: observation::Previous,
    pose_entry: bool,
    clip_last: u16,
    before_seek: f32,
    // One-based window indices, zero for a closed channel.
    live: [u8; 2],
    strikes: [Option<(u8, u16)>; 2],
    handoff: Option<u16>,
    pose: Option<u16>,
    extended_move: Option<u16>,
    released: bool,
    held_frames: f32,
    impact_pending: bool,
    riding_frames: f32,
    riding_table: Option<u16>,
    // Damage in a group-64 reaction only qualifies if GU reported this
    // actor's own hit against the primary hunter in the same window.
    hit_hunter: u32,
    grip: native::Grip,
    jump: actions::Jump,
    field: field::Active,
    actions: Option<Box<actions::Active>>,
    terminal_pose: Option<Box<actions::Packet>>,
    flying: bool,
    fall_overrun: f32,
    stock_choice: Option<u8>,
    camera: Option<Camera>,
}
static CONTROLLERS: Shared<BTreeMap<MonsterKind, (&'static Controller, u32)>> =
    Shared::new(BTreeMap::new());
static ACTORS: Shared<BTreeMap<u32, State>> = Shared::new(BTreeMap::new());
static SERIAL: AtomicU32 = AtomicU32::new(1);

pub(crate) const CONTACTS: CombatHooks = CombatHooks {
    shared_hit: true,
    allow_secondary: None,
    break_flinch: None,
    allow_death: None,
    painted: None,
    before_ailments: None,
    reaction: None,
};

pub(crate) fn has_graph(kind: MonsterKind) -> bool {
    CONTROLLERS.with(|all| all.get(&kind).is_some_and(|(c, _)| c.stock_slots.is_none()))
}

impl Controller {
    pub(crate) fn install(mut self, species: SpeciesDefinition, owner: u32, shared_hit: bool) -> Result<(), String> {
        static TICKS: BehaviorHooks = BehaviorHooks {
            on_action_tick: Some(update_controller),
            ..BehaviorHooks::EMPTY
        };
        const REPORTS: CombatHooks = CombatHooks {
            reaction: Some(actions::reaction),
            ..CONTACTS
        };
        // Reuse the existing exact-species dispatch, shared hit acceptance
        // and destruction observer. No second hooks on the GU update path.
        let id = species.id;
        self.install_field()?;
        if self.actions {
            actions::install();
            crate::monster::damage::enable();
            if self.grip_pose || self.reaction_frames.is_some() {
                actions::install_grip_pose();
            }
        }
        let mut entity = MonsterEntity::new(Box::leak(Box::new(species)));
        entity.hooks = Some(&TICKS);
        entity.combat = match (shared_hit, self.combat) {
            (true, true) => Some(&REPORTS),
            (true, false) => Some(&CONTACTS),
            (false, true) => Some(&CombatHooks { shared_hit: false, ..REPORTS }),
            (false, false) => None,
        };
        if self.sync != 0 {
            entity.replication = Some(monster::Replication::Checked(&replica::CODEC));
        }
        if !self.directions.is_empty() {
            use monster::direction::AttackDirection;
            let rows: Vec<_> = self
                .directions
                .drain(..)
                .map(|v| match v {
                    Direction::Native => AttackDirection::Native,
                    Direction::Owner(offset) => AttackDirection::OwnerAtSpawn(offset),
                    Direction::Hunter(offset) => AttackDirection::RelativeToHunter(offset),
                })
                .collect();
            entity.directions = Some(Box::leak(rows.into_boxed_slice()));
        }
        if self.native {
            entity.on_hunter_hit = Some(confirmed_hit);
        }
        monster::register(&MonsterDefinition {
            entities: Box::leak(Box::new([entity])),
            on_destroy: Some(retire),
        })
        .map_err(|err| alloc::format!("controller {}: {err:?}", id.get()))?;
        if !self.elemental_damage.is_empty() {
            element::install(id);
        }
        let owner = if self.native { owner } else { 0 };
        CONTROLLERS.with(|list| list.insert(id, (Box::leak(Box::new(self)), owner)));
        Ok(())
    }

    fn node(&self, id: u16) -> Option<&Move> {
        self.moves
            .get(usize::from(*self.indices.get(usize::from(id))?))
    }

    fn selectable(&self, id: u16) -> bool {
        self.node(id).is_some_and(|m| !m.terminal)
    }

    fn transition(&self, ctx: &mut MonsterContext<'_>, s: &mut State, id: u16) {
        // Slot FF belongs to GU. Reuse FE as the physical action for
        // extended IDs; keep the actual logical clip on this actor. A
        // chain between two such clips restarts the current GU action.
        if id >= 126 {
            s.extended_move = Some(id);
        }
        let next = move_action(id);
        if ctx.current_action() == next {
            ctx.restart_motion_sequence();
        } else {
            ctx.request_action(next, TransitionMode::Force);
        }
    }
}

fn move_action(id: u16) -> ActionId {
    ActionId::new(3, 128 + id.min(126) as u8)
}

impl Link {
    fn matches(&self, f: &Frame, ctx: &MonsterContext<'_>, index: usize, blocked: bool) -> bool {
        let target = f.flags & TARGET != 0;
        let hp = f.hp as f32 / f.max_hp.max(1) as f32;
        self.target.is_none_or(|x| x == target)
            && self.min.is_none_or(|v| target && f.distance >= v)
            && self.max.is_none_or(|v| target && f.distance <= v)
            && self.angle.is_none_or(|v| target && f.bearing.abs() <= v)
            && self.hp_le.is_none_or(|v| hp <= v)
            && self.hp_gt.is_none_or(|v| hp > v)
            && self.blocked.is_none_or(|yes| yes == blocked)
            && self.flying.is_none_or(|yes| yes == ctx.is_flying())
            && self.enraged.is_none_or(|v| v == (f.flags & ENRAGED != 0))
            && self
                .chance
                .is_none_or(|p| ctx.action_roll(index as u32) % 100 < u32::from(p))
    }
}

#[repr(C)]
#[derive(Deserialize, Clone, Copy)]
#[serde(deny_unknown_fields)]
pub(crate) struct Camera {
    pub weight: f32,
    #[serde(default)]
    pub height: f32,
    #[serde(default)]
    pub fov: f32,
    #[serde(default)]
    pub radius: f32,
}

impl Camera {
    fn valid(self) -> bool {
        self.weight > 0.
            && self.weight <= 1.
            && (-2048.0..=2048.).contains(&self.height)
            && (self.fov == 0. || (15.0..=110.).contains(&self.fov))
            && (self.radius == 0. || (10.0..=4000.).contains(&self.radius))
    }
}

// Select a single shot from the local area, independent of update or pointer order.
pub(crate) fn camera(actor: u32) -> Option<(Camera, [f32; 3])> {
    if actor == 0
        || !gu_bindings::service::on_game_thread()
        || !ACTORS.with(|a| a.values().any(|s| s.camera.is_some()))
    {
        return None;
    }
    let hunter = unsafe { gu_bindings::hunter::Hunter::local() }?;
    if hunter.actor_address() != actor || !hunter.is_quest() {
        return None;
    }
    let area = u32::from(hunter.area());
    ACTORS.with(|a| {
        let s = a
            .values()
            .filter(|s| s.camera.is_some() && !s.suspended && s.frame.area == area)
            .min_by_key(|s| s.frame.instance)?;
        let mut p = s.frame.position;
        let shot = s.camera?;
        p[1] += shot.height;
        (shot.valid() && p.iter().all(|v| v.abs() <= 1_000_000.)).then_some((shot, p))
    })
}

impl State {
    fn move_air(&mut self, ctx: &mut MonsterContext<'_>, graph: Option<actions::Flight>) -> bool {
        if self.actions.as_ref().is_some_and(|a| !a.updated) {
            self.land(ctx);
            return false;
        }
        if self.actions.as_ref().is_some_and(|a| a.following) {
            return false;
        }
        // Only a validated graph descent may move a falling or dying actor.
        let flight = if self.frame.flags & (SLAIN | REACTION) != 0 {
            if !self.flying || self.frame.flags & END != 0 || graph.is_none() {
                self.land(ctx);
                return false;
            }
            graph
        } else {
            self.actions.as_ref().and_then(|a| a.flight()).or(graph)
        };
        let Some(flight) = flight else {
            return false;
        };
        let was_airborne = ctx.is_flying();
        let blocked = flight.step(ctx, self.frame);
        if let Some(a) = &mut self.actions {
            a.blocked(blocked);
        }
        // Don't claim or forcibly land a stock actor that took off by itself.
        self.flying = ctx.is_flying() && (self.flying || !was_airborne);
        blocked
    }

    fn land(&mut self, ctx: &mut MonsterContext<'_>) {
        if self.flying && ctx.locally_owned() && ctx.set_flying(false) && !ctx.is_flying() {
            self.flying = false;
        }
    }
}

pub(crate) use actions::{body_pass, incoming};
pub(crate) use actions::{enable_settlements, reinforce_at, solo_quest, withdraw};

fn retire_state(mut s: State) {
    s.actions = None;
    s.field.clear();
    notify_state(&s, RETIRED);
}

extern "C" fn retire(actor: u32) {
    replica::retire(actor);
    if let Some(state) = ACTORS.with(|a| a.remove(&actor)) {
        retire_state(state);
    }
}

extern "C" fn confirmed_hit(ctx: &MonsterContext<'_>, hit: &mut HunterHit<'_>) {
    if !gu_bindings::service::on_game_thread() || !ctx.locally_owned() {
        return;
    }
    actions::outgoing(ctx, hit);
    // A projectile can arrive during a later grab window. Only a motion
    // channel hit may grant the carry token or set the local hit observation.
    if hit.is_explicit_contact() {
        return;
    }
    let actor = ctx.actor_address();
    let hunter = hit.hunter().actor_address();
    ACTORS.with(|all| {
        if let Some(s) = all.get_mut(&actor)
            && !s.suspended
            && s.frame.open_channels != 0
        {
            s.hit_hunter = hunter;
        }
    });
}

// A handoff retires the old cursor, contacts and field nodes before the direct
// driver can write. Resuming creates a fresh graph instance, never a stale pose.
pub(crate) fn yield_graph(ctx: &mut MonsterContext<'_>, owner: u32) -> bool {
    if !CONTROLLERS.with(|all| {
        all.get(&ctx.kind()).is_some_and(|(c, o)| {
            (*o == owner || !c.native) && c.stock_slots.is_none() && c.sync == 0
        })
    }) {
        return false;
    }
    let actor = ctx.actor_address();
    if let Some(mut s) = ACTORS.with(|all| all.remove(&actor)) {
        s.land(ctx);
        if let Some(previous) = s.riding_table.take() {
            ctx.leave_riding_table(previous);
        }
        s.jump.reset(ctx);
        retire_state(s);
    }
    ctx.close_attacks();
    ctx.restart_motion_sequence();
    true
}

unsafe extern "C" fn update_controller(ctx: &mut MonsterContext<'_>, _: ActionId) {
    if crate::monster::rm::ops::direct_mode(ctx) {
        return;
    }
    let actor = ctx.actor_address();
    let kind = ctx.kind();
    let Some((c, owner)) = CONTROLLERS.with(|list| list.get(&kind).copied()) else {
        return;
    };
    // Move the carry token out of the map: its destructor can call GU.
    let mut s = ACTORS
        .with(|a| a.get_mut(&actor).map(core::mem::take))
        .unwrap_or_default();
    let status = unsafe { crate::gu::read::<u32>(actor, 0x1428) };
    if (s.frame.instance != 0 || s.invalid) && (s.spawn != ctx.spawn() || s.status != status) {
        ACTORS.with(|a| a.remove(&actor));
        retire_state(s);
        s = State::default();
    }
    s.status = status;
    s.spawn = ctx.spawn();
    let available = ctx.in_active_area() && ctx.character().has_model();
    if c.sync != 0 {
        replica::refresh(ctx, available);
    }
    if !available && s.flying {
        s.land(ctx);
    }
    if !available && c.preserve_area && s.frame.instance != 0 && ctx.locally_owned() {
        if !s.suspended {
            if c.stock_slots.is_none() {
                ctx.close_attacks();
            }
            s.live = [0; 2];
            if let Some(previous) = s.riding_table.take() {
                ctx.leave_riding_table(previous);
            }
            s.grip = native::Grip::default();
            s.jump.reset(ctx);
            s.hit_hunter = 0;
            s.field.clear();
            s.actions = None;
            s.suspended = true;
            notify_state(&s, SUSPEND);
        }
        ACTORS.with(|a| a.insert(actor, s));
        return;
    }
    if !available || !ctx.locally_owned() {
        if available {
            replica::playback(c, ctx);
            if c.sync_effects {
                replica::present(c, ctx, owner);
            }
        }
        if s.frame.instance != 0 || s.invalid {
            if ctx.locally_owned() && c.stock_slots.is_none() {
                s.jump.reset(ctx);
                ctx.close_attacks();
                if let Some(previous) = s.riding_table.take() {
                    ctx.leave_riding_table(previous);
                }
            }
            ACTORS.with(|a| a.remove(&actor));
            retire_state(s);
        }
        return;
    }
    if s.invalid && s.frame.species == u32::from(kind.0) {
        ACTORS.with(|a| a.insert(actor, s));
        return;
    }
    if c.stock_slots.is_none()
        && s.frame.instance == 0
        && let Err((id, reason)) = c.check_bindings(ctx)
    {
        ctx.close_attacks();
        info!(
            "monster id={} disabled on actor={:08x}, move={}: {}",
            kind.0, actor, id, reason
        );
        s.invalid = true;
        s.frame.species = u32::from(kind.0);
        ACTORS.with(|a| a.insert(actor, s));
        return;
    }
    s.owner = owner;
    s.camera = None;
    s.field.updated = false;
    if let Some(a) = s.actions.as_mut() {
        a.updated = false;
    }
    if let Some(slots) = &c.stock_slots {
        c.stock_tick(ctx, &mut s, slots);
    } else {
        c.tick(ctx, &mut s);
    }
    if s.actions.as_ref().is_some_and(|a| !a.updated) {
        s.jump.reset(ctx);
        s.land(ctx);
        s.actions = None;
    }
    if !s.field.updated {
        s.field.clear();
    }
    if s.frame.instance != 0 {
        ACTORS.with(|a| a.insert(actor, s));
    }
}

impl Controller {
    fn tick(&'static self, ctx: &mut MonsterContext<'_>, s: &mut State) {
        let (hp, max_hp) = ctx.health();
        if max_hp == 0 {
            return;
        }
        s.trap_entry = false;
        if let Some(profile) = &self.encounter {
            profile.apply(ctx, s);
        }
        for group in &self.rewards {
            if group.slot != 0
                && !ctx.part_break_reward_reported(group.slot)
                && {
                    let mut parts = (0..8).filter(|i| group.parts & (1 << i) != 0);
                    let met =
                        |i| ctx.part_break_stage(i).unwrap_or(0) >= group.min_stage.unwrap_or(1);
                    if group.any_part {
                        parts.any(met)
                    } else {
                        parts.all(met)
                    }
                }
                && ctx.report_part_break_reward(group.slot)
                && self.trace
            {
                info!(
                    "monster id={} reported bonus slot={}",
                    s.frame.species, group.slot
                );
            }
        }
        let prev = s.frame;
        let area = ctx.character().area() as u32;
        let spawn = prev.instance == 0;
        let moved = !spawn && (s.suspended || area != prev.area);
        if moved || (hp == 0 && self.air_slain.is_none()) {
            s.land(ctx);
        }
        if moved {
            s.actions = None;
            s.field.clear();
        }
        s.suspended = false;
        let mut action = ctx.current_action();
        if action.group != 11 && hp == 0 {
            // Keep the last settlement until GU enters its death action, not the live attacks.
            if let Some(a) = &mut s.actions {
                a.stop();
                a.updated = true;
            }
            ctx.close_attacks();
            return; // GU owns lethal hit/quest processing and the transition to group 11.
        }
        // 0x280d28 excludes 10:161..165 from normal riding inputs. GU
        // gives the hunter control only after this landing completes.
        let opt_in = self.boarding_frame.is_some() && ctx.riding_active();
        let landing = opt_in && action.group == 10 && (161..=165).contains(&action.slot);
        let riding = opt_in && action == ActionId::new(1, 16);
        let finisher = action.group == 10 && matches!(action.slot, 189 | 190 | 193 | 194 | 218);
        if self.boarding_frame.is_some()
            && !moved
            && (riding || landing || finisher || opt_in && action == ActionId::new(10, 187))
        {
            if s.riding_table.is_none() {
                s.riding_table = Some(ctx.enter_riding_table());
            }
        } else if let Some(previous) = s.riding_table.take() {
            ctx.leave_riding_table(previous);
        }
        let reaction = action.group == 10 || riding;
        let dead = action.group == 11;
        if !riding || moved || prev.flags & RIDING == 0 {
            s.riding_frames = 0.;
        }
        if !reaction
            || ctx.entering_action()
            || moved
            || prev.action != ((u32::from(action.group) << 8) | u32::from(action.slot))
        {
            s.pose = if reaction && !opt_in && !finisher && s.flying && ctx.is_flying() {
                self.air_reaction
            } else {
                None
            };
            s.released = false;
            s.held_frames = 0.;
        }
        // 0x81640 classifies group 11 slots 16..=18 as captured.
        let captured = dead && (16..=18).contains(&action.slot);
        let id = if captured {
            self.captured
                .map_or(self.slain, |poses| poses[usize::from(action.slot != 18)])
        } else if dead {
            if prev.flags & (SLAIN | CAPTURED) == SLAIN {
                prev.movement as u16
            } else if let Some(fall) = self
                .jump_slain
                .as_ref()
                .filter(|_| !spawn && !moved && s.jump.owned && ctx.movement_mode() == 1)
            {
                fall.movement
            } else if let Some(id) = self.air_slain.filter(|_| s.flying && ctx.is_flying()) {
                id
            } else {
                self.node(prev.movement as u16)
                    .filter(|_| !spawn && !moved)
                    .and_then(|m| {
                        m.slain_windows().iter().copied().find(|&[lo, hi, _]| {
                            (f32::from(lo)..f32::from(hi)).contains(&prev.sample)
                        })
                    })
                    .map_or(self.slain, |[_, _, id]| id)
            }
        } else if reaction {
            s.pose.or(self.reaction).unwrap_or(self.initial)
        } else {
            let active = action
                .slot
                .checked_sub(128)
                .filter(|&v| action.group == 3 && v <= 126)
                .map(|v| {
                    if v == 126 {
                        s.extended_move.unwrap_or(126)
                    } else {
                        u16::from(v)
                    }
                })
                .filter(|&v| self.selectable(v));
            if spawn || moved || active.is_none() {
                self.transition(ctx, s, self.initial);
                action = ctx.current_action();
                if action != move_action(self.initial) {
                    return;
                }
                self.initial
            } else {
                active.unwrap_or(self.initial)
            }
        };
        let Some(m) = self.node(id) else {
            return;
        };
        let packed = (u32::from(action.group) << 8) | u32::from(action.slot);
        let entry = spawn
            || moved
            || ctx.entering_action()
            || prev.action != packed
            || (!reaction && id >= 126 && prev.movement != u32::from(id));
        // Handoffs last only until the very next tick of a controller-selected
        // move. An area change, status, seek or unrelated restart breaks the link.
        let handoff = s.handoff.take() == Some(id) && !spawn && !moved && !reaction && !dead;
        if entry {
            if !handoff {
                s.strikes = [None; 2];
            }
            s.fall_overrun = 0.;
            ctx.close_attacks();
            s.live = [0; 2];
            ctx.take_action_entry();
            ctx.play_clip_blended(m.clip, m.first.into(), m.blend.unwrap_or(3.));
            ctx.set_motion_speed(m.speed.unwrap_or(1.));
        }
        let pos = ctx.simulation_position();
        let delta = ctx.character().scene_frames().clamp(0., 8.);
        let mut f = Frame {
            size: core::mem::size_of::<Frame>() as u32,
            version: 1,
            species: ctx.kind().0.into(),
            instance: if spawn {
                SERIAL.fetch_add(1, Ordering::Relaxed)
            } else {
                prev.instance
            },
            flags: 0,
            area,
            movement: id.into(),
            action: packed,
            hp,
            max_hp,
            broken_parts: ctx.broken_parts_mask().into(),
            clip: m.clip.into(),
            sample: if entry {
                f32::from(m.first)
            } else {
                ctx.character().motion_sample()
            },
            delta,
            position: pos,
            target: pos,
            distance: 0.,
            bearing: 0.,
            yaw: f32::from(ctx.yaw()) * (360. / 65536.),
            markers: 0,
            open_channels: 0,
            damage: if spawn { 0 } else { prev.hp.saturating_sub(hp) },
        };
        if self.observations.is_some() {
            // A native reaction can replace the playing clip after its
            // entry callback, without starting a new GU action.
            if entry || s.pose_entry {
                s.clip_last = m
                    .last_sample(ctx.actor_address())
                    .ok()
                    .and_then(|last| u16::try_from(last).ok())
                    .unwrap_or(0);
            }
            s.before_seek = f.sample;
        }
        if entry {
            f.flags |= ENTRY;
            s.impact_pending = false;
        } else if s.jump.landed || s.impact_pending {
            s.impact_pending = false;
            let impact = if dead {
                self.jump_slain
                    .as_ref()
                    .filter(|p| p.movement == id)
                    .map(|p| p.impact)
            } else if reaction && !s.released {
                m.impact
            } else {
                None
            };
            if let Some(to) = impact.filter(|&to| f.sample < f32::from(to)) {
                // Preserve an authored initial tumble before skipping the
                // rest of a fall loop. A restart discards a pending impact.
                if m.impact_from.is_some_and(|lo| f.sample < f32::from(lo)) {
                    s.impact_pending = true;
                } else {
                    f.sample = f32::from(to);
                    ctx.play_clip_blended(m.clip, to.into(), m.blend.unwrap_or(3.));
                    f.flags |= SEEK;
                }
            }
        }
        if !entry
            && reaction
            && !s.released
            && let Some([lo, hi]) = m.sustain
        {
            // Never re-enter the fall animation on a long status. On wake or
            // a shortened trap choose recovery from the current pose immediately.
            if f.sample >= f32::from(lo) {
                s.held_frames += delta;
            }
            let pending = m.hold_frames.is_some_and(|n| s.held_frames < f32::from(n));
            let release = !pending && ctx.ailment_frames() <= 0. && ctx.trap_frames() <= 0.;
            if release || f.sample >= f32::from(hi) || ctx.character().motion_ended() {
                let to = if release { hi } else { lo };
                s.released = release;
                f.sample = f32::from(to);
                ctx.play_clip_blended(m.clip, to.into(), if release { 5. } else { 0. });
                f.flags |= SEEK;
            }
        }
        if spawn {
            f.flags |= SPAWN;
        }
        if moved {
            f.flags |= AREA_CHANGED;
        }
        if dead {
            f.flags |= SLAIN;
            if captured {
                f.flags |= CAPTURED;
            }
        }
        if reaction {
            f.flags |= REACTION;
        }
        if riding {
            f.flags |= RIDING;
            s.riding_frames += delta;
        }
        if riding || landing {
            ctx.allow_boarding();
            if entry {
                ctx.focus_rider();
            }
        }
        if f.damage > 0 {
            f.flags |= DAMAGE;
        }
        if ctx.is_enraged() {
            f.flags |= ENRAGED;
        }
        let falling = (dead && !captured && self.air_slain == Some(id))
            || (reaction && self.air_reaction == Some(id) && s.pose == Some(id));
        let mut end = !entry
            && f.flags & SEEK == 0
            && (ctx.character().motion_ended() || m.end.is_some_and(|e| f.sample >= f32::from(e)));
        // Hold the last pose through descent, but don't strand a quest on missing terrain.
        if end && falling && s.flying {
            s.fall_overrun += delta;
            end = s.fall_overrun > 300.;
        }
        if end {
            f.flags |= END;
        }
        if !dead && !reaction {
            let mut nearest = None;
            let hunters = ctx.hunters_in_area();
            let locked = s.actions.as_mut().and_then(|a| a.locked(ctx, &hunters));
            if let Some(i @ 5..=8) = locked
                && let Some(target) = ctx.primary_target_position()
            {
                let aim = Bearing::between_xz((pos[0], pos[2]), (target[0], target[2]));
                f.target = target;
                f.distance = aim.distance;
                nearest = Some((i as u8, aim.yaw));
            }
            for (i, p) in hunters.into_iter().enumerate() {
                if locked.is_some_and(|slot| slot != i) {
                    continue;
                }
                let Some(target) = p else {
                    continue;
                };
                let aim = Bearing::between_xz((pos[0], pos[2]), (target[0], target[2]));
                if nearest.is_none() || aim.distance < f.distance {
                    f.target = target;
                    f.distance = aim.distance;
                    nearest = Some((i as u8, aim.yaw));
                }
            }
            if let Some((slot, yaw)) = nearest {
                f.flags |= TARGET;
                if slot < 4 && ctx.primary_hunter() != Some(slot) {
                    ctx.track_hunter(slot);
                }
                if slot < 4 && !ctx.in_battle() && entry {
                    ctx.engage_hunter(slot);
                }
                let heading = Angle::from_units(ctx.yaw());
                f.bearing = f32::from(heading.delta_to(yaw)) * (360. / 65536.);
                if m.turn > 0. && !end {
                    ctx.set_yaw(
                        heading.step_toward(
                            yaw,
                            (m.turn * delta * (65536. / 360.)).min(32768.) as u16,
                        ),
                    );
                }
            }
            if delta > 0. && !end && m.track {
                ctx.apply_motion_track(m.clip, Angle::from_units(ctx.yaw()));
            } else if delta > 0. && !end && m.forward != 0. {
                ctx.set_local_motion([0., 0., m.forward], [0.; 3]);
                ctx.step_local_motion();
            }
        } else if m.pose_track
            && !end
            && !entry
            && !riding
            && !captured
            && f.flags & SEEK == 0
            && delta > 0.
            && ctx.locally_owned()
            && ctx.trap_frames() <= 0.
        {
            // Reaction callbacks still cannot push a flinching actor. Only
            // consume the bound clip's XZ track, never its vertical movement
            // or the displacement across a seek, loop or capture.
            let origin = ctx.simulation_position();
            ctx.apply_motion_track(m.clip, Angle::from_units(ctx.yaw()));
            let [x, _, z] = ctx.simulation_position();
            let dx = x - origin[0];
            let dz = z - origin[2];
            let limit = 96. * delta;
            if dx * dx + dz * dz <= limit * limit {
                ctx.set_motion_position([x, origin[1], z]);
            } else {
                ctx.set_motion_position(origin);
            }
        }
        if f.flags & SEEK != 0 {
            if s.live != [0; 2] {
                ctx.close_attacks();
                s.live = [0; 2];
            }
            s.strikes = [None; 2];
        }
        // A seekable status can only hit after it has been released. A
        // wake-up bite in its exit clip must not replay on a loop or seek.
        if !dead && (!reaction || (s.released && m.sustain.is_some())) {
            for (k, channel) in [AttackChannel::Primary, AttackChannel::Secondary]
                .into_iter()
                .enumerate()
            {
                // A fast clip can cross a short contact between two samples.
                // Prefer the current window, otherwise keep the most recent
                // crossed one for this tick. Never carry it across an exit.
                let gates = f.broken_parts as u16;
                let on_channel = |h: &Hit| {
                    usize::from(h.channel) == k
                        && gates & h.require_mask == h.require_mask
                        && gates & h.exclude_mask == 0
                };
                // A fast sample can skip several complete windows, or even
                // the gap between two different strikes with the same key.
                // Each step below strictly advances through validated windows.
                let continuous = |key: u8, to: u16| {
                    let Some(index) = s.live[k].checked_sub(1) else {
                        return false;
                    };
                    let mut until = m.hits[usize::from(index)].stop;
                    while until < to {
                        let Some(h) = m
                            .hits
                            .iter()
                            .find(|h| h.start == until && h.strike == key && on_channel(h))
                        else {
                            return false;
                        };
                        until = h.stop;
                    }
                    true
                };
                if end {
                    if let Some((key, _)) = s.strikes[k] {
                        let last = m.end.unwrap_or_else(|| {
                            m.last_sample(ctx.actor_address())
                                .unwrap_or(u16::MAX.into()) as u16
                        });
                        if !continuous(key, last) {
                            s.strikes[k] = None;
                        }
                    }
                    if s.live[k] != 0 {
                        ctx.close_attack_channel(channel);
                        s.live[k] = 0;
                    }
                    continue;
                }
                let contact = m
                    .hits
                    .iter()
                    .enumerate()
                    .find(|(_, h)| {
                        on_channel(h)
                            && f32::from(h.start) <= f.sample
                            && f.sample < f32::from(h.stop)
                    })
                    .or_else(|| {
                        m.hits
                            .iter()
                            .enumerate()
                            .filter(|(_, h)| {
                                !entry
                                    && on_channel(h)
                                    && prev.sample < f32::from(h.start)
                                    && f32::from(h.stop) <= f.sample
                            })
                            .max_by_key(|(_, h)| h.stop)
                    });
                let window = contact.map_or(0, |(i, _)| i as u8 + 1);
                if window != s.live[k] {
                    if s.live[k] != 0 {
                        ctx.close_attack_channel(channel);
                    }
                    if let Some((_, h)) = contact {
                        let serial = s.strikes[k]
                            .filter(|&(key, _)| {
                                key == h.strike
                                    && if entry {
                                        h.carry
                                    } else {
                                        continuous(key, h.start)
                                    }
                            })
                            .map(|(_, serial)| serial);
                        let opened = ctx.open_linked_attack_channel(channel, h.row, serial);
                        s.strikes[k] = opened.filter(|_| h.strike != 0).map(|v| (h.strike, v));
                        if self.trace && (h.strike != 0 || (h.exclude_mask | h.require_mask) != 0) {
                            info!(
                                "monster contact move={} row={} gates={:x} frame={} strike={} serial={:?}",
                                m.id, h.row, gates, f.sample as u32, h.strike, opened
                            );
                        }
                        if let (Some(power), Some(reaction)) = (h.power, h.reaction) {
                            ctx.set_attack_channel_hit(channel, power, reaction);
                        }
                    }
                    s.live[k] = window;
                }
                if window != 0 {
                    f.open_channels |= 1 << k;
                } else if !end {
                    s.strikes[k] = None;
                }
            }
        }
        for marker in &m.markers {
            let at = f32::from(marker.at);
            if (entry || prev.sample < at) && at <= f.sample {
                f.markers |= 1 << marker.bit;
            }
        }
        if self.trace
            && (entry || f.damage > 0 || f.open_channels != prev.open_channels || f.markers != 0)
        {
            info!(
                "monster id={} actor={:08x} instance={} action={}:{} move={} clip={} frame={} hp={} dist={} hits={} markers={} flags={:x}",
                f.species,
                ctx.actor_address(),
                f.instance,
                action.group,
                action.slot,
                id,
                m.clip,
                f.sample as u32,
                hp,
                f.distance as u32,
                f.open_channels,
                f.markers,
                f.flags
            );
        }
        s.frame = f;
        let (choice, continued) = self.decide(ctx, s, prev);
        let flight = m
            .flight
            .filter(|_| (!dead && !reaction) || (falling && (!reaction || s.pose == Some(id))));
        let blocked = s.move_air(ctx, flight);
        if s.actions.as_ref().is_none_or(|a| a.updated) {
            s.camera = s.camera.or(m.camera);
        }
        replica::publish(ctx, self, s);
        if dead {
            if end {
                ctx.finish_slain_motion();
            }
            return;
        }
        if reaction {
            if let Some(frame) = self.boarding_frame {
                // Grounded mount stagger. Leave the initiating hunter and
                // boarding eligibility to GU's own 0x267d10/0x4f7124 checks.
                if action.slot == 155
                    && f.sample >= f32::from(frame)
                    && ctx.request_action(ActionId::new(10, 187), TransitionMode::Force)
                {
                    return;
                }
                if action.slot == 187 && !end {
                    ctx.allow_boarding();
                }
                if landing && end {
                    ctx.request_action(ActionId::new(1, 16), TransitionMode::Force);
                    return;
                }
                if continued {
                    return;
                }
                if riding && end {
                    ctx.request_action(ActionId::new(10, 171), TransitionMode::Force);
                    return;
                }
            }
            if end {
                if ctx.ailment_frames() > 0. || ctx.trap_frames() > 0. {
                    ctx.restart_motion_sequence();
                } else {
                    self.transition(ctx, s, self.initial);
                }
            }
            return;
        }
        let can_interrupt = m.interrupt.is_some_and(|i| f.sample >= f32::from(i));
        let selected = u16::try_from(choice).ok().filter(|&v| self.selectable(v));
        if end || (can_interrupt && selected.is_some()) {
            let next = selected.unwrap_or_else(|| {
                m.links
                    .iter()
                    .enumerate()
                    .find(|(i, l)| l.matches(&f, ctx, *i, blocked))
                    .map_or(m.next, |(_, l)| l.to)
            });
            if s.live != [0; 2] {
                ctx.close_attacks();
                s.live = [0; 2];
            }
            if s.strikes.iter().any(Option::is_some) {
                s.handoff = Some(next);
            }
            self.transition(ctx, s, next);
        }
    }
}
