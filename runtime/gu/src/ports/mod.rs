//! Controller ports from mhgu-mods 0f76432 and the 20261227 Frontier handoff.
#[cfg(feature = "accel-axe")]
mod accel_axe;
mod damage_numbers;
#[cfg(feature = "dual-blades-extreme")]
mod dual_blades_extreme;
#[cfg(feature = "em007_11-varusaburosu")]
mod em007_11_varusaburosu;
#[cfg(feature = "em057_01-stygian-zinogre")]
mod em057_01_stygian_zinogre;
#[cfg(feature = "em057_11-howling-zinogre")]
mod em057_11_howling_zinogre;
#[cfg(feature = "em090-dalamadur")]
mod em090_dalamadur;
#[cfg(feature = "em110-supremacy-doragyurosu")]
mod em110_supremacy_doragyurosu;
#[cfg(feature = "em111-voljang")]
mod em111_voljang;
#[allow(dead_code)]
mod frontier;
#[cfg(feature = "great-sword-extreme")]
mod great_sword_extreme;
#[cfg(feature = "gunlance-extreme")]
mod gunlance_extreme;
#[cfg(any(
    feature = "hammer-extreme",
    feature = "hunting-horn-extreme",
    feature = "lance-extreme"
))]
mod handoff;
#[cfg(feature = "long-sword-extreme")]
mod long_sword_extreme;
pub(crate) mod magnet_spike;
mod maps;
#[cfg(feature = "accel-axe")]
mod mhxr_sdk;
#[cfg(feature = "switch-axe-extreme")]
mod switch_axe_extreme;
#[cfg(feature = "sword-shield-extreme")]
mod sword_shield_extreme;
mod tables;
#[cfg(feature = "tarnished")]
mod tarnished;
mod tonfa;

use crate::save::fs;
use alloc::{boxed::Box, ffi::CString, format, string::String, vec::Vec};
use core::sync::atomic::{AtomicPtr, Ordering};
use gu_bindings::{particle::Bank, weapon::style::action::Actions};
use serde::Deserialize;

pub(super) const OPTIONAL_SERVICES: &[&core::ffi::CStr] =
    &[damage_numbers::api::SERVICE_NAME, frontier::trail::NAME];

#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord, Deserialize)]
#[serde(rename_all = "kebab-case")]
pub(crate) enum Port {
    Tonfa,
    MagnetSpike,
    FrontierEquipment,
    FrontierMaps,
    Mh4uMaps,
    MhguUtilities,
    #[cfg(feature = "accel-axe")]
    #[serde(rename = "accel-axe")]
    AccelAxe,
    #[cfg(feature = "dual-blades-extreme")]
    #[serde(rename = "dual-blades-extreme")]
    DualBladesExtreme,
    #[cfg(feature = "em007_11-varusaburosu")]
    #[serde(rename = "em007_11-varusaburosu")]
    Em00711Varusaburosu,
    #[cfg(feature = "em057_01-stygian-zinogre")]
    #[serde(rename = "em057_01-stygian-zinogre")]
    Em05701StygianZinogre,
    #[cfg(feature = "em057_11-howling-zinogre")]
    #[serde(rename = "em057_11-howling-zinogre")]
    Em05711HowlingZinogre,
    #[cfg(feature = "em090-dalamadur")]
    #[serde(rename = "em090-dalamadur")]
    Em090Dalamadur,
    #[cfg(feature = "em110-supremacy-doragyurosu")]
    #[serde(rename = "em110-supremacy-doragyurosu")]
    Em110SupremacyDoragyurosu,
    #[cfg(feature = "em111-voljang")]
    #[serde(rename = "em111-voljang")]
    Em111Voljang,
    #[cfg(feature = "great-sword-extreme")]
    #[serde(rename = "great-sword-extreme")]
    GreatSwordExtreme,
    #[cfg(feature = "gunlance-extreme")]
    #[serde(rename = "gunlance-extreme")]
    GunlanceExtreme,
    #[cfg(feature = "hammer-extreme")]
    HammerExtreme,
    #[cfg(feature = "hunting-horn-extreme")]
    HuntingHornExtreme,
    #[cfg(feature = "lance-extreme")]
    LanceExtreme,
    #[cfg(feature = "long-sword-extreme")]
    #[serde(rename = "long-sword-extreme")]
    LongSwordExtreme,
    #[cfg(feature = "switch-axe-extreme")]
    #[serde(rename = "switch-axe-extreme")]
    SwitchAxeExtreme,
    #[cfg(feature = "sword-shield-extreme")]
    #[serde(rename = "sword-shield-extreme")]
    SwordShieldExtreme,
    #[cfg(feature = "tarnished")]
    #[serde(rename = "tarnished")]
    Tarnished,
}

// Validation owns its scratch bytes. Only a committed port publishes process-lifetime
// data; render callbacks must never observe a partial or replaced program.
struct Slot(AtomicPtr<Tables>);
impl Slot {
    const fn new() -> Self {
        Self(AtomicPtr::new(core::ptr::null_mut()))
    }
    fn get(&self) -> &'static Tables {
        unsafe { self.0.load(Ordering::Acquire).as_ref().unwrap() }
    }
}

