//! A confirmed, continuously guided solo hunter can borrow body rotations.
//! Override only the inputs to GU's joint hierarchy pass. Leave the native
//! clock, action, collision root, equipment animation and recovery untouched.
pub(crate) mod reaction;
use super::Active;
use crate::gu::{read, set};
use alloc::{sync::Arc, vec::Vec};
use core::sync::atomic::{AtomicBool, AtomicU32, Ordering};
use gu_bindings::{
    geometry::Angle,
    hunter::{Hunter, party::Roster},
    monster::context::MonsterContext,
    sync::Shared,
};
use relink_gu::grip_track::{Bank, Joint, blend, turn, unit};

const GRIP_JOINT: u32 = 30;
const GRIP_TRACK: u32 = 31;
type Quat = [f32; 4];

struct Pose {
    owner: u32,
    target: u32,
    action: u16,
    stationary: Option<reaction::Stationary>,
    joints: Vec<(u32, Joint)>,
    applying: AtomicBool,
}
static ACTIVE: Shared<Option<Arc<Pose>>> = Shared::new(None);
static TARGET: AtomicU32 = AtomicU32::new(0);

pub(in crate::species::controller) fn install() {
    static INSTALLED: AtomicBool = AtomicBool::new(false);
    if !INSTALLED.swap(true, Ordering::AcqRel) {
        install!(gu_bindings::memory::text(), hierarchy);
    }
}

pub(super) fn clear(owner: u32) {
    if TARGET.load(Ordering::Relaxed) == 0 {
        return;
    }
    ACTIVE.with(|p| {
        if p.as_ref().is_some_and(|p| p.owner == owner) {
            TARGET.store(0, Ordering::Release);
            *p = None;
        }
    });
}

impl Active {
    pub(in crate::species::controller) fn grip_pose(
        &self,
        ctx: &MonsterContext<'_>,
        tracks: &Bank,
        allowed: bool,
        action: u32,
    ) {
        if !allowed || !self.updated || action >> 16 != 64 || !ctx.locally_owned() {
            return clear(self.actor);
        }
        let Some(h) = ctx.primary_hunter_actor() else {
            return clear(self.actor);
        };
        let Some(commands) = self.packet.commands.get(..self.packet.count as usize) else {
            return clear(self.actor);
        };
        let mut seen = 0u32;
        let mut joints = Vec::new();
        let mut request = None;
        for cmd in commands {
            if cmd.kind == GRIP_TRACK {
                if cmd.slot != 0 || request.is_some() || !joints.is_empty() {
                    return clear(self.actor);
                }
                request = Some(unsafe { cmd.data.grip_track });
                continue;
            }
            if cmd.kind == GRIP_JOINT && request.is_some() {
                return clear(self.actor);
            }
            if cmd.kind != GRIP_JOINT || cmd.slot >= 20 || seen & (1 << cmd.slot) != 0 {
                continue;
            }
            let q = unsafe { cmd.data.grip };
            if !(q.weight > 0. && q.weight <= 1.)
                || !q.offset.iter().all(|x| x.abs() <= 240.)
                || !unit(q.rotation)
            {
                continue;
            }
            seen |= 1 << cmd.slot;
            joints.push((cmd.slot, q));
        }
        if let Some(request) = request {
            let Some(pose) = tracks.sample(request) else {
                return clear(self.actor);
            };
            joints = pose;
        }
        if joints.is_empty() {
            return clear(self.actor);
        }
        let target = h.actor_address();
        let pose = Arc::new(Pose {
            owner: self.actor,
            target,
            action: action as u16,
            stationary: None,
            joints,
            applying: AtomicBool::new(false),
        });
        ACTIVE.with(|p| {
            *p = Some(pose);
            TARGET.store(target, Ordering::Release);
        });
    }
}

fn scoped(actor: u32, submit: impl FnOnce() -> u32) -> u32 {
    if actor == 0 || TARGET.load(Ordering::Acquire) != actor {
        return submit();
    }
    let Some(pose) = ACTIVE.with(|p| p.clone()).filter(|p| p.target == actor) else {
        return submit();
    };
    // The pose can be submitted after the owner tick. Check the actual
    // roster and damage state again before borrowing any character storage.
    let Some(roster) = (unsafe { Roster::current() }) else {
        return submit();
    };
    if roster.local() != actor || roster.iter().count() != 1 {
        return submit();
    }
    let Some(h) = (unsafe { Hunter::from_raw(actor) }) else {
        return submit();
    };
    if !h.is_quest() || !unsafe { h.is_alive() } {
        return submit();
    }
    if let Some(state) = &pose.stationary {
        if !state.valid(h) {
            return submit();
        }
    } else if h.current_action() != (64, pose.action) {
        return submit();
    }
    let count = unsafe { read::<u32>(actor, 0x490) };
    let joints = unsafe { read::<u32>(actor, 0x494) };
    let map = unsafe { read::<u32>(actor, 0x498) };
    if count == 0
        || count > 255
        || joints == 0
        || map == 0
        || pose.applying.swap(true, Ordering::AcqRel)
    {
        return submit();
    }
    let yaw = Angle::from_units(h.character().model_yaw()).radians();
    let mut saved = Vec::with_capacity(pose.joints.len());
    let mut pelvis = None;
    for &(id, joint) in &pose.joints {
        let slot = u32::from(unsafe { read::<u8>(map, id) });
        if slot >= count {
            continue;
        }
        let at = joints + 160 * slot;
        let old = unsafe { read::<Quat>(at, 96) };
        let (q, target) = if id == 0 && pose.stationary.is_none() {
            turn(joint.rotation, joint.offset, -yaw)
        } else {
            (joint.rotation, joint.offset)
        };
        let Some(q) = blend(old, q, joint.weight) else {
            continue;
        };
        if id == 0 {
            let pos = unsafe { read::<[f32; 3]>(at, 128) };
            let mixed: [f32; 3] =
                core::array::from_fn(|i| pos[i] + (target[i] - pos[i]) * joint.weight);
            pelvis = Some((at, pos));
            unsafe { set(at, 128, mixed) };
        }
        saved.push((at, old));
        unsafe { set(at, 96, q) };
    }
    let result = submit();
    for (at, rotation) in saved.into_iter().rev() {
        unsafe { set(at, 96, rotation) };
    }
    if let Some((at, pos)) = pelvis {
        unsafe { set(at, 128, pos) };
    }
    pose.applying.store(false, Ordering::Release);
    result
}

gu_hook! { 0x94e2a4,
unsafe fn hierarchy(actor: u32, order: u32, count: u32, flags: u32) -> u32 {
    scoped(actor, || unsafe { original!(actor,order,count,flags) })
}}
