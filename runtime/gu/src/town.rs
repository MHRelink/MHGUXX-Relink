//! Offline village slots. Keep GU's scene selector, tables and saves on valid retail IDs.
//! Only a matching move commit switches the archive namespace. No file-system detours.
use alloc::{boxed::Box, ffi::CString, format, string::String, vec::Vec};
use core::{
    ffi::CStr,
    sync::atomic::{AtomicPtr, Ordering},
};
use gu_bindings::{memory::text, sync::Shared};
use serde::Deserialize;

use crate::gu::{gu, online, read, set};

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
pub(crate) struct Manifest {
    key: String,
    name: String,
    carrier: u8,
    #[serde(default)]
    npc: bool,
    #[serde(default)]
    counter: Option<Counter>,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Counter {
    quests: Vec<u32>,
}

pub(crate) struct Entry {
    key: [u8; 96],
    name: [u8; 80],
    carrier: u8,
    main: CString,
    area: CString,
    npc: Option<CString>,
    counter: Option<Counter>,
}

#[repr(C)]
struct Reply {
    size: u32,
    version: u32,
    slot: u32,
    retail: u32,
    area: u32,
    generation: u32,
    key: [u8; 96],
    name: [u8; 80],
}
const _: () = assert!(size_of::<Reply>() == 200);

#[derive(Clone, Copy)]
struct Move {
    source: u32,
    slot: u32,
    retail: u8,
}

struct Registry {
    entries: Vec<&'static Entry>,
    queued: Option<Move>,
    departing: Option<Move>,
    active: u32,
    returning: u32,
    arriving: bool,
    generation: u32,
}

static TOWNS: Shared<Registry> = Shared::new(Registry {
    entries: Vec::new(),
    queued: None,
    departing: None,
    active: 0,
    returning: 0,
    arriving: false,
    generation: 0,
});
// ARC lookups can run on workers. Each pointer is immutable and lives for the process.
static ROUTE: AtomicPtr<Entry> = AtomicPtr::new(core::ptr::null_mut());

impl Registry {
    fn get(&self, slot: u32) -> Option<&'static Entry> {
        self.entries.get(slot.checked_sub(1)? as usize).copied()
    }
}

pub(crate) fn prepare(batch: Vec<Manifest>) -> Result<Vec<Entry>, String> {
    let mut prepared = Vec::new();
    for mut town in batch {
        if let Some(counter) = &mut town.counter {
            let ids = &mut counter.quests;
            ids.sort_unstable();
            if ids.is_empty() || ids.len() > 256 || ids[0] == 0
                || ids.windows(2).any(|pair| pair[0] == pair[1])
            {
                return Err("town counter expects 1..256 unique positive quest IDs".into());
            }
        }
        if !(1..=4).contains(&town.carrier)
            || town.name.trim().is_empty()
            || town.name.len() >= 80
            || town.name.chars().any(char::is_control)
        {
            return Err("invalid town name or carrier (expected village 1..4)".into());
        }
        let mut key = [0; 96];
        let len = crate::host::town_key(&town.key, &mut key, town.npc);
        if !(1..96).contains(&len) {
            return Err("invalid town key or missing private town archives".into());
        }
        if TOWNS.with(|r| r.entries.iter().any(|entry| entry.key == key))
            || prepared.iter().any(|entry: &Entry| entry.key == key)
        {
            return Err("duplicate town key".into());
        }
        let full = core::str::from_utf8(&key[..len]).map_err(|_| "invalid town owner")?;
        let root = full.replace('/', "\\");
        let archive =
            |stem| CString::new(format!("rtown\\{root}\\{stem}")).map_err(|_| "invalid town path");
        let mut name = [0; 80];
        name[..town.name.len()].copy_from_slice(town.name.as_bytes());
        prepared.push(Entry {
            key,
            name,
            carrier: town.carrier,
            counter: town.counter,
            main: archive("v")?,
            area: archive("a00")?,
            npc: if town.npc {
                Some(archive("npc")?)
            } else {
                None
            },
        });
    }
    Ok(prepared)
}

pub(crate) fn commit(batch: Vec<Entry>) {
    if batch.is_empty() {
        return;
    }
    if batch.iter().any(|entry| entry.counter.is_some()) {
        crate::quest::ensure_unlock_hook();
    }
    if TOWNS.with(|r| r.entries.is_empty()) {
        crate::stage::install_arc_path_hook();
        install!(text(), walk);
        install!(text(), change);
        install!(text(), enter);
        install!(text(), destinations);
    }
    TOWNS.with(|r| {
        for entry in batch {
            r.entries.push(Box::leak(Box::new(entry)));
        }
    });
}

