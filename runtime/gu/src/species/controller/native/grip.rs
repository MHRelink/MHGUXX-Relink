//! Local-only guidance after GU has already accepted an ordinary body hit.
//! Store only values. No forced action, invulnerability changes or input lock.
use super::*;
use gu_bindings::geometry::world_offset;

#[derive(Default)]
pub(crate) struct Grip {
    last_hp: u32,
    left: f32,
    tumble: Option<u16>,
    guided: bool,
    sequence: Option<u16>,
    spent: u8,
    flight: Option<Flight>,
    landing: Option<(u32, u32, f32)>,
}

struct Flight {
    from: [f32; 3],
    to: [f32; 3],
    elapsed: f32,
}

impl Grip {
    pub(super) fn guided(&self) -> bool {
        self.guided
    }

    pub(super) fn landed(&self, ctx: &MonsterContext<'_>, v: &View) -> bool {
        self.landing.is_some_and(|(actor, action, remaining)| {
            remaining > 0.
                && v.base.flags & (REACTION | AREA_CHANGED | SEEK | SLAIN | ENTRY) == 0
                && v.hunter_action == action
                && v.hunter_hp != 0
                && ctx
                    .primary_hunter_actor()
                    .is_some_and(|h| h.actor_address() == actor)
        })
    }

    pub(super) fn update(
        &mut self,
        controller: &Controller,
        ctx: &MonsterContext<'_>,
        prev: Frame,
        exchange: &Exchange,
        confirmed: bool,
    ) {
        let v = &exchange.view;
        let f = &v.base;
        let c = &exchange.control;
        let strict = controller.grip_frames.is_some();
        if self.landed(ctx, v) {
            if let Some((_, _, left)) = &mut self.landing {
                *left -= f.delta;
            }
        } else {
            self.landing = None;
        }
        let requested = c.flags & CONTROL_GRIP != 0;
        let fresh = confirmed
            && self.last_hp > v.hunter_hp
            && (f.open_channels | prev.open_channels) != 0
            && v.hunter_action >> 16 == 64
            && (!strict || requested && f.flags & TARGET != 0);
        if fresh {
            *self = Self {
                left: f32::from(controller.grip_frames.unwrap_or(260)),
                // Fall actions only continue their matching initial tumble.
                tumble: match v.hunter_action as u16 {
                    initial @ (25 | 26 | 36) => Some(initial),
                    _ => None,
                },
                ..Self::default()
            };
        }
        self.last_hp = v.hunter_hp;
        let was_guided = core::mem::take(&mut self.guided);
        if self.left <= 0. {
            return;
        }
        self.left -= f.delta;
        self.tumble = match (self.tumble, v.hunter_action as u16) {
            (Some(25 | 26 | 33), 33) => Some(33),
            (Some(36 | 34), 34) => Some(34),
            // GU can turn the reverse fall face up on touchdown. This leg
            // is valid only during the throw that already owns the hunter.
            (Some(34), 33) if self.flight.is_some() => Some(33),
            (Some(old), current) if old == current => Some(old),
            _ => None,
        };
        if f.flags & (AREA_CHANGED | REACTION | SLAIN) != 0
            || v.hunter_hp == 0
            || v.hunter_action >> 16 != 64
            || strict
                && (!requested
                    || f.flags & (TARGET | SEEK) != TARGET
                    || !fresh && !was_guided
                    || self.left <= 0.)
        {
            self.left = 0.;
            return;
        }
        if requested
            && c.drop_watch < v.joint.len() as u32
            && v.joint_mask & (1 << c.drop_watch) != 0
        {
            self.guided = if f.delta == 0. {
                was_guided
            } else {
                self.guide(controller, ctx, prev, exchange, strict && was_guided)
            };
            if controller.trace && (f.flags & ENTRY != 0 || fresh || !self.guided && was_guided) {
                info!(
                    "monster grip={} remaining={} hand={}",
                    self.guided, self.left, c.drop_watch
                );
            }
        }
        if strict && !self.guided {
            self.left = 0.;
        }
    }

