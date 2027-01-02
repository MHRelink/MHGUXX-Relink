//! Value-only exchange with runtime/mod_native_content.h. Only a validated
//! request reaches the local simulation owner; the host never sees GU pointers.
use super::*;
mod grip;
pub(super) use grip::Grip;

const CONTROL_SPEED: u32 = 1 << 0;
const CONTROL_TURN: u32 = 1 << 1;
const CONTROL_RAGE: u32 = 1 << 2;
const CONTROL_ZONES: u32 = 1 << 3;
const CONTROL_DETACH: u32 = 1 << 4;
const CONTROL_REACTION: u32 = 1 << 5;
const CONTROL_SPAWN_HP: u32 = 1 << 6;
const CONTROL_TRAVEL: u32 = 1 << 7;
const CONTROL_DROP: u32 = 1 << 8;
const CONTROL_SHAKE: u32 = 1 << 9;
const CONTROL_GRIP: u32 = 1 << 10;
const CONTROL_GRIP_TUMBLE: u32 = 1 << 14;

const HUNTER_ACTIVE: u32 = 1 << 0;
const HUNTER_AIRBORNE: u32 = 1 << 1;
const BLIND: u32 = 1 << 2;
const ASLEEP: u32 = 1 << 3;
const PARALYZED: u32 = 1 << 4;
const STUNNED: u32 = 1 << 5;
const HUNTER_RESTRAINED: u32 = 1 << 6;
const SHOCK_TRAP: u32 = 1 << 7;
const HUNTER_HIT: u32 = 1 << 8;
const HUNTER_GUIDED: u32 = 1 << 14;
const HUNTER_STUNNED: u32 = 1 << 15;

// V2 is an opt-in callback. The host still offers the exact 104-byte
// v1 prefix to existing callbacks. No live guest address is exposed.
#[derive(Default)]
#[repr(C)]
struct View {
    base: Frame,
    size: u32,
    version: u32,
    reaction_part: u32,
    joint_mask: u32,
    rage_left: f32,
    ailment_left: f32,
    trap_left: f32,
    attack_rate: f32,
    staggers: [u8; 8],
    breaks: [u8; 8],
    remaining: [i16; 8],
    lanes: [[i16; 8]; 3],
    joint: [[f32; 3]; 16],
    break_remaining: [i16; 8],
    hunter_action: u32,
    hunter_hp: u32,
    signals: u32,
}
#[derive(Default)]
#[repr(C)]
struct Control {
    flags: u32,
    draw_mask: u32,
    draw_visible: u32,
    gate_mask: u32,
    gate_set: u32,
    alt_zones: u32,
    tail_joint: u32,
    reaction_move: u32,
    speed: f32,
    turn_degrees: f32,
    rage_frames: f32,
    spawn_hp: u32,
    travel_x: f32,
    travel_z: f32,
    drop_watch: u32,
    shake: u32,
}
#[repr(C)]
pub(crate) struct Exchange {
    view: View,
    control: Control,
    // Preserve both old exchange sizes. Only the action packet transmits
    // the final word to indicate whether the observation was initialized.
    extra: core::mem::MaybeUninit<super::observation::Snapshot>,
    extended: u32,
}
const _: () = {
    assert!(core::mem::size_of::<View>() == 436);
    assert!(core::mem::offset_of!(Exchange, extra) == 500);
    assert!(core::mem::offset_of!(Exchange, extended) == 1184);
};
impl Exchange {
    pub(crate) fn wire_size(&self) -> usize {
        if self.extended != 0 {
            core::mem::offset_of!(Self, extended)
        } else {
            core::mem::offset_of!(Self, extra)
        }
    }

