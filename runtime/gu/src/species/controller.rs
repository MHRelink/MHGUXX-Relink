//! Bounded monster motion graph for the common GU large actor.
//! State is per spawn. No registry lock is held across a GU or host call.
mod field;
mod manifest;
mod native;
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

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
pub(crate) struct Controller {
    initial: u8,
    slain: u8,
    reaction: Option<u8>,
    #[serde(default, alias = "callback")]
    pub(crate) native: bool,
    #[serde(default)]
    trace: bool,
    #[serde(default)]
    attack_rows: u16,
    #[serde(default)]
    watch_joints: Vec<u8>,
    gather: Option<field::Gather>,
    platform: Option<field::Zone>,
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
    captured: Option<[u8; 2]>,
    #[serde(default)]
    rewards: Vec<Bonus>,
    moves: Vec<Move>,
    // Built once on the guest, not part of the wire format. FF is never a
    // valid move or index. Resolve sparse logical IDs without per-tick scans.
    #[serde(skip)]
    indices: Vec<u8>,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Encounter {
    attack: f32,
    defense: f32,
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

// Optional per-species capture and break rewards for fixed-rank ports. Let
// the game roll its bonus slots and present them in the native results tab.
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Bonus {
    slot: u8,             // 0 capture, 1..=5 break slots
    parts: u8,            // all selected DTT part stages must have advanced
    items: Vec<[u16; 3]>, // chance, count, item
}

impl Encounter {
    fn valid(&self) -> bool {
        (0.01..=30.).contains(&self.attack)
            && (0.01..=8.).contains(&self.defense)
            && self.riding.is_none_or(|[first, step, cap]| {
                first != 0 && first <= cap && cap <= i16::MAX as u16 && step <= i16::MAX as u16
            })
            && [&self.flash, &self.pitfall, &self.shock]
                .into_iter()
                .all(|v| v.len() <= 20 && v.iter().all(|n| (1..=7200).contains(n)))
    }

    fn apply(&self, ctx: &mut MonsterContext<'_>, s: &mut State) {
        ctx.set_contact_rates(self.attack, self.defense);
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
struct Move {
    id: u8,
    #[serde(skip)]
    terminal: bool,
    clip: u16,
    next: u8,
    #[serde(default)]
    first: u16,
    end: Option<u16>,
    speed: Option<f32>,
    blend: Option<f32>,
    interrupt: Option<u16>,
    // Half-open [loop, release) for timed, non-attacking reactions.
    sustain: Option<[u16; 2]>,
    // If given, keep this stagger on the ground for the specified number of
    // simulation frames after the intro. Status and trap timers still take
    // precedence when the stagger has no authored minimum.
    hold_frames: Option<u16>,
    // A terminal fall for a particular pose, e.g. on the ground or in a pit.
    // [first sample (inclusive), end (exclusive), terminal motion ID]
    on_slain: Option<[u16; 3]>,
    #[serde(default)]
    turn: f32,
    #[serde(default)]
    forward: f32,
    #[serde(default)]
    track: bool,
    #[serde(default)]
    links: Vec<Link>,
    #[serde(default)]
    hits: Vec<Hit>,
    #[serde(default)]
    markers: Vec<Marker>,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Link {
    to: u8,
    min: Option<f32>,
    max: Option<f32>,
    angle: Option<f32>,
    hp_le: Option<f32>,
    hp_gt: Option<f32>,
    target: Option<bool>,
    enraged: Option<bool>,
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

#[derive(Default)]
struct State {
    owner: u32,
    invalid: bool,
    suspended: bool,
    counts: [u8; 3],
    uses: [u8; 3],
    flash_left: f32,
    shock: bool,
    status: u32,
    frame: Frame,
    // One-based window indices, zero for a closed channel.
    live: [u8; 2],
    pose: Option<u8>,
    extended_move: Option<u8>,
    released: bool,
    held_frames: f32,
    riding_frames: f32,
    riding_table: Option<u16>,
    // Damage in a group-64 reaction only qualifies if GU reported this
    // actor's own hit against the primary hunter in the same window.
    hit_hunter: u32,
    last_hunter_hp: u32,
    grip: f32,
    field: field::Active,
}
static CONTROLLERS: Shared<BTreeMap<MonsterKind, (&'static Controller, u32)>> =
    Shared::new(BTreeMap::new());
static ACTORS: Shared<BTreeMap<u32, State>> = Shared::new(BTreeMap::new());
static SERIAL: AtomicU32 = AtomicU32::new(1);

impl Controller {
    pub(crate) fn install(mut self, species: SpeciesDefinition, owner: u32) -> Result<(), String> {
        static TICKS: BehaviorHooks = BehaviorHooks {
            on_action_tick: Some(update_controller),
            ..BehaviorHooks::EMPTY
        };
        static CONTACTS: CombatHooks = CombatHooks {
            shared_hit: true,
            allow_secondary: None,
            break_flinch: None,
            allow_death: None,
            painted: None,
            before_ailments: None,
            reaction: None,
        };
        // Reuse the existing exact-species dispatch, shared hit acceptance
        // and destruction observer. No second hooks on the GU update path.
        let id = species.id;
        self.install_field()?;
        let mut entity = MonsterEntity::new(Box::leak(Box::new(species)));
        entity.hooks = Some(&TICKS);
        entity.combat = Some(&CONTACTS);
        if self.native {
            entity.on_hunter_hit = Some(confirmed_hit);
        }
        monster::register(&MonsterDefinition {
            entities: Box::leak(Box::new([entity])),
            on_destroy: Some(retire),
        })
        .map_err(|err| alloc::format!("controller {}: {err:?}", id.get()))?;
        let owner = if self.native { owner } else { 0 };
        CONTROLLERS.with(|list| list.insert(id, (Box::leak(Box::new(self)), owner)));
        Ok(())
    }

    fn node(&self, id: u8) -> Option<&Move> {
        self.moves
            .get(usize::from(*self.indices.get(usize::from(id))?))
    }

    fn selectable(&self, id: u8) -> bool {
        self.node(id).is_some_and(|m| !m.terminal)
    }

    fn transition(&self, ctx: &mut MonsterContext<'_>, s: &mut State, id: u8) {
        // Slot FF belongs to GU. Reuse FE as the physical action for
        // extended IDs; keep the actual logical clip on this actor. A
        // chain between two such clips restarts the current GU action.
        if id >= 126 {
            s.extended_move = Some(id);
        }
        let next = ActionId::new(3, 128 + id.min(126));
        if ctx.current_action() == next {
            ctx.restart_motion_sequence();
        } else {
            ctx.request_action(next, TransitionMode::Force);
        }
    }
}

impl Link {
    fn matches(&self, f: &Frame, ctx: &MonsterContext<'_>, index: usize) -> bool {
        let target = f.flags & TARGET != 0;
        let hp = f.hp as f32 / f.max_hp.max(1) as f32;
        self.target.is_none_or(|x| x == target)
            && self.min.is_none_or(|v| target && f.distance >= v)
            && self.max.is_none_or(|v| target && f.distance <= v)
            && self.angle.is_none_or(|v| target && f.bearing.abs() <= v)
            && self.hp_le.is_none_or(|v| hp <= v)
            && self.hp_gt.is_none_or(|v| hp > v)
            && self.enraged.is_none_or(|v| v == (f.flags & ENRAGED != 0))
            && self
                .chance
                .is_none_or(|p| ctx.action_roll(index as u32) % 100 < u32::from(p))
    }
}

fn retire_state(mut s: State) {
    s.field.clear();
    notify_state(&s, RETIRED);
}

extern "C" fn retire(actor: u32) {
    if let Some(state) = ACTORS.with(|a| a.remove(&actor)) {
        retire_state(state);
    }
}

extern "C" fn confirmed_hit(ctx: &MonsterContext<'_>, hit: &mut HunterHit<'_>) {
    if !gu_bindings::service::on_game_thread() || !ctx.locally_owned() {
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

unsafe extern "C" fn update_controller(ctx: &mut MonsterContext<'_>, _: ActionId) {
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
    if (s.frame.instance != 0 || s.invalid)
        && (s.frame.species != u32::from(kind.0) || s.status != status)
    {
        ACTORS.with(|a| a.remove(&actor));
        retire_state(s);
        s = State::default();
    }
    s.status = status;
    let available = ctx.in_active_area() && ctx.character().has_model();
    if !available && c.preserve_area && s.frame.instance != 0 && ctx.locally_owned() {
        if !s.suspended {
            ctx.close_attacks();
            s.live = [0; 2];
            if let Some(previous) = s.riding_table.take() {
                ctx.leave_riding_table(previous);
            }
            s.grip = 0.;
            s.hit_hunter = 0;
            s.last_hunter_hp = 0;
            s.field.clear();
            s.suspended = true;
            notify_state(&s, SUSPEND);
        }
        ACTORS.with(|a| a.insert(actor, s));
        return;
    }
    if !available || !ctx.locally_owned() {
        if s.frame.instance != 0 || s.invalid {
            if ctx.locally_owned() {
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
    if s.frame.instance == 0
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
    s.field.updated = false;
    c.tick(ctx, &mut s);
    if !s.field.updated {
        s.field.clear();
    }
    if s.frame.instance != 0 {
        ACTORS.with(|a| a.insert(actor, s));
    }
}

impl Controller {
    fn tick(&self, ctx: &mut MonsterContext<'_>, s: &mut State) {
        let (hp, max_hp) = ctx.health();
        if max_hp == 0 {
            return;
        }
        if let Some(profile) = &self.encounter {
            profile.apply(ctx, s);
        }
        for group in &self.rewards {
            if group.slot != 0
                && !ctx.part_break_reward_reported(group.slot)
                && (0..8).all(|i| {
                    group.parts & (1 << i) == 0 || ctx.part_break_stage(i).unwrap_or(0) > 0
                })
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
        if moved {
            s.field.clear();
        }
        s.suspended = false;
        let mut action = ctx.current_action();
        if action.group != 11 && hp == 0 {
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
            s.pose = None;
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
                prev.movement as u8
            } else {
                self.node(prev.movement as u8)
                    .and_then(|m| m.on_slain)
                    .filter(|&[lo, hi, _]| {
                        !spawn && (f32::from(lo)..f32::from(hi)).contains(&prev.sample)
                    })
                    .map_or(self.slain, |[_, _, id]| id as u8)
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
                        v
                    }
                })
                .filter(|&v| self.selectable(v));
            if spawn || moved || active.is_none() {
                self.transition(ctx, s, self.initial);
                action = ctx.current_action();
                if action != ActionId::new(3, 128 + self.initial) {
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
        if entry {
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
        if entry {
            f.flags |= ENTRY;
        } else if reaction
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
        let end = !entry
            && f.flags & SEEK == 0
            && (ctx.character().motion_ended() || m.end.is_some_and(|e| f.sample >= f32::from(e)));
        if end {
            f.flags |= END;
        }
        if !dead && !reaction {
            let mut nearest = None;
            for (i, p) in ctx.hunters_in_area().into_iter().enumerate() {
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
                if ctx.primary_hunter() != Some(slot) {
                    ctx.track_hunter(slot);
                }
                if !ctx.in_battle() && entry {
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
            if !end && m.track {
                ctx.apply_motion_track(m.clip, Angle::from_units(ctx.yaw()));
            } else if !end && m.forward != 0. {
                ctx.set_local_motion([0., 0., m.forward], [0.; 3]);
                ctx.step_local_motion();
            }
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
                    !end && usize::from(h.channel) == k
                        && gates & h.require_mask == h.require_mask
                        && gates & h.exclude_mask == 0
                };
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
                        if self.trace && (h.exclude_mask | h.require_mask) != 0 {
                            info!(
                                "monster contact move={} row={} gates={:x}",
                                m.id, h.row, gates
                            );
                        }
                        ctx.open_sustained_attack_channel(channel, h.row);
                        if let (Some(power), Some(reaction)) = (h.power, h.reaction) {
                            ctx.set_attack_channel_hit(channel, power, reaction);
                        }
                    }
                    s.live[k] = window;
                }
                if window != 0 {
                    f.open_channels |= 1 << k;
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
        let selected = u8::try_from(choice).ok().filter(|&v| self.selectable(v));
        if end || (can_interrupt && selected.is_some()) {
            let next = selected.unwrap_or_else(|| {
                m.links
                    .iter()
                    .enumerate()
                    .find(|(i, l)| l.matches(&f, ctx, *i))
                    .map_or(m.next, |(_, l)| l.to)
            });
            if s.live != [0; 2] {
                ctx.close_attacks();
                s.live = [0; 2];
            }
            self.transition(ctx, s, next);
        }
    }
}
