//! Short, in-place reactions for a local hunter. GU still owns locomotion,
//! collision, damage, UI and recovery. A pose can consume only one gameplay
//! input poll and must be resubmitted each simulation step.
use super::{
    ACTIVE, Active, Arc, AtomicBool, AtomicU32, Bank, Hunter, MonsterContext, Ordering, Pose,
    Roster, TARGET, clear, read, set,
};
use crate::species::controller::{
    AREA_CHANGED, CAPTURED, Frame, REPLICA, RETIRED, RIDING, SEEK, SLAIN, SUSPEND,
};
use gu_bindings::{
    hunter::party::Member,
    weapon::style::{input, movement},
};

use relink_gu::reaction::{NO_STICK, next_age, struggle};

const COMMAND: u32 = 32;
const SOLO: u32 = 1 << 19;
const READY: u32 = 1 << 20;
const PLAYING: u32 = 1 << 21;
const STRUGGLE: u32 = 1 << 22;
const COLD_IMMUNE: u32 = 1 << 23;
const HOT_DRINK: u32 = 1 << 24;

pub(super) struct Stationary {
    member: Member,
    area: u8,
    age: f32,
    poll: AtomicBool,
    struggle: AtomicBool,
    stick: AtomicU32,
}

fn free(h: Hunter<'_>) -> bool {
    let action = h.current_action();
    (movement::ground_idle(action) || movement::sheathed_movement(action))
        && !h.airborne()
        && !unsafe { h.is_restrained() }
}

impl Stationary {
    pub(super) fn valid(&self, h: Hunter<'_>) -> bool {
        h.actor_address() == self.member.actor
            && h.area() == self.area
            && !unsafe { crate::gu::online() }
            && self.member.current()
            && free(h)
    }
}

fn previous(actor: u32) -> Option<Arc<Pose>> {
    if actor == 0 || TARGET.load(Ordering::Acquire) != actor {
        return None;
    }
    ACTIVE.with(|p| p.clone()).filter(|p| p.target == actor)
}

// Never consume global input, camera, menus or any remote hunter's commands.
pub(crate) fn filter_reaction(actor: u32) -> bool {
    let Some(pose) = previous(actor) else {
        return false;
    };
    let Some(s) = &pose.stationary else {
        return false;
    };
    if !s.poll.swap(false, Ordering::AcqRel) {
        return false;
    }
    let Some(roster) = (unsafe { Roster::current() }) else {
        return false;
    };
    if roster.local() != actor || roster.iter().count() != 1 {
        return false;
    }
    let Some(h) = (unsafe { s.member.hunter() }) else {
        return false;
    };
    if !h.is_quest()
        || !unsafe { h.is_alive() }
        || !s.valid(h)
        || !unsafe { input::commands_enabled(actor) }
        || unsafe { input::item_selector_active(actor) }
    {
        return false;
    }
    unsafe {
        let mut pad = input::Buttons::filtered(actor);
        let stick = if read::<i16>(actor, 5136) > 0 {
            u32::from(read::<u16>(actor, 5132))
        } else {
            NO_STICK
        };
        let old = s.stick.swap(stick, Ordering::Relaxed);
        if struggle(pad.pressed, old, stick) {
            s.struggle.store(true, Ordering::Release);
        }
        // Only the quest hunter's filtered buttons. Native input remains intact.
        let mask = !0x11f0;
        pad.pressed &= mask;
        pad.held &= mask;
        pad.released &= mask;
        pad.previous_pressed &= mask;
        set(actor, 5108, pad);
        set(actor, 5136, 0i16);
    }
    true
}