    pub(super) fn new(base: Frame) -> Self {
        Self {
            view: View {
                base,
                size: core::mem::size_of::<View>() as u32,
                version: 2,
                ..View::default()
            },
            control: Control::default(),
            extra: core::mem::MaybeUninit::uninit(),
            extended: 0,
        }
    }
    fn observe(&mut self, ctx: &MonsterContext<'_>, joints: &[u8]) {
        use crate::gu::read;
        let v = &mut self.view;
        v.reaction_part = ctx.break_reaction_part().into();
        v.rage_left = ctx.enrage_frames();
        v.ailment_left = ctx.ailment_frames();
        v.trap_left = ctx.trap_frames();
        v.attack_rate = ctx.attack_rate();
        if let Some(hunter) = ctx.primary_hunter_actor()
            && hunter.is_quest()
        {
            let (group, action) = hunter.current_action();
            v.hunter_action = (u32::from(group) << 16) | u32::from(action);
            v.hunter_hp = unsafe { read::<i16>(hunter.actor_address(), 0x13d6) }.max(0) as u32;
            v.signals = HUNTER_ACTIVE
                | if hunter.airborne() {
                    HUNTER_AIRBORNE
                } else {
                    0
                };
            if unsafe { hunter.is_restrained() } {
                v.signals |= HUNTER_RESTRAINED;
                if unsafe { hunter.is_stunned() } {
                    v.signals |= HUNTER_STUNNED;
                }
            }
        }
        // The backing status is borrowed from the same live context for this tick.
        let status = unsafe { read::<u32>(ctx.actor_address(), 0x1428) };
        if status != 0 {
            // GU A1B44 sets the flash timer. It remains active after the
            // initial damage action ends. Sleep, paralysis and KO share
            // another timer but have independent status flags at +0x5e08.
            let flash = unsafe { read::<f32>(status, 0x59c) };
            if flash.is_finite() && flash > 0. {
                v.signals |= BLIND;
            }
            if v.ailment_left > 0. {
                let flags = unsafe { read::<u8>(status, 0x5e08) };
                if flags & 1 != 0 {
                    v.signals |= ASLEEP;
                }
                if flags & 4 != 0 {
                    v.signals |= PARALYZED;
                }
                if flags & 16 != 0 {
                    v.signals |= STUNNED;
                }
            }
            for i in 0..8 {
                v.staggers[i] = ctx.part_break_state(i as u8);
                v.breaks[i] = ctx.part_break_stage(i as u8).unwrap_or_default();
                v.remaining[i] = unsafe { read(status, 958 + 12 * i as u32) };
                v.break_remaining[i] = unsafe { read(status, 960 + 12 * i as u32) };
                for (lane, counters) in v.lanes.iter_mut().enumerate() {
                    counters[i] = unsafe { read(status, 0x498 + 16 * lane as u32 + 2 * i as u32) };
                }
            }
        }
        for (i, &id) in joints.iter().take(v.joint.len()).enumerate() {
            if let Some(xyz) = ctx.character().joint_position(id.into())
                && xyz.iter().all(|x| x.is_finite())
            {
                v.joint[i] = xyz;
                v.joint_mask |= 1 << i;
            }
        }
    }
    fn apply(&self, ctx: &mut MonsterContext<'_>, allow_tail: bool) {
        use crate::gu::read;
        let c = &self.control;
        let mut mask = c.draw_mask;
        while mask != 0 {
            let bit = mask.trailing_zeros();
            mask &= mask - 1;
            let on = c.draw_visible & (1 << bit) != 0;
            if ctx.character().draw_group_visible(bit as u16) != on {
                ctx.set_draw_group_visible(bit as u16, on);
            }
        }
        if c.gate_mask != 0 {
            // Bit 0 belongs exclusively to GU's detached child.
            ctx.set_collision_gates(c.gate_mask as u16 & !1, c.gate_set as u16);
        }
        if self.view.base.flags & SLAIN != 0 {
            return;
        }
        if c.flags & CONTROL_SPEED != 0 && (0.01..=8.).contains(&c.speed) {
            ctx.set_motion_speed(c.speed);
        }
        if c.flags & CONTROL_TURN != 0
            && self.view.base.delta > 0.
            && self.view.base.flags & REACTION == 0
            && (-180.0..=180.0).contains(&c.turn_degrees)
        {
            let turn = (c.turn_degrees * (65536.0 / 360.0)) as i32;
            ctx.set_yaw(Angle::from_units(ctx.yaw().wrapping_add(turn as u16)));
        }
        if c.flags & CONTROL_RAGE != 0 {
            if c.rage_frames == 0. {
                ctx.end_enrage();
            } else if (1.0..=108000.0).contains(&c.rage_frames) {
                ctx.start_enrage(c.rage_frames);
            }
        }
        if c.flags & CONTROL_ZONES != 0 {
            // rEnemyDtTune + 116 holds the alternate table used by BABB8.
            let tune = unsafe { read::<u32>(ctx.actor_address(), 30188) };
            if tune != 0 && (c.alt_zones == 0 || unsafe { read::<u32>(tune, 116) } != 0) {
                ctx.reset_hit_zones();
                for slot in 0u8..8 {
                    if c.alt_zones & (1 << slot) != 0 {
                        ctx.set_hit_zone(slot, slot);
                    }
                }
            }
        }
        // Extra travel for directed lunges and leaps. The normal GU floor
        // and wall pass still runs. Do not teleport, move a flinching actor,
        // or apply travel to a paused simulation.
        if c.flags & CONTROL_TRAVEL != 0 && self.view.base.flags & REACTION == 0 {
            let [dx, dz] = [c.travel_x, c.travel_z];
            let limit = self.view.base.delta.clamp(0., 8.) * 96.;
            if dx * dx + dz * dz <= limit * limit && limit > 0. {
                let [x, y, z] = ctx.simulation_position();
                ctx.set_motion_position([x + dx, y, z + dz]);
            }
        }
        if c.flags & CONTROL_DROP != 0
            && c.drop_watch < self.view.joint.len() as u32
            && self.view.joint_mask & (1 << c.drop_watch) != 0
        {
            ctx.drop_material(self.view.joint[c.drop_watch as usize]);
        }
        if c.flags & CONTROL_SHAKE != 0 && c.shake <= 29 {
            ctx.shake_camera_at(c.shake as u8, ctx.simulation_position());
        }
        if c.flags & CONTROL_DETACH != 0
            && allow_tail
            && c.tail_joint < 255
            && !ctx.tail_detached()
            && let Some(position) = ctx.character().joint_position(c.tail_joint as u16)
        {
            ctx.detach_tail(c.tail_joint as u8, position);
        }
    }
}

