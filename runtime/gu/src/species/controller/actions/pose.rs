//! Optional read-only simulation-space attachment transforms. No guest
//! pointers, skinning buffers or draw hooks are exposed to controllers.
use gu_bindings::{monster::context::MonsterContext, scene::camera};

const JOINTS: usize = 64;
const CAMERA: u32 = 1;

#[repr(C)]
pub(super) struct Snapshot {
    pub(super) size: u32,
    version: u32,
    instance: u32,
    flags: u32,
    count: u32,
    mask: [u32; 2],
    projection: [f32; 4],
    eye: [f32; 3],
    up: [f32; 3],
    target: [f32; 3],
    axes: [[[f32; 3]; 4]; JOINTS],
}

impl Snapshot {
    pub(super) const fn empty() -> Self {
        Self {
            size: 0,
            version: 1,
            instance: 0,
            flags: 0,
            count: 0,
            mask: [0; 2],
            projection: [0.; 4],
            eye: [0.; 3],
            up: [0.; 3],
            target: [0.; 3],
            axes: [[[0.; 3]; 4]; JOINTS],
        }
    }

    pub(super) fn observe(&mut self, ctx: &MonsterContext<'_>, instance: u32, joints: &[u8]) {
        // The controller cannot change its declaration during an instance.
        if joints.is_empty() {
            return;
        }
        self.size = size_of::<Self>() as u32;
        self.instance = instance;
        self.count = joints.len() as u32;
        self.mask = [0; 2];
        self.flags = 0;
        for (i, &id) in joints.iter().enumerate() {
            let dst = &mut self.axes[i];
            *dst = [[0.; 3]; 4];
            if let Some(m) = ctx.character().joint_transform(id.into())
                && m.iter().all(|v| v.is_finite())
            {
                for (v, axis) in dst.iter_mut().zip(m.chunks_exact(4)) {
                    v.copy_from_slice(&axis[..3]);
                }
                self.mask[i / 32] |= 1 << (i % 32);
            }
        }
        // A missing or invalid camera must not suppress attachment points or
        // return stale camera parameters from the preceding simulation tick.
        self.projection = [0.; 4];
        self.eye = [0.; 3];
        self.up = [0.; 3];
        self.target = [0.; 3];
        if let Some(cam) = unsafe { camera::world_projection() } {
            self.flags = CAMERA;
            self.projection = cam.projection;
            self.eye = cam.eye;
            self.up = cam.up;
            self.target = cam.target;
        }
    }
}