fn local(ctx: &MonsterContext<'_>, f: Frame) -> Option<Member> {
    if f.flags & (RETIRED | SUSPEND | RIDING | REPLICA | SLAIN | SEEK | CAPTURED | AREA_CHANGED)
        != 0
        || !ctx.locally_owned()
        || !super::super::solo_quest(ctx, f.area)
    {
        return None;
    }
    let roster = unsafe { Roster::current() }?;
    let h = ctx.primary_hunter_actor()?;
    if h.actor_address() != roster.local()
        || !h.is_quest()
        || !unsafe { h.is_alive() }
        || u32::from(h.area()) != f.area
    {
        return None;
    }
    roster.find(h.actor_address())
}

pub(in crate::species::controller) fn reaction_signals(ctx: &MonsterContext<'_>, f: Frame) -> u32 {
    let Some(member) = local(ctx, f) else {
        return 0;
    };
    let Some(h) = (unsafe { member.hunter() }) else {
        return 0;
    };
    let mut flags = SOLO;
    // GU 2A6CA8: hot drink, environmental protection and the three cold skills.
    unsafe {
        if read::<u32>(member.actor, 10304) & 0x400 != 0 {
            flags |= HOT_DRINK;
        }
        if read::<u32>(member.actor, 10328) & 0x80 != 0
            || h.has_skill(18)
            || h.has_skill(20)
            || h.has_skill(322)
        {
            flags |= COLD_IMMUNE;
        }
    }
    if !free(h) {
        return flags;
    }
    if let Some(pose) = previous(member.actor) {
        if pose.owner != ctx.actor_address() {
            return flags;
        }
        if let Some(s) = &pose.stationary
            && s.member == member
            && f.area == u32::from(s.area)
        {
            flags |= PLAYING;
            if s.struggle.load(Ordering::Acquire) {
                flags |= STRUGGLE;
            }
        }
    }
    flags | READY
}

impl Active {
    pub(in crate::species::controller) fn stationary_pose(
        &self,
        ctx: &MonsterContext<'_>,
        f: Frame,
        tracks: &Bank,
        limit: u16,
    ) {
        let Some(commands) = self.packet.commands.get(..self.packet.count as usize) else {
            return clear(self.actor);
        };
        let mut requests = commands.iter().filter(|cmd| cmd.kind == COMMAND);
        let Some(cmd) = requests.next() else {
            return clear(self.actor);
        };
        if !self.updated
            || cmd.slot != 0
            || requests.next().is_some()
            || commands
                .iter()
                .any(|c| matches!(c.kind, super::GRIP_TRACK | super::GRIP_JOINT))
        {
            return clear(self.actor);
        }
        let Some(member) = local(ctx, f) else {
            return clear(self.actor);
        };
        let Some(h) = (unsafe { member.hunter() }) else {
            return clear(self.actor);
        };
        if !free(h) {
            return clear(self.actor);
        }
        let target = member.actor;
        let mut previous_age = None;
        let mut stick = NO_STICK;
        let mut pending = false;
        if let Some(prior) = previous(target) {
            if prior.owner != self.actor {
                return;
            }
            let Some(s) = &prior.stationary else {
                return clear(self.actor);
            };
            if s.member != member || h.area() != s.area {
                return clear(self.actor);
            }
            previous_age = Some(s.age);
            stick = s.stick.load(Ordering::Relaxed);
            pending = f.delta == 0. && s.struggle.load(Ordering::Acquire);
        }
        let Some(age) = next_age(previous_age, f.delta, limit) else {
            return clear(self.actor);
        };
        let Some(joints) = tracks.sample(unsafe { cmd.data.grip_track }) else {
            return clear(self.actor);
        };
        let pose = Arc::new(Pose {
            owner: self.actor,
            target,
            action: 0,
            stationary: Some(Stationary {
                member,
                area: h.area(),
                age,
                poll: AtomicBool::new(f.delta > 0.),
                struggle: AtomicBool::new(pending),
                stick: AtomicU32::new(stick),
            }),
            joints,
            applying: AtomicBool::new(false),
        });
        ACTIVE.with(|p| {
            *p = Some(pose);
            TARGET.store(target, Ordering::Release);
        });
    }
}