pub(super) fn notify_state(s: &State, flags: u32) {
    if s.owner != 0 {
        let frame = Frame {
            flags,
            markers: 0,
            open_channels: 0,
            damage: 0,
            ..s.frame
        };
        crate::host::monster(s.owner, &mut Exchange::new(frame));
    }
}

impl Controller {
    pub(super) fn decide(
        &'static self,
        ctx: &mut MonsterContext<'_>,
        s: &mut State,
        prev: Frame,
    ) -> (u32, bool) {
        if s.owner == 0 {
            return (u32::MAX, false);
        }
        let mut continued = false;
        let f = s.frame;
        let entry = f.flags & ENTRY != 0;
        let riding = f.flags & RIDING != 0;
        let moved = f.flags & AREA_CHANGED != 0;
        let spawn = f.flags & SPAWN != 0;
        let dead = f.flags & SLAIN != 0;
        let reaction = f.flags & REACTION != 0;
        let end = f.flags & END != 0;
        let mut exchange = Exchange::new(f);
        exchange.observe(ctx, &self.watch_joints);
        if let Some(request) = &self.observations {
            if let Some(node) = self.node(f.movement as u16)
                && s.clip_last != 0
            {
                exchange.extra.write(request.snapshot(ctx, s, node));
                exchange.extended = 1;
            }
            s.observed = f.into();
            s.pose_entry = false;
        }
        if s.shock {
            exchange.view.signals |= SHOCK_TRAP;
        }
        let hit = core::mem::take(&mut s.hit_hunter);
        let confirmed = hit != 0
            && ctx
                .primary_hunter_actor()
                .is_some_and(|h| h.actor_address() == hit);
        if confirmed {
            exchange.view.signals |= HUNTER_HIT;
        }
        if s.grip.guided()
            && !moved
            && !reaction
            && !dead
            && exchange.view.hunter_action >> 16 == 64
        {
            exchange.view.signals |= HUNTER_GUIDED;
        }
        if s.grip.landed(ctx, &exchange.view) {
            exchange.view.signals |= 1 << 18;
        }
        exchange.view.signals |= s.field.signals() | s.jump.signals();
        if self.reaction_frames.is_some() {
            exchange.view.signals |= actions::reaction_signals(ctx, f);
        }
        let next = if self.actions && (!dead || s.actions.is_some()) {
            self.dispatch_actions(ctx, s, &mut exchange)
        } else if dead && !self.pose_joints.is_empty() {
            self.dispatch_terminal_pose(ctx, s, &mut exchange)
        } else {
            crate::host::monster(s.owner, &mut exchange)
        };
        let flight = s.actions.as_ref().and_then(|a| a.flight()).is_some()
            || self
                .node(f.movement as u16)
                .is_some_and(|m| m.flight.is_some());
        if flight {
            exchange.control.flags &= !CONTROL_TRAVEL;
        }
        let c = &exchange.control;
        let v = &exchange.view;
        let anchor = |watch: Option<u8>| match watch {
            Some(i) if v.joint_mask & (1 << i) != 0 => Some(v.joint[i as usize]),
            None => Some(f.position),
            _ => None,
        };
        s.field
            .update(self, ctx, if dead { 0 } else { c.flags }, anchor);
        s.grip.update(self, ctx, prev, &exchange, confirmed);
        if let Some(limit) = self.reaction_frames
            && let Some(active) = s.actions.as_ref()
        {
            active.stationary_pose(ctx, f, &self.reaction_tracks, limit);
        }
        if self.grip_pose
            && let Some(active) = s.actions.as_ref()
        {
            active.grip_pose(
                ctx,
                &self.grip_tracks,
                s.grip.guided() || s.grip.landed(ctx, v),
                v.hunter_action,
            );
        }
        if reaction
            && (entry || riding && end && s.riding_frames < 1800.)
            && c.flags & CONTROL_REACTION != 0
            && let Ok(key) = u16::try_from(c.reaction_move)
            && let Some(pose) = self.node(key)
            && !pose.terminal
            && (pose.hits.is_empty() || pose.sustain.is_some() || riding)
            && !(riding && pose.sustain.is_some())
        {
            // A struggle is animation only. The normal attack path above
            // cannot run during these reactions, including clip changes.
            continued = riding && end;
            s.pose = Some(key);
            s.pose_entry = self.observations.is_some();
            s.frame.movement = key.into();
            s.frame.clip = pose.clip.into();
            s.frame.sample = f32::from(pose.first);
            ctx.play_clip_blended(pose.clip, pose.first.into(), pose.blend.unwrap_or(3.));
            ctx.set_motion_speed(pose.speed.unwrap_or(1.));
        }
        if spawn && !dead && c.flags & CONTROL_SPAWN_HP != 0 && ctx.set_spawn_health(c.spawn_hp) {
            s.frame.hp = c.spawn_hp;
            s.frame.max_hp = c.spawn_hp;
        }
        exchange.apply(ctx, self.detachable_tail);
        // A full flight replaces travel. A jump adds only vertical movement
        // to an ordinary trajectory. Never run both on the same actor.
        if flight || s.flying || s.actions.as_ref().is_some_and(|a| a.following) {
            s.jump.reset(ctx);
        } else {
            s.jump
                .update(ctx, f, s.actions.as_deref(), self.jump_slain.as_ref());
        }
        if !dead && let Some(active) = s.actions.as_ref().filter(|a| a.updated) {
            active.apply_adjustments(ctx, s.trap_entry);
        }
        if c.flags & CONTROL_RAGE != 0
            && let Some(p) = &self.encounter
        {
            p.apply_rates(ctx);
        }

        if let Some(active) = &mut s.actions {
            active.apply_world(ctx, f, &self.zones, s.status, s.owner);
        }
        (next, continued)
    }
}