#[derive(Default)]
struct Program {
    program: Vec<u8>,
    actions: Actions,
    weights: [u8; 2],
    effects: usize,
    shot: (f32, f32),
    bind_contact: (f32, f32),
    evade_radius: f32,
    shock_capsule: (f32, f32),
    motion_fx: Vec<u8>,
    tracks: Vec<u8>,
    extra: Vec<u8>,
    dragon: Vec<u8>,
    spans: Vec<u8>,
}
struct Tables {
    data: Program,
    routes: usize,
    fx: Bank,
}
impl core::ops::Deref for Tables {
    type Target = Program;
    fn deref(&self) -> &Program {
        &self.data
    }
}

pub(crate) struct Prepared(
    Port,
    Option<Box<(Program, Vec<u8>, &'static core::ffi::CStr)>>,
);

impl Port {
    pub(crate) fn style(self) -> Option<u16> {
        match self {
            Self::Tonfa => Some(17),
            Self::MagnetSpike => Some(16),
            #[cfg(feature = "accel-axe")]
            Self::AccelAxe => Some(18),
            #[cfg(feature = "dual-blades-extreme")]
            Self::DualBladesExtreme => Some(11),
            #[cfg(feature = "great-sword-extreme")]
            Self::GreatSwordExtreme => Some(10),
            #[cfg(feature = "gunlance-extreme")]
            Self::GunlanceExtreme => Some(15),
            #[cfg(feature = "hammer-extreme")]
            Self::HammerExtreme => Some(51002),
            #[cfg(feature = "hunting-horn-extreme")]
            Self::HuntingHornExtreme => Some(51212),
            #[cfg(feature = "lance-extreme")]
            Self::LanceExtreme => Some(51003),
            #[cfg(feature = "long-sword-extreme")]
            Self::LongSwordExtreme => Some(12),
            #[cfg(feature = "switch-axe-extreme")]
            Self::SwitchAxeExtreme => Some(13),
            #[cfg(feature = "sword-shield-extreme")]
            Self::SwordShieldExtreme => Some(14),
            #[cfg(feature = "tarnished")]
            Self::Tarnished => Some(100),
            _ => None,
        }
    }
    pub(crate) fn icon(self) -> Option<u8> {
        match self {
            Self::Tonfa => Some(254),
            Self::MagnetSpike => Some(255),
            #[cfg(feature = "accel-axe")]
            Self::AccelAxe => Some(253),
            #[cfg(feature = "tarnished")]
            Self::Tarnished => Some(252),
            _ => None,
        }
    }
    pub(crate) fn map(self) -> Option<u8> {
        match self {
            Self::FrontierMaps => Some(70),
            Self::Mh4uMaps => Some(60),
            _ => None,
        }
    }
    pub(crate) fn species(self) -> Vec<&'static gu_bindings::monster::species::SpeciesDefinition> {
        match self {
            #[cfg(feature = "em007_11-varusaburosu")]
            Self::Em00711Varusaburosu => alloc::vec![&em007_11_varusaburosu::SPECIES],
            #[cfg(feature = "em057_01-stygian-zinogre")]
            Self::Em05701StygianZinogre => alloc::vec![&em057_01_stygian_zinogre::SPECIES],
            #[cfg(feature = "em057_11-howling-zinogre")]
            Self::Em05711HowlingZinogre => alloc::vec![&em057_11_howling_zinogre::SPECIES],
            #[cfg(feature = "em090-dalamadur")]
            Self::Em090Dalamadur => alloc::vec![
                &em090_dalamadur::dalamadur::BODY,
                &em090_dalamadur::dalamadur::TAIL,
                &em090_dalamadur::shah::BODY,
                &em090_dalamadur::shah::TAIL,
            ],
            #[cfg(feature = "em110-supremacy-doragyurosu")]
            Self::Em110SupremacyDoragyurosu => alloc::vec![&em110_supremacy_doragyurosu::SPECIES],
            #[cfg(feature = "em111-voljang")]
            Self::Em111Voljang => alloc::vec![&em111_voljang::SPECIES],

            _ => Vec::new(),
        }
    }
    pub(crate) fn prepare(self) -> Result<Prepared, String> {
        #[cfg(any(
            feature = "hammer-extreme",
            feature = "hunting-horn-extreme",
            feature = "lance-extreme"
        ))]
        if !handoff::prepare(self) {
            return Err(format!("unsupported GU 1.4.0 weapon ABI for {self:?}"));
        }
        if self == Self::MhguUtilities && !damage_numbers::available() {
            return Err("duplicate damage numbers service".into());
        }
        let (name, slot, bank) = match self {
            Self::Tonfa => ("tonfa", &tonfa::TABLES, cr"effect\frontier_tf\particles"),
            Self::MagnetSpike => (
                "magnet-spike",
                &magnet_spike::TABLES,
                cr"effect\frontier_ms\particles",
            ),
            _ => return Ok(Prepared(self, None)),
        };
        if !slot.0.load(Ordering::Acquire).is_null() {
            return Err(format!("occupied port {name}"));
        }
        let tf = matches!(self, Self::Tonfa);
        let load = |file: &str| {
            let path = CString::new(format!(
                "{}:/nativeNX/relink/{name}/{file}",
                fs::romfs_mount()
            ))
            .unwrap();
            fs::read(&path, 1024 * 1024)?.ok_or_else(|| format!("missing {path:?}"))
        };
        let bytes = load(if tf {
            "tonfa.ftfa"
        } else {
            "magnet_spike.fmsa"
        })?;
        let mut data =
            tables::parse(bytes, tf).ok_or_else(|| format!("invalid {name} action tables"))?;
        let routes = load(if tf {
            "routes.bin"
        } else {
            "frontier_ms_routes.bin"
        })?;
        data.motion_fx = load(if tf {
            "motion_fx.bin"
        } else {
            "frontier_ms_motion_fx.bin"
        })?;
        data.tracks = load(if tf {
            "frontier_tf_sound.flse"
        } else {
            "frontier_ms_sound.flse"
        })?;
        if tf {
            data.dragon = load("dragon.bin")?;
            data.spans = load("trail_spans.bin")?;
            data.extra = load("pierce_offsets.bin")?;
        } else {
            data.extra = load("frontier_ms_selectors.bin")?;
        }
        if !tables::valid_media(&data, &routes, tf) {
            return Err(format!("invalid {name} effect or cue tables"));
        }
        Ok(Prepared(self, Some(Box::new((data, routes, bank)))))
    }
}

