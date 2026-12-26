//! Source paths within a GU enemy ARC, without a filename extension.
use core::ffi::CStr;

/// Number of language slots indexed by GU's language byte (`0..=8`:
/// `jpn, eng, fre, spa, ger, ita, kor, chT, chS`).
pub const LANGUAGE_SLOTS: usize = 9;

#[derive(Clone, Copy)]
#[repr(u8)]
pub enum ResourceSlot {
    Model = 0,
    TailModel = 1,
    ExtraModel = 2,
    ModelProperties = 3,
    Motion0 = 4,
    Motion1,
    Motion2,
    Motion3,
    Motion4,
    Motion5,
    Motion6,
    CameraMotion,
    SoundCall,
    SoundBank,
    SoundPointsCommon,
    SoundPointsUnique,
    EffectCommon,
    EffectUnique,
    EffectMotion0,
    EffectMotion1,
    EffectMotion2,
    EffectMotion3,
    EffectMotion4,
    EffectMotion5,
    EffectMotion6,
    Shell,
    Attack,
    ExtraAttack,
    HitSize,
    ExtraHitSize,
    Body,
    CameraBody,
    BaseParameters,
    Tuning,
    Parts,
    MotionParameters = 35, // FUP. Slot 36 is reserved for actor-specific handling.
    Commands = 37,
    Hyper,
    HyperG,
    AreaLink,
    AreaEat,
    MapInfo,
    AreaSelect,
    AreaPatrol,
    OptionalMotion,
    Carve0,
    Carve1,
    Carve2,
    Carve3,
    Carve4,
}

impl ResourceSlot {
    pub fn from_id(id: u8) -> Option<Self> {
        use ResourceSlot::*;
        const SLOTS: &[ResourceSlot] = &[
            Model, TailModel, ExtraModel, ModelProperties, Motion0, Motion1, Motion2, Motion3, Motion4, Motion5, Motion6, CameraMotion, SoundCall, SoundBank, SoundPointsCommon, SoundPointsUnique, EffectCommon, EffectUnique, EffectMotion0, EffectMotion1, EffectMotion2, EffectMotion3, EffectMotion4, EffectMotion5, EffectMotion6, Shell, Attack, ExtraAttack, HitSize, ExtraHitSize, Body, CameraBody, BaseParameters, Tuning, Parts, MotionParameters, Commands, Hyper, HyperG, AreaLink, AreaEat, MapInfo, AreaSelect, AreaPatrol, OptionalMotion, Carve0, Carve1, Carve2, Carve3, Carve4,
        ];
        SLOTS.iter().copied().find(|&slot| slot as u8 == id)
    }
}

pub struct Resource {
    pub slot: ResourceSlot,
    pub path: &'static CStr,
}

/// Display name configuration for a registered species or variant.
#[derive(Clone, Copy)]
pub enum SpeciesName {
    /// Inherit the display name from the native resource/actor base species.
    Inherit,
    /// Single UTF-8 name used for all languages.
    Single(&'static CStr),
    /// Per-language UTF-8 names indexed by GU language byte (`0..=8`).
    /// `None` entries fall back to `eng` (`[1]`) or the first `Some` entry.
    Localized([Option<&'static CStr>; LANGUAGE_SLOTS]),
}

/// Species icon shown in quest counters, target lock-on, and monster records.
#[derive(Clone, Copy)]
pub enum SpeciesIcon {
    /// Inherit the icon from the native template species.
    Inherit,
    /// Zero-based GU monster atlas tile (`0..=195`).
    Atlas(u32),
    /// One-based icon code (`>= 197`) and a resident, extensionless GU TEX path.
    ///
    /// Codes `197..=255` can be stored directly in a quest `EXT` byte; codes `>= 256`
    /// require declaring the slot in the quest manifest's `icons` field.
    Texture { code: u32, path: &'static CStr },
}

#[derive(Clone, PartialEq, Eq)]
#[repr(C)]
#[doc(hidden)]
pub struct ResourceKeys {
    pub paths: [u32; 51],
    pub present: [u32; 2],
}

impl ResourceKeys {
    pub const EMPTY: Self = Self {
        paths: [0; 51],
        present: [0; 2],
    };

    pub fn is_empty(&self) -> bool {
        self.present == [0, 0]
    }

    pub fn compile(resources: &[Resource]) -> Option<Self> {
        let mut keys = Self::EMPTY;
        for resource in resources {
            let slot = resource.slot as usize;
            let mask = 1 << (slot % 32);
            let path = resource.path.to_bytes();
            if path.is_empty()
                || path.len() >= 64
                || !path.is_ascii()
                || path.contains(&b'/')
                || keys.present[slot / 32] & mask != 0
            {
                return None;
            }
            let mut crc = u32::MAX;
            for &b in path {
                crc ^= u32::from(b);
                for _ in 0..8 {
                    crc = (crc >> 1) ^ (0xedb88320 & 0u32.wrapping_sub(crc & 1));
                }
            }
            keys.paths[slot] = crc;
            keys.present[slot / 32] |= mask;
        }
        Some(keys)
    }
}
