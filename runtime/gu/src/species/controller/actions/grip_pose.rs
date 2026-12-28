//! A confirmed, continuously guided solo hunter can borrow body rotations.
//! Override only the inputs to GU's joint hierarchy pass. Leave the native
//! clock, action, collision root, equipment animation and recovery untouched.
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

const GRIP_JOINT: u32 = 30;
type Quat = [f32; 4];
#[derive(Clone, Copy)]
#[repr(C)]
pub(super) struct Joint {
    rotation: Quat,
    offset: [f32; 3],
    weight: f32,
}

struct Pose {
    owner: u32,
    target: u32,
    action: u16,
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
        allowed: bool,
        action: u32,
    ) {
        if !allowed || !self.updated || action >> 16 != 64 || !ctx.locally_owned() {
            return clear(self.actor);
        }
        let Some(h) = ctx.primary_hunter_actor() else {
            return clear(self.actor);
        };
        let mut seen = 0u32;
        let mut joints = Vec::new();
        for cmd in self.packet.commands.iter().take(self.packet.count as usize) {
            if cmd.kind != GRIP_JOINT || cmd.slot >= 20 || seen & (1 << cmd.slot) != 0 {
                continue;
            }
            let q = unsafe { cmd.data.grip };
            if !(q.weight > 0. && q.weight <= 1.)
                || !q.offset.iter().all(|x| x.abs() <= 240.)
                || !(0.98..=1.02).contains(&dot(q.rotation, q.rotation))
            {
                continue;
            }
            seen |= 1 << cmd.slot;
            joints.push((cmd.slot, q));
        }
        if joints.is_empty() {
            return clear(self.actor);
        }
        let target = h.actor_address();
        let pose = Arc::new(Pose {
            owner: self.actor,
            target,
            action: action as u16,
            joints,
            applying: AtomicBool::new(false),
        });
        ACTIVE.with(|p| {
            *p = Some(pose);
            TARGET.store(target, Ordering::Release);
        });
    }
}

fn dot(a: Quat, b: Quat) -> f32 {
    a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]
}

fn blend(a: Quat, b: Quat, w: f32) -> Option<Quat> {
    let t = if dot(a, b) < 0. { -w } else { w };
    let q = core::array::from_fn(|i| (1. - w) * a[i] + t * b[i]);
    let len = libm::sqrtf(dot(q, q));
    (len.is_finite() && len > 0.0001).then(|| q.map(|x| x / len))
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
    if !h.is_quest() || !unsafe { h.is_alive() } || h.current_action() != (64, pose.action) {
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
    let (s, c) = libm::sincosf(-0.5 * yaw);
    let mut saved = Vec::with_capacity(pose.joints.len());
    let mut pelvis = None;
    for &(id, joint) in &pose.joints {
        let slot = u32::from(unsafe { read::<u8>(map, id) });
        if slot >= count {
            continue;
        }
        let at = joints + 160 * slot;
        let old = unsafe { read::<Quat>(at, 96) };
        let mut q = joint.rotation;
        if id == 0 {
            let [x, y, z, w] = q;
            q = [c * x + s * z, c * y + s * w, c * z - s * x, c * w - s * y];
        }
        let Some(q) = blend(old, q, joint.weight) else {
            continue;
        };
        if id == 0 {
            let [x, y, z] = joint.offset;
            let (sn, cs) = libm::sincosf(-yaw);
            let target = [cs * x + sn * z, y, cs * z - sn * x];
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