    fn guide(
        &mut self,
        controller: &Controller,
        ctx: &MonsterContext<'_>,
        prev: Frame,
        exchange: &Exchange,
        follow: bool,
    ) -> bool {
        let v = &exchange.view;
        let f = &v.base;
        let c = &exchange.control;
        let tumble = self.tumble.is_some() && c.flags & CONTROL_GRIP_TUMBLE != 0;
        let point = v.joint[c.drop_watch as usize];
        let cue = controller
            .node(f.movement as u16)
            .filter(|node| follow && (!node.grip_hits.is_empty() || node.grip_slam.is_some()));
        let Some(node) = cue else {
            return self.sequence.is_none()
                && ctx.guide_knocked_down_hunter(point, f.delta, tumble);
        };
        // One follow-up timeline per confirmed hold. A restart, rewind or
        // transition away from it cannot re-arm the same cues.
        if let Some(id) = self.sequence {
            if id != node.id || f.flags & ENTRY != 0 || f.sample < prev.sample {
                return false;
            }
        } else {
            self.sequence = Some(node.id);
        }
        if f.flags & END != 0 {
            return false;
        }
        let Some(hunter) = ctx.primary_hunter_actor() else {
            return false;
        };
        // A fast clip may cross both a follow-up and the start of the
        // throw in one tick. Resolve crossed cues after the same safety
        // checks on both paths, before applying any landing damage.
        let mut pay_hits = || {
            if f.flags & ENTRY == 0 {
                while let Some(&[at, loss]) = node.grip_hits.get(usize::from(self.spent)) {
                    if f.sample < f32::from(at) {
                        break;
                    }
                    self.spent += 1;
                    if prev.sample >= f32::from(at) {
                        continue;
                    }
                    if !near_joint(hunter.character().position(), point) {
                        return false;
                    }
                    unsafe { hunter.deal_environment_damage(i32::from(loss)) };
                    if controller.trace {
                        info!(
                            "monster grip hit move={} sample={} loss={}",
                            node.id, at, loss
                        );
                    }
                    if !unsafe { hunter.is_alive() } {
                        return false;
                    }
                }
            }
            true
        };
        if let Some(slam) = &node.grip_slam
            && f.sample >= f32::from(slam.at)
        {
            if self.flight.is_none() {
                if f.flags & ENTRY != 0 || prev.sample >= f32::from(slam.at) {
                    return false;
                }
                let mut to = world_offset(
                    f.position,
                    Angle::from_units(ctx.yaw()),
                    [0., 0., f32::from(slam.distance)],
                );
                let Some(floor) = hunter.character().floor_at(to) else {
                    return false;
                };
                to[1] = floor;
                self.flight = Some(Flight {
                    from: hunter.character().position(),
                    to,
                    elapsed: 0.,
                });
            }
            let flight = self.flight.as_mut().unwrap();
            flight.elapsed += f.delta;
            let t = (flight.elapsed / f32::from(slam.frames)).min(1.);
            let mut place =
                core::array::from_fn(|i| flight.from[i] + (flight.to[i] - flight.from[i]) * t);
            // Fixed endpoints with acceleration in GU units per frame².
            let duration = f32::from(slam.frames);
            place[1] += 0.5 * slam.gravity * duration * duration * t * (t - 1.);
            // The guidance service places the root 50 units below the joint.
            place[1] += 50.;
            if !ctx.guide_held_hunter(place, f.delta, tumble, controller.grip_pose) || !pay_hits() {
                return false;
            }
            if t < 1. {
                return true;
            }
            // Never pay out a slam on the other side of an obstruction, or
            // if the per-step speed limit left the actor short of the ground.
            let actual = hunter.character().position();
            if (0..3).all(|i| (actual[i] - flight.to[i]).abs() <= 60.) {
                unsafe { hunter.deal_environment_damage(i32::from(slam.loss)) };
                if controller.grip_pose && unsafe { hunter.is_alive() } {
                    // No further guidance or damage. Only the pose can blend
                    // out, and only while this exact knockdown continues.
                    self.landing = Some((hunter.actor_address(), v.hunter_action, 180.));
                }
                if controller.trace {
                    info!(
                        "monster grip slam move={} frames={} loss={}",
                        node.id, flight.elapsed, slam.loss
                    );
                }
            }
            return false;
        }
        // This checks local ownership, single-player roster, live quest
        // hunter, current damage action, distance, floor and terrain.
        if !ctx.guide_held_hunter(point, f.delta, tumble, controller.grip_pose) {
            return false;
        }
        pay_hits()
    }
}

fn near_joint(pos: [f32; 3], point: [f32; 3]) -> bool {
    (0..3).all(|i| (pos[i] - point[i]).abs() <= 240.)
}
