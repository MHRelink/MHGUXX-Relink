//! Game-thread adapter for the three C controllers from the 20261227 handoff.
use super::Port;
use crate::host;
use alloc::boxed::Box;
use core::{
    ffi::{CStr, c_char, c_void},
    sync::atomic::{AtomicU32, Ordering},
};
use gu_bindings::weapon::{
    controller::{self, ControllerGroup, HunterController},
    style::{self, Style, StyleRegistry, action::Actions},
};

#[repr(C)]
struct Definition {
    weapon: u32,
    group: u32,
    slots: u32,
    description: *const c_char,
    update: controller::Update,
    exit: controller::Exit,
    request: style::Request,
    prepare: unsafe extern "C" fn(u32) -> bool,
    activate: Option<unsafe extern "C" fn()>,
    frame: unsafe extern "C" fn(),
    draw: Option<unsafe extern "C" fn(f32, f32)>,
}
const _: () = assert!(size_of::<Definition>() == 44);
const _: () = {
    use controller::ExitReason;
    assert!(
        ExitReason::Retired as u32 == 5
            && ExitReason::Replaced as u32 == 6
            && ExitReason::Ineligible as u32 == 7
    );
};
unsafe extern "C" {
    #[cfg(feature = "hammer-extreme")]
    static HAMMER: Definition;
    #[cfg(feature = "hunting-horn-extreme")]
    static HORN: Definition;
    #[cfg(feature = "lance-extreme")]
    static LANCE: Definition;
    #[cfg(feature = "lance-extreme")]
    fn lance_guard_select(actor: u32) -> *const style::guard::InPlaceGuard;
    #[cfg(feature = "lance-extreme")]
    fn lance_remote_play(actor: u32, slot: u8);
}

// The immutable descriptors live in the embedded image. Only registered styles
// participate in the shared frame callback, even with multiple batches.
fn definitions() -> impl Iterator<Item = (Port, &'static Definition)> {
    unsafe {
        [
            #[cfg(feature = "hammer-extreme")]
            (Port::HammerExtreme, &HAMMER),
            #[cfg(feature = "hunting-horn-extreme")]
            (Port::HuntingHornExtreme, &HORN),
            #[cfg(feature = "lance-extreme")]
            (Port::LanceExtreme, &LANCE),
        ]
        .into_iter()
    }
}
static ACTIVE: AtomicU32 = AtomicU32::new(0);

pub(super) fn prepare(port: Port) -> bool {
    definitions().all(|(p, def)| port != p || unsafe { (def.prepare)(gu_bindings::memory::text()) })
}

pub(super) fn install(port: Port) -> bool {
    let Some(registry) = StyleRegistry::current() else {
        return false;
    };
    let (_, def) = definitions().find(|(p, _)| *p == port).unwrap();
    let id = u32::from(port.style().unwrap());
    let group = Box::leak(Box::new(ControllerGroup::new(def.group, 0)));
    let controller = Box::leak(Box::new(HunterController::new(
        group, id, def.update, def.exit,
    )));
    let mut slots = def.slots;
    let mut actions = Actions::default();
    while slots != 0 {
        actions = actions.with(slots.trailing_zeros() as u8);
        slots &= slots - 1;
    }
    let style = Box::leak(Box::new(Style {
        id,
        weapon: def.weapon,
        encode: None,
        decode: None,
        independent: true,
        art_slots: 3,
        controls: Some(controller),
        request: Some(def.request),
        actions,
        guard: None,
        commands: None,
    }));
    let details = unsafe { CStr::from_ptr(def.description) };
    if registry.register(style, c"极之型", details).is_err() {
        return false;
    }
    #[cfg(feature = "lance-extreme")]
    if port == Port::LanceExtreme {
        use style::remote;
        static PLAYBACK: remote::Playback = remote::Playback {
            tick: lance_remote_play,
            observe: None,
            action_state: None,
        };
        if !style::guard::bind_in_place(id, lance_guard_select)
            || !unsafe { remote::bind_playback(id, &PLAYBACK) }
        {
            return false;
        }
    }
    if ACTIVE.load(Ordering::Acquire) == 0 && host::hud(1, frame as *const (), 0, 0) == 0 {
        return false;
    }
    if let Some(activate) = def.activate {
        unsafe { activate() }
    }
    ACTIVE.fetch_or(1 << def.weapon, Ordering::Release);
    true
}

extern "C" fn frame(update: u32, w: u32, h: u32, _: u32) {
    let mask = ACTIVE.load(Ordering::Acquire);
    let (w, h) = (f32::from_bits(w), f32::from_bits(h));
    for (_, def) in definitions() {
        if mask & (1 << def.weapon) == 0 {
            continue;
        }
        if update != 0 {
            unsafe { (def.frame)() }
        } else if let Some(draw) = def.draw
            && (320.0..16384.0).contains(&w)
            && (200.0..16384.0).contains(&h)
        {
            unsafe { draw(w, h) }
        }
    }
}

#[cfg(feature = "lance-extreme")]
#[unsafe(no_mangle)]
extern "C" fn relink_lance_selected(actor: u32) -> bool {
    gu_bindings::hunter::party::controls_style(
        actor,
        u32::from(Port::LanceExtreme.style().unwrap()),
    )
}

#[unsafe(no_mangle)]
unsafe extern "C" fn relink_attach(
    target: *const c_void,
    handler: *const c_void,
    previous: *mut *const c_void,
) {
    unsafe { host::attach(target, handler, previous) };
}

#[unsafe(no_mangle)]
unsafe extern "C" fn relink_warning(message: *const c_char) {
    let s = unsafe { CStr::from_ptr(message) }
        .to_str()
        .unwrap_or("invalid weapon diagnostic");
    host::log(s, false);
}

#[repr(C)]
struct Point {
    x: f32,
    y: f32,
}
#[unsafe(no_mangle)]
extern "C" fn relink_rect(a: Point, b: Point, color: u32, radius: f32) {
    host::hud(
        (6 << 8) | 2,
        [a, b].as_ptr().cast(),
        color,
        radius.to_bits(),
    );
}

#[unsafe(no_mangle)]
unsafe extern "C" fn relink_label(origin: Point, color: u32, text: *const c_char, size: f32) {
    let message = unsafe { CStr::from_ptr(text) }.to_bytes();
    if message.is_empty() || message.len() > 120 {
        return;
    }
    let mut record = [0u8; 128];
    record[..4].copy_from_slice(&origin.x.to_ne_bytes());
    record[4..8].copy_from_slice(&origin.y.to_ne_bytes());
    record[8..8 + message.len()].copy_from_slice(message);
    host::hud(
        (7 << 8) | message.len() as u32,
        record.as_ptr().cast(),
        color,
        size.to_bits(),
    );
}
