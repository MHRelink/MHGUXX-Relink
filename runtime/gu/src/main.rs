#![no_std]
#![no_main]

extern crate alloc;

#[macro_use]
mod host;
mod bgm;
mod equipment;
mod gather;
mod ground_hold;
mod gu;
mod hunter_interaction;
mod item;
mod monster;
mod monster_ailments;
mod monster_native;
mod monster_rewards;
mod ports;
mod quest;
mod registry;
mod save;
mod shortcuts;
mod species;
mod stage;
mod terrain;
mod weapon;
mod world_contact;

#[unsafe(no_mangle)]
unsafe extern "C" fn gu_start(base: u32, services: *const host::Services) -> u32 {
    unsafe { host::init(services) };
    gu_bindings::memory::set_text(base);
    if !gu_bindings::service::on_game_thread() || !weapon::install(base) {
        return 1;
    }
    equipment::install_inventory(base);
    save::install(base);
    world_contact::install(base);
    ground_hold::install(base);
    hunter_interaction::install();
    bgm::install();
    gather::install();
    monster::install(base);
    monster_rewards::install();
    quest::install();
    stage::install();
    species::install();
    item::install(base);
    equipment::install(base);
    unsafe { gu_bindings::scene::publish() };
    0
}

#[unsafe(no_mangle)]
unsafe extern "C" fn gu_apply(data: *const u8, len: usize, owner: u32, module: usize) -> u32 {
    if data.is_null() || !(1..=65536).contains(&len) || !gu_bindings::service::on_game_thread() {
        return 1;
    }
    let bytes = unsafe { core::slice::from_raw_parts(data, len) };
    let result = if module == 0 {
        registry::apply(bytes, owner)
    } else {
        unsafe { weapon::style::module::apply(bytes, module) }
    };
    match result {
        Ok(()) => 0,
        Err(err) => {
            host::reject(&err);
            2
        }
    }
}

use core::sync::atomic::{AtomicBool, Ordering};
static MIXED: AtomicBool = AtomicBool::new(false);
fn compatibility() -> bool {
    MIXED.load(Ordering::Relaxed)
}

#[unsafe(no_mangle)]
unsafe extern "C" fn gu_compat(commit: u32) -> u32 {
    if !unsafe { gu_bindings::service::legacy_services(commit != 0, ports::OPTIONAL_SERVICES) } {
        return 1;
    }
    if commit == 0 {
        shortcuts::install(gu_bindings::memory::text());
        item::scan_romfs();
        monster_rewards::scan_romfs();
        equipment::scan_romfs();
        quest::scan_romfs();
    } else {
        MIXED.store(true, Ordering::Relaxed);
    }
    0
}

// Private test probes are absent from the client image.
#[cfg(feature = "replay")]
#[unsafe(no_mangle)]
unsafe extern "C" fn gu_test_get(name: *const core::ffi::c_char, magic: u32) -> usize {
    let name = unsafe { core::ffi::CStr::from_ptr(name) };
    if name == c"relink::PortCheck" && magic == u32::from_le_bytes(*b"PRT1") {
        return ports::replay_check();
    }
    gu_bindings::service::address(name, magic).unwrap_or(0)
}
