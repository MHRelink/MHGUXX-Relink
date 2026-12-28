//! Only the built-in adapter can request these guest callbacks. Mod batches never carry pointers.
use alloc::{string::String, vec::Vec};
use core::{
    alloc::{GlobalAlloc, Layout},
    ffi::c_void,
    sync::atomic::{AtomicPtr, Ordering},
};

#[repr(C)]
pub(crate) struct Services {
    memalign: unsafe extern "C" fn(usize, usize) -> *mut u8,
    free: unsafe extern "C" fn(*mut u8),
    attach: unsafe extern "C" fn(*const c_void, *const c_void, *mut *const c_void, u32) -> u32,
    log: extern "C" fn(*const u8, usize, u32),
    load: unsafe extern "C" fn(u32, *mut u8, usize) -> i32,
    store: unsafe extern "C" fn(u32, *const u8, usize, u32) -> i32,
    monster: extern "C" fn(u32, *mut c_void, usize) -> u32,
    hud: extern "C" fn(u32, *const (), u32, u32) -> u32,
    magnet_spike: extern "C" fn(*const c_void, usize) -> u32,
}
static HOST: AtomicPtr<Services> = AtomicPtr::new(core::ptr::null_mut());
pub(crate) unsafe fn init(ptr: *const Services) {
    HOST.store(ptr.cast_mut(), Ordering::Release);
}
fn host() -> &'static Services {
    unsafe { &*HOST.load(Ordering::Acquire) }
}

pub(crate) fn monster(owner: u32, frame: &mut crate::species::controller::Exchange) -> u32 {
    (host().monster)(owner, core::ptr::from_mut(frame).cast(), frame.wire_size())
}

pub(crate) fn monster_actions(owner: u32, packet: &mut crate::species::controller::Packet) -> u32 {
    let size = packet.wire_size();
    (host().monster)(owner, core::ptr::from_mut(packet).cast(), size)
}

pub(crate) fn magnet_spike(frame: Option<&crate::ports::magnet_spike::Frame>) -> u32 {
    match frame {
        None => (host().magnet_spike)(core::ptr::null(), 0),
        Some(v) => (host().magnet_spike)(core::ptr::from_ref(v).cast(), size_of_val(v)),
    }
}

pub(crate) fn hud(op: u32, data: *const (), value: u32, width: u32) -> u32 {
    (host().hud)(op, data, value, width)
}

struct Heap;
#[global_allocator]
static HEAP: Heap = Heap;
unsafe impl GlobalAlloc for Heap {
    unsafe fn alloc(&self, layout: Layout) -> *mut u8 {
        unsafe { (host().memalign)(layout.align().max(8), layout.size()) }
    }
    unsafe fn dealloc(&self, ptr: *mut u8, _: Layout) {
        unsafe { (host().free)(ptr) }
    }
}

pub(crate) fn log(message: &str, fatal: bool) {
    (host().log)(message.as_ptr(), message.len(), fatal as u32);
}
// The embedded adapter and gu_content.c are built together. Tag 2 carries
// just this batch's rejection. Ordinary diagnostics (0) and panic (1) stay separate.
pub(crate) fn reject(message: &str) {
    (host().log)(message.as_ptr(), message.len(), 2);
}
#[panic_handler]
fn panic(_: &core::panic::PanicInfo) -> ! {
    log("fatal ARM content adapter error", true);
    loop {
        core::hint::spin_loop();
    }
}
macro_rules! info { ($($args:tt)*) => { crate::host::log(&alloc::format!($($args)*), false) } }
macro_rules! warn { ($($args:tt)*) => { info!($($args)*) } }
macro_rules! error { ($($args:tt)*) => { info!($($args)*) } }

pub(crate) fn load(slot: u8, limit: usize) -> Result<Option<Vec<u8>>, String> {
    let size = unsafe { (host().load)(slot.into(), core::ptr::null_mut(), 0) };
    if size == -1 {
        return Ok(None);
    }
    if size <= 0 || size as usize > limit {
        return Err("invalid character file size or read failure".into());
    }
    let mut data = alloc::vec![0; size as usize];
    if unsafe { (host().load)(slot.into(), data.as_mut_ptr(), data.len()) } != size {
        return Err("failed reading character file".into());
    }
    Ok(Some(data))
}
pub(crate) fn store(slot: u8, data: &[u8], backup: u32) -> Result<(), String> {
    if unsafe { (host().store)(slot.into(), data.as_ptr(), data.len(), backup) } != 0 {
        return Err("failed writing character file".into());
    }
    Ok(())
}

pub(crate) unsafe extern "C" fn stage_style_hook(
    target: *const c_void,
    handler: *const c_void,
    previous: *mut *const c_void,
) {
    unsafe { (host().attach)(target, handler, previous, 1) };
}

pub(crate) unsafe fn attach(
    target: *const c_void,
    handler: *const c_void,
    previous: *mut *const c_void,
) {
    if unsafe { (host().attach)(target, handler, previous, 0) } == 0 {
        panic!("GU table hook failed");
    }
}
macro_rules! original { ($($arg:expr),* $(,)?) => { (get_original!())($($arg),*) } }
macro_rules! gu_hook {
    ($offset:expr, unsafe fn $name:ident($($arg:ident : $ty:ty),* $(,)?) $(-> $out:ty)? $body:block) => {
        mod $name {
            pub(super) const OFFSET: u32 = $offset;
            pub(super) static mut PREVIOUS: *const core::ffi::c_void = core::ptr::null();
        }
        #[allow(unused_unsafe)]
        unsafe extern "C" fn $name($($arg: $ty),*) $(-> $out)? {
            #[allow(unused_macros)] macro_rules! get_original { () => { unsafe { core::mem::transmute::<_,extern "C" fn($($ty),*) $(-> $out)?>($name::PREVIOUS) } } }
            $body
        }
    };
}
macro_rules! install {
    ($base:expr, $name:ident $(,)?) => {{
        #[allow(unused_unsafe)]
        unsafe {
            crate::host::attach(
                ($base + $name::OFFSET) as _,
                $name as _,
                &raw mut $name::PREVIOUS,
            )
        }
    }};
}
