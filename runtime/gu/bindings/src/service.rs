//! Internal GU lookups always use the private table, even when also serving SDK clients.
use crate::memory::entry;
use core::{ffi::CStr, marker::PhantomData};

/// Typed identifier for a versioned service in the private adapter table.
pub(crate) struct Endpoint<T: 'static> {
    name: &'static CStr,
    magic: u32,
    _marker: PhantomData<fn() -> &'static T>,
}

impl<T: 'static> Endpoint<T> {
    pub const fn new(name: &'static CStr, tag: [u8; 4]) -> Self {
        Self {
            name,
            magic: u32::from_le_bytes(tag),
            _marker: PhantomData,
        }
    }

    /// # Safety
    /// Call once during provider initialization with a process-lifetime service.
    pub unsafe fn publish(&self, api: &'static T) -> bool {
        unsafe { publish(self.name, self.magic, api) }
    }

    /// # Safety
    /// Call only on the serialized game thread after adapter initialization.
    pub unsafe fn find(&self) -> Option<&'static T> {
        unsafe { find(self.name, self.magic) }
    }

    /// # Safety
    /// Same contract as [`Self::find`], returning `None` off the GU startup thread.
    pub unsafe fn find_on_game_thread(&self) -> Option<&'static T> {
        unsafe { find_on_game_thread(self.name, self.magic) }
    }
}

use crate::sync::Shared;
use alloc::collections::BTreeMap;
static TABLE: Shared<BTreeMap<(&'static CStr, u32), usize>> = Shared::new(BTreeMap::new());

/// # Safety
/// Each key has one static type. Only built-in adapters may publish entries.
pub unsafe fn publish<T>(name: &'static CStr, magic: u32, api: &'static T) -> bool {
    TABLE.with(|map| match map.entry((name, magic)) {
        alloc::collections::btree_map::Entry::Vacant(v) => {
            v.insert(api as *const _ as usize);
            true
        }
        _ => false,
    })
}
/// # Safety
/// Caller must use the type registered under this exact key.
pub unsafe fn find<T>(name: &CStr, magic: u32) -> Option<&'static T> {
    let addr = address(name, magic)?;
    unsafe { (addr as *const T).as_ref() }
}
pub fn address(name: &CStr, magic: u32) -> Option<usize> {
    TABLE.with(|map| map.get(&(name, magic)).copied())
}
/// # Safety
/// Same type contract as `find`.
pub unsafe fn find_on_game_thread<T>(name: &'static CStr, magic: u32) -> Option<&'static T> {
    if !on_game_thread() {
        return None;
    }
    unsafe { find(name, magic) }
}

// Legacy clients look up API pointers immediately after the eight-word MtDTI and ABI tag.
#[repr(C)]
struct Published {
    dti: [u32; 8],
    magic: u32,
    api: usize,
}

/// # Safety
/// Preflight and then publish once on the serialized startup thread, before any NRO initializers.
pub unsafe fn legacy_services(commit: bool, optional: &[&CStr]) -> bool {
    use alloc::{boxed::Box, collections::BTreeSet};
    use core::ffi::c_char;
    let table = TABLE.with(|m| m.clone());
    let mut ids = BTreeSet::new();
    unsafe {
        let crc: unsafe extern "C" fn(*const c_char, i32) -> u32 =
            core::mem::transmute(entry(0x7cbdb4));
        let find: unsafe extern "C" fn(u32) -> *const u32 = core::mem::transmute(entry(0x7aef68));
        let init: unsafe extern "C" fn(
            *mut u32,
            *const c_char,
            u32,
            u32,
            u32,
            u32,
            u32,
        ) -> *mut u32 = core::mem::transmute(entry(0x7aedcc));
        if !commit {
            // Built-in adapters may publish optional services while the startup queue drains.
            for name in table
                .keys()
                .map(|(name, _)| *name)
                .chain(optional.iter().copied())
            {
                let id = crc(name.as_ptr(), -1) & 0x7fff_ffff;
                if !ids.insert(id) || !find(id).is_null() {
                    return false;
                }
            }
        } else {
            for ((name, magic), api) in table {
                let storage = Box::leak(Box::new(Published {
                    dti: [0; 8],
                    magic,
                    api,
                }));
                init(storage.dti.as_mut_ptr(), name.as_ptr(), 0, 0, 0, 0, 0);
            }
        }
    }
    true
}

/// GU lookup is only performed on the initialized GU startup thread.
#[doc(hidden)]
pub fn on_game_thread() -> bool {
    // GU 1.4: the main module's initializer 7AF404 constructs the process-lifetime
    // default MT allocator at 18A6190. Its constructor 7AAF00 records the startup
    // thread at +56, using this same nn::os::GetCurrentThread import.
    const STARTUP_THREAD: u32 = 0x18a6190 + 56;
    unsafe {
        let owner = (entry(STARTUP_THREAD) as *const u32).read();
        if owner == 0 {
            return false;
        }
        let current: unsafe extern "C" fn() -> u32 = core::mem::transmute(entry(0x13effd4));
        current() == owner
    }
}