impl Prepared {
    pub(crate) fn install(self) -> Result<(), String> {
        let Self(port, prepared) = self;
        if let Some(data) = prepared {
            let (data, routes, bank) = *data;
            let tables = Box::new(Tables {
                data,
                routes: routes.len() / 4,
                fx: Bank::new(bank, routes.leak()),
            });
            let slot = if port == Port::Tonfa {
                &tonfa::TABLES
            } else {
                &magnet_spike::TABLES
            };
            slot.0.store(Box::into_raw(tables), Ordering::Release);
        }
        let ok = match port {
            Port::MhguUtilities => damage_numbers::install(),
            Port::Tonfa => tonfa::register().is_ok(),
            Port::MagnetSpike => magnet_spike::register().is_ok(),
            Port::FrontierMaps | Port::Mh4uMaps => maps::install(port.map().unwrap()),
            Port::FrontierEquipment => {
                let ok = gu_bindings::archive::bind(gu_bindings::archive::Route {
                    namespace: c"frontier_relics",
                    archive: cr"arc\frontier\relics",
                    dependency: None,
                });
                if ok {
                    frontier::effects::model::install();
                }
                ok
            }
            #[cfg(feature = "accel-axe")]
            Port::AccelAxe => accel_axe::register().is_ok(),
            #[cfg(feature = "dual-blades-extreme")]
            Port::DualBladesExtreme => dual_blades_extreme::install(),
            #[cfg(feature = "em007_11-varusaburosu")]
            Port::Em00711Varusaburosu => em007_11_varusaburosu::install(),
            #[cfg(feature = "em057_01-stygian-zinogre")]
            Port::Em05701StygianZinogre => em057_01_stygian_zinogre::install(),
            #[cfg(feature = "em057_11-howling-zinogre")]
            Port::Em05711HowlingZinogre => em057_11_howling_zinogre::install(),
            #[cfg(feature = "em090-dalamadur")]
            Port::Em090Dalamadur => em090_dalamadur::install(),
            #[cfg(feature = "em110-supremacy-doragyurosu")]
            Port::Em110SupremacyDoragyurosu => em110_supremacy_doragyurosu::install(),
            #[cfg(feature = "em111-voljang")]
            Port::Em111Voljang => em111_voljang::install(),
            #[cfg(feature = "great-sword-extreme")]
            Port::GreatSwordExtreme => great_sword_extreme::install(),
            #[cfg(feature = "gunlance-extreme")]
            Port::GunlanceExtreme => gunlance_extreme::install(),
            #[cfg(feature = "hammer-extreme")]
            Port::HammerExtreme => handoff::install(port),
            #[cfg(feature = "hunting-horn-extreme")]
            Port::HuntingHornExtreme => handoff::install(port),
            #[cfg(feature = "lance-extreme")]
            Port::LanceExtreme => handoff::install(port),
            #[cfg(feature = "long-sword-extreme")]
            Port::LongSwordExtreme => long_sword_extreme::install(),
            #[cfg(feature = "switch-axe-extreme")]
            Port::SwitchAxeExtreme => switch_axe_extreme::install(),
            #[cfg(feature = "sword-shield-extreme")]
            Port::SwordShieldExtreme => sword_shield_extreme::install(),
            #[cfg(feature = "tarnished")]
            Port::Tarnished => tarnished::register().is_ok(),
        };
        if ok {
            Ok(())
        } else {
            Err(format!("port registration failed: {port:?}"))
        }
    }
}

#[cfg(feature = "replay")]
pub(super) fn replay_check() -> usize {
    usize::from(tonfa::replay_check()) | (usize::from(magnet_spike::replay_check()) << 1)
}