pub(crate) fn archive(kind: u32, a: u32, b: u32) -> Option<&'static CStr> {
    let town = unsafe { ROUTE.load(Ordering::Acquire).as_ref() }?;
    let carrier = u32::from(town.carrier);
    let path = match kind {
        62 if a == carrier => town.main.as_c_str(),
        63 if a == carrier && b == 0 => town.area.as_c_str(),
        64 if a == 1 && b == carrier => town.npc.as_deref()?,
        _ => return None,
    };
    info!("town: ARC {}", path.to_str().unwrap_or("?"));
    Some(path)
}

pub(crate) fn counter_allows(id: u32) -> bool {
    let Some(entry) = TOWNS.with(|r| r.get(r.active)) else { return true };
    let Some(counter) = &entry.counter else { return true };
    counter.quests.binary_search(&id).is_ok()
}

const GAME: u32 = 0x188ca48;
const LOBBY: u32 = 0x18979f0;
const MAIN: u32 = 0x2126498;
const SELECTOR: u32 = 0x188ae38;
// Indexed by sGameControl+0x4c: 0 Hub (offline), 1..4 villages, 5 Ranch, 6 Soaratorium, 7 Hunters' Pub (offline).
const VTABLES: [u32; 8] = [
    0x1730144, 0x17301fc, 0x1730258, 0x17302b4, 0x1730310, 0x173036c, 0x17303c8, 0x1730424,
];

// A posted quest owns the departure path. Do not consume it or transport its flags.
fn can_move(lobby: u32) -> bool {
    unsafe {
        let selector: u32 = read(text(), SELECTOR);
        lobby != 0
            && selector != 0
            && !online()
            && read::<u32>(lobby, 920) == 0
            && read::<u8>(selector, 0xd65) & 9 == 0
            && read::<u32>(selector, 0xd68) == 0
    }
}

// The current scene is the last element of the live sMain stack, not the next free slot.
fn position() -> Option<(u32, u8, u8)> {
    unsafe {
        let game: u32 = read(text(), GAME);
        let main: u32 = read(text(), MAIN);
        if game == 0 || main == 0 || !matches!(read::<u32>(game, 28), 2..=4) {
            return None;
        }
        let depth: u32 = read(main, 14368);
        if !(1..=16).contains(&depth) {
            return None;
        }
        let top: u32 = read(main, 14376 + (depth - 1) * 4);
        let town: u8 = read(game, 0x4c);
        if top == 0
            || usize::from(town) >= VTABLES.len()
            || read::<u32>(top, 0) != text() + VTABLES[usize::from(town)]
            || read::<u32>(top, 0xb8) != 1
        {
            return None;
        }
        Some((top, town, read(game, 0x4d)))
    }
}

#[unsafe(no_mangle)]
unsafe extern "C" fn gu_town(index: u32, retail: u32, out: *mut Reply) -> u32 {
    if !gu_bindings::service::on_game_thread() {
        return 1;
    }
    if out.is_null() {
        let Some((source, current, 0)) = position() else {
            return 1;
        };
        let lobby: u32 = unsafe { read(text(), LOBBY) };
        if !can_move(lobby) {
            return 1;
        }
        return TOWNS.with(|r| {
            if r.entries.is_empty() || r.queued.is_some() || r.departing.is_some() {
                return 1;
            }
            let dest = match (index, retail) {
                (0, 1..=5) => retail as u8,
                (_, 0) => match r.get(index) {
                    Some(town) => town.carrier,
                    None => return 1,
                },
                _ => return 1,
            };
            if index == r.active && dest == current {
                return 1;
            }
            r.queued = Some(Move {
                source,
                slot: index,
                retail: dest,
            });
            0
        });
    }
    TOWNS.with(|r| {
        let (slot, retail, area) = if index != 0 {
            let Some(entry) = r.get(index) else { return 1 };
            (index, entry.carrier, 0)
        } else {
            let Some((_, town, area)) = position() else {
                return 1;
            };
            if r.departing.is_some() {
                return 1;
            }
            let slot = r
                .get(r.active)
                .filter(|entry| entry.carrier == town && area == 0)
                .map_or(0, |_| r.active);
            (slot, town, area)
        };
        let mut reply = Reply {
            size: size_of::<Reply>() as u32,
            version: 1,
            slot,
            retail: retail.into(),
            area: area.into(),
            generation: r.generation,
            key: [0; 96],
            name: [0; 80],
        };
        if let Some(entry) = r.get(slot) {
            reply.key = entry.key;
            reply.name = entry.name;
        }
        unsafe { out.write(reply) };
        0
    })
}

