//! Synchronized hunter body tracks. Sampling has no clock or actor state.
//! Only the controller can authorize a pose and submit it to GU for one tick.
use alloc::vec::Vec;
use serde::Deserialize;

type Quat = [f32; 4];

#[derive(Clone, Copy)]
#[repr(C)]
pub struct Joint {
    pub rotation: Quat,
    pub offset: [f32; 3],
    pub weight: f32,
}

#[derive(Clone, Copy)]
#[repr(C)]
pub struct Request {
    pub track: u32,
    pub sample: f32,
    pub yaw: f32,
    pub weight: f32,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Channel {
    joint: u8,
    rotations: Vec<Quat>,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Track {
    id: u16,
    frames: u16,
    loop_from: Option<u16>,
    joints: Vec<Channel>,
    #[serde(default)]
    offsets: Vec<[f32; 3]>,
}

#[derive(Default, Deserialize)]
#[serde(try_from = "Vec<Track>")]
pub struct Bank(Vec<Track>);

impl TryFrom<Vec<Track>> for Bank {
    type Error = &'static str;

    fn try_from(mut tracks: Vec<Track>) -> Result<Self, Self::Error> {
        if tracks.len() > 64 {
            return Err("too many grip tracks");
        }
        tracks.sort_unstable_by_key(|t| t.id);
        if tracks.windows(2).any(|w| w[0].id == w[1].id) {
            return Err("duplicate grip track ID");
        }
        for t in &tracks {
            if !(1..=600).contains(&t.frames)
                || t.loop_from.is_some_and(|n| n >= t.frames)
                || !(1..=20).contains(&t.joints.len())
            {
                return Err("invalid grip track length, loop or joint count");
            }
            let complete = |n| n == 1 || n == usize::from(t.frames);
            let mut seen = 0u32;
            for c in &t.joints {
                if c.joint >= 20 || seen & (1 << c.joint) != 0 {
                    return Err("invalid or duplicate grip track joint");
                }
                seen |= 1 << c.joint;
                if !complete(c.rotations.len()) || c.rotations.iter().any(|&q| !unit(q)) {
                    return Err("incomplete or invalid grip track rotations");
                }
            }
            // Bound the horizontal radius so every possible heading stays
            // within the per-axis limits of a world-space GRIP_JOINT.
            if (seen & 1 != 0 && !complete(t.offsets.len()))
                || (seen & 1 == 0 && !t.offsets.is_empty())
                || !t
                    .offsets
                    .iter()
                    .all(|&[x, y, z]| y.abs() <= 240. && x * x + z * z <= 240. * 240.)
            {
                return Err("invalid or unpaired grip track root offsets");
            }
        }
        Ok(Self(tracks))
    }
}

impl Bank {
    pub fn is_empty(&self) -> bool {
        self.0.is_empty()
    }

    pub fn sample(&self, request: Request) -> Option<Vec<(u32, Joint)>> {
        let Request {
            track,
            sample,
            yaw,
            weight,
        } = request;
        if !(0.0..=65535.).contains(&sample)
            || !(weight > 0. && weight <= 1.)
            || !(-360.0..=360.).contains(&yaw)
        {
            return None;
        }
        let id = u16::try_from(track).ok()?;
        let t = &self.0[self.0.binary_search_by_key(&id, |t| t.id).ok()?];
        let frames = usize::from(t.frames);
        let whole = sample as usize;
        let fraction = sample - whole as f32;
        let first = if whole < frames {
            whole
        } else {
            let start = usize::from(t.loop_from?);
            start + (whole - frames) % (frames - start)
        };
        let next = if first + 1 < frames {
            first + 1
        } else {
            t.loop_from.map_or(first, usize::from)
        };
        let mut pose = Vec::with_capacity(t.joints.len());
        for channel in &t.joints {
            let keys = &channel.rotations;
            let mut rotation = blend(key(keys, first), key(keys, next), fraction)?;
            let mut offset = [0.; 3];
            if channel.joint == 0 {
                let a = key(&t.offsets, first);
                let b = key(&t.offsets, next);
                offset = core::array::from_fn(|i| a[i] + (b[i] - a[i]) * fraction);
                (rotation, offset) = turn(rotation, offset, yaw.to_radians());
            }
            pose.push((
                u32::from(channel.joint),
                Joint {
                    rotation,
                    offset,
                    weight,
                },
            ));
        }
        Some(pose)
    }
}

// A one-key channel is constant. Validation excludes every other short array.
fn key<T: Copy>(values: &[T], frame: usize) -> T {
    values[if values.len() == 1 { 0 } else { frame }]
}

fn dot(a: Quat, b: Quat) -> f32 {
    a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]
}

pub fn unit(q: Quat) -> bool {
    (0.98..=1.02).contains(&dot(q, q))
}

pub fn blend(a: Quat, b: Quat, w: f32) -> Option<Quat> {
    let t = if dot(a, b) < 0. { -w } else { w };
    let q = core::array::from_fn(|i| (1. - w) * a[i] + t * b[i]);
    let len = libm::sqrtf(dot(q, q));
    (len.is_finite() && len > 0.0001).then(|| q.map(|x| x / len))
}

/// Rotate the root orientation and its offset together around the vertical axis.
pub fn turn([x, y, z, w]: Quat, [dx, dy, dz]: [f32; 3], yaw: f32) -> (Quat, [f32; 3]) {
    let (s, c) = libm::sincosf(0.5 * yaw);
    let (sn, cs) = libm::sincosf(yaw);
    (
        [c * x + s * z, c * y + s * w, c * z - s * x, c * w - s * y],
        [cs * dx + sn * dz, dy, cs * dz - sn * dx],
    )
}

#[cfg(test)]
mod tests;