// GU uses a different order for world-map panels and village IDs. Its normal
// first row is disabled solely because GU sees the carrier as the current town.
// Re-enable that one row and its normal label without ever changing sGameControl.
gu_hook! { 0x570c54,
unsafe fn destinations(panel: u32) -> u32 {
    let result = original!(panel);
    let Some(entry) = (unsafe { ROUTE.load(Ordering::Acquire).as_ref() }) else { return result };
    let panels = [2u32, 0, 1, 3];
    unsafe {
        let game: u32 = read(text(), GAME);
        if game != 0 && read::<u8>(game, 0x4c) == entry.carrier && read::<u8>(game, 0x4d) == 0
            && read::<u32>(panel, 100) == panels[usize::from(entry.carrier - 1)]
            && read::<u8>(panel, 104) == 0 && can_move(read(text(), LOBBY))
        {
            let label: u32 = read(panel, 80);
            if label != 0 {
                let normal = [1u32, 0, 1, 5, 1, 1, 7];
                set(panel, 104, 1u8);
                gu!(0x602a54, label, 1, normal.as_ptr() as u32);
            }
        }
    }
    result
}}

// For the same physical ID, GU normally skips the scene reload and just swaps
// subareas. Use its own selector and full inter-village fade in that case.
unsafe fn reload(area: u32, lobby: u32) -> u32 {
    unsafe {
        gu!(0x6bff98, area);
        gu!(0x5088e0, lobby);
        set(lobby, 978, 1u8);
        set(area, 0xb8, 4u32);
        gu!(0x50adfc, lobby, 10)
    }
}

// Consume a request only on this exact area's next walking update. A real
// world-map selection wins. The game retains its destination through the fade.
gu_hook! { 0x6bd0fc,
unsafe fn walk(area: u32) -> u32 {
    let request = TOWNS.with(|r| {
        // A previous fade that returned to walking without committing was cancelled.
        r.departing = None;
        r.queued.take()
    });
    let active = unsafe { ROUTE.load(Ordering::Acquire).as_ref() };
    if (request.is_some() || active.is_some())
        && let Some((source, from, 0)) = position()
        && area == source
    {
        let lobby: u32 = unsafe { read(text(), LOBBY) };
        if let Some(dest) = request && area == dest.source && can_move(lobby) {
            let command = 3 + 2 * u32::from(dest.retail);
            unsafe { set(lobby, 920, command) };
            TOWNS.with(|r| r.departing = Some(dest));
            info!("town: depart {from} -> {} (slot {})", dest.retail, dest.slot);
            if from == dest.retail {
                return unsafe { reload(area, lobby) };
            }
        } else if lobby != 0 && active.is_some_and(|t| t.carrier == from) {
            let command: u32 = unsafe { read(lobby, 920) };
            let village = 3 + 2 * u32::from(from);
            if command == village || command == village + 1 {
                // Return to the actual stock village or its house, even on the same carrier.
                return unsafe { reload(area, lobby) };
            }
        }
    }
    original!(area)
}}

// GU commits both town moves and quest departures here.
gu_hook! { 0x6bdfd0,
unsafe fn change(area: u32) -> u32 {
    let kind: u32 = unsafe { read(area, 0xcc) };
    let town: u8 = unsafe { read(area, 0xc8) };
    let sub: u8 = unsafe { read(area, 0xc9) };
    let offline = !unsafe { online() };
    let slot = TOWNS.with(|r| {
        r.queued = None;
        // A hunt returns through archive loading before GU enters the town.
        r.returning = if kind == 2 && offline {
            r.active
        } else {
            0
        };
        r.active = match r.departing.take() {
            Some(req) if offline && kind == 1 && req.source == area && req.retail == town && sub == 0 => req.slot,
            _ => 0,
        };
        r.generation = r.generation.wrapping_add(1);
        r.arriving = r.active != 0;
        publish(r.get(r.active).or_else(|| r.get(r.returning)));
        r.active
    });
    info!("town: move kind {kind}, destination {town}/{sub}, slot {slot}");
    original!(area)
}}

fn publish(entry: Option<&'static Entry>) {
    ROUTE.store(
        entry.map_or(core::ptr::null_mut(), |t| core::ptr::from_ref(t).cast_mut()),
        Ordering::Release,
    );
}

pub(crate) fn reset_character() {
    TOWNS.with(|r| {
        r.active = 0;
        r.returning = 0;
        r.queued = None;
        r.departing = None;
        r.arriving = false;
        publish(None);
    });
}

// A fresh load (including returning to the title and loading the same character)
// may enter a village without a preceding village-to-village move.
gu_hook! { 0x6bcae8,
unsafe fn enter(area: u32) -> u32 {
    let game: u32 = unsafe { read(text(), GAME) };
    let carrier = if game != 0 && !unsafe { online() } && unsafe { read::<u8>(game, 0x4d) } == 0 {
        unsafe { read::<u8>(game, 0x4c) }
    } else { 0 };
    TOWNS.with(|r| {
        let returning = core::mem::take(&mut r.returning);
        if !r.arriving {
            r.active = r.get(returning).filter(|e| e.carrier == carrier).map_or(0, |_| returning);
            publish(r.get(r.active));
            if returning != 0 {
                r.generation = r.generation.wrapping_add(1);
                info!("town: returned from hunt to slot {}", r.active);
            }
        }
        r.arriving = false;
        r.queued = None;
        r.departing = None;
    });
    original!(area)
}}
