//! Validate manifest data before any registration. At first use, check the
//! actual motion and hit resources bound by GU before starting playback.
use super::*;
use crate::monster_rewards::manifest::{CompiledRewardRow, compile_row};
use alloc::collections::BTreeSet;
use gu_bindings::monster::rewards::{self, Entry};

impl Controller {
    // Compact controllers historically described one fixed-rank encounter.
    // Compile that shorthand through the same checked compiler as top-level
    // rewards. Never shadow a rank-specific row or install another result hook.
    pub(crate) fn add_rewards(
        &self,
        id: MonsterKind,
        rows: &mut Vec<CompiledRewardRow>,
    ) -> Result<(), String> {
        if self.rewards.is_empty() {
            return Ok(());
        }
        if self.rewards.len() > 6 || rows.iter().any(|r| r.species == id) {
            return Err("too many or conflicting monster reward groups".into());
        }
        let mut groups = Vec::with_capacity(self.rewards.len());
        for g in &self.rewards {
            let condition = match (g.slot, g.parts) {
                (0, 0) => rewards::CONDITION_CAPTURE,
                (_, 0) | (0, _) => return Err("invalid break or capture mask".into()),
                (slot, _) => rewards::condition_for_part_break(slot).ok_or("invalid break slot")?,
            };
            let mut entries = Vec::with_capacity(g.items.len());
            for &[chance, count, item] in &g.items {
                entries.push(Entry {
                    chance: chance.try_into().map_err(|_| "invalid reward chance")?,
                    count: count.try_into().map_err(|_| "invalid reward count")?,
                    item,
                });
            }
            groups.push((condition, entries));
        }
        let slices: Vec<_> = groups
            .iter()
            .map(|(k, entries)| (*k, entries.as_slice()))
            .collect();
        for rank in 0..=rewards::MAX_RANK {
            rows.push(compile_row(id, rank, &slices)?);
        }
        Ok(())
    }

    pub(crate) fn validate(
        &mut self,
        present: u64,
        inherited: bool,
        owner: u32,
    ) -> Result<(), String> {
        if !inherited
            && [0, 4, 30, 32, 33, 34]
                .iter()
                .any(|i| present & (1u64 << *i) == 0)
        {
            return Err("missing common actor resource".into());
        }
        if !(2..=255).contains(&self.moves.len()) || self.initial > 126 {
            return Err("invalid controller size or initial move".into());
        }
        let mut terminal = BTreeSet::from([self.slain]);
        if let Some(captures) = self.captured {
            if captures.contains(&self.slain) {
                return Err("capture must use a separate terminal pose".into());
            }
            terminal.extend(captures);
        }
        self.indices = alloc::vec![u8::MAX; 255];
        for (i, m) in self.moves.iter().enumerate() {
            if m.id == u8::MAX || self.indices[usize::from(m.id)] != u8::MAX {
                return Err("invalid or duplicate controller move".into());
            }
            self.indices[usize::from(m.id)] = i as u8;
            if let Some([_, _, id]) = m.on_slain {
                terminal.insert(u8::try_from(id).map_err(|_| "invalid terminal move")?);
            }
        }
        if terminal.iter().any(|&id| self.node(id).is_none()) {
            return Err("missing terminal move".into());
        }
        for m in &mut self.moves {
            m.terminal = terminal.contains(&m.id);
        }
        if !self.selectable(self.initial) || self.reaction.is_some_and(|id| !self.selectable(id)) {
            return Err("invalid controller entry or reaction".into());
        }
        if self.encounter.as_ref().is_some_and(|p| !p.valid()) {
            return Err("invalid fixed contact rates or status durations".into());
        }
        if self
            .boarding_frame
            .is_some_and(|n| !(1..=600).contains(&n) || self.reaction.is_none())
        {
            return Err("invalid boarding frame or no reaction".into());
        }
        if self.watch_joints.len() > 16
            || self.watch_joints.contains(&255)
            || self.detachable_tail && (present & (2 | (31u64 << 46))) != (2 | (31u64 << 46))
        {
            return Err("invalid watched joints or missing tail model/carve resources".into());
        }
        if self.native && owner == 0 {
            return Err("native controller requires a native monster callback".into());
        }
        for m in &self.moves {
            let bank = m.clip >> 8;
            let start = m.first;
            let end = m.end.unwrap_or(u16::MAX);
            let slot = match bank {
                0..=5 => 4 + bank,
                9 => 10,
                _ => return Err("invalid motion bank".into()),
            };
            if (!inherited && present & (1u64 << slot) == 0)
                || m.clip & 255 == 255
                || start >= end
                || self.node(m.next).is_none()
                || (!m.terminal && !self.selectable(m.next))
                || m.interrupt.is_some_and(|i| i < start || i >= end)
                || m.sustain.is_some_and(|[lo, hi]| {
                    lo < start
                        || hi <= lo
                        || hi >= end
                        || m.hits.iter().any(|h| h.start < hi)
                        || m.interrupt.is_some()
                        || m.track
                })
                || m.hold_frames
                    .is_some_and(|n| !(1..=3600).contains(&n) || m.sustain.is_none())
                || m.on_slain
                    .is_some_and(|[lo, hi, _]| lo < start || hi <= lo || hi > end)
                || !(0.01..=8.).contains(&m.speed.unwrap_or(1.))
                || !(0.0..=120.).contains(&m.blend.unwrap_or(0.))
                || !(0.0..=180.).contains(&m.turn)
                || !(-1000.0..=1000.).contains(&m.forward)
                || (m.track && m.forward != 0.)
                || m.links.len() > 64
                || m.hits.len() > 64
                || m.markers.len() > 64
            {
                return Err(alloc::format!(
                    "invalid motion, timing or movement in move {}",
                    m.id
                ));
            }
            if m.terminal
                && (m.end.is_some()
                    || m.sustain.is_some()
                    || m.on_slain.is_some()
                    || !m.hits.is_empty()
                    || !m.links.is_empty()
                    || m.track
                    || m.forward != 0.
                    || m.interrupt.is_some())
            {
                return Err("terminal pose must play to its native end".into());
            }
            for link in &m.links {
                if !self.selectable(link.to)
                    || !(0.0..=link.max.unwrap_or(1.0e7)).contains(&link.min.unwrap_or(0.))
                    || !(0.0..=180.).contains(&link.angle.unwrap_or(180.))
                    || !(0.0..=1.).contains(&link.hp_le.unwrap_or(1.))
                    || !(0.0..=1.).contains(&link.hp_gt.unwrap_or(0.))
                    || link.hp_gt.unwrap_or(0.) >= link.hp_le.unwrap_or(1.)
                    || link.chance.is_some_and(|v| v > 100)
                {
                    return Err("invalid transition condition or destination".into());
                }
            }
            for (i, h) in m.hits.iter().enumerate() {
                let required = if h.row < 1000 { [26, 28] } else { [27, 29] };
                if (!inherited && required.iter().any(|k| present & (1u64 << *k) == 0))
                    || h.row >= self.attack_rows
                    || h.channel > 1
                    || h.require_mask & h.exclude_mask != 0
                    || h.start >= h.stop
                    || h.start < start
                    || h.stop > end
                    || h.power.is_some() != h.reaction.is_some()
                    || m.hits[..i].iter().any(|a| {
                        a.channel == h.channel
                            && a.stop > h.start
                            && h.stop > a.start
                            && a.require_mask & h.exclude_mask == 0
                            && h.require_mask & a.exclude_mask == 0
                    })
                {
                    return Err("bad or overlapping contact window".into());
                }
            }
            if m.markers
                .iter()
                .any(|t| t.bit > 31 || t.at < start || t.at >= end)
            {
                return Err("invalid timeline marker".into());
            }
        }
        Ok(())
    }

    // A syntactically valid slot can be a null LMT entry. Inspect the resources
    // already bound to this live actor once per spawn, before starting a clip or
    // opening a contact. No resource pointers are retained across frames.
    pub(super) fn check_bindings(
        &self,
        ctx: &MonsterContext<'_>,
    ) -> Result<(), (u8, &'static str)> {
        use crate::gu::{gu, read};
        let actor = ctx.actor_address();
        for m in &self.moves {
            // uModel's 16-bank array, with the same slot resolver used by GU.
            let bank = u32::from(m.clip >> 8);
            let resource = unsafe { read::<u32>(actor, 0xf04 + 4 * bank) };
            if resource == 0 {
                return Err((m.id, "unbound motion bank"));
            }
            let ptr = unsafe { gu!(0xb49e54, resource, u32::from(m.clip & 255)) };
            if ptr == 0 {
                return Err((m.id, "empty motion slot"));
            }
            let last = unsafe { read::<u32>(ptr, 8) };
            if last == 0
                || last > 65535
                || u32::from(m.first) >= last
                || m.end.is_some_and(|v| u32::from(v) > last)
                || m.interrupt.is_some_and(|v| u32::from(v) >= last)
                || m.sustain.is_some_and(|[_, hi]| u32::from(hi) >= last)
                || m.hits.iter().any(|h| u32::from(h.stop) > last + 1)
                || m.markers.iter().any(|e| u32::from(e.at) > last)
            {
                return Err((m.id, "timeline exceeds loaded motion"));
            }
            for h in &m.hits {
                // GU 70FFC and 7105C use row numbers >= 1000 for the secondary
                // HDE and HTS resources. Channel 0/1 is independent of this.
                let extra = u32::from(h.row >= 1000);
                let row = u32::from(h.row) - 1000 * extra;
                let attack = unsafe { read::<u32>(actor, 0x75d4 + 4 * extra) };
                let shapes = unsafe { read::<u32>(actor, 0x75dc + 4 * extra) };
                if attack == 0 || shapes == 0 {
                    return Err((m.id, "unbound HDE or HTS"));
                }
                let hde = unsafe { read::<u32>(attack, 100) };
                let rows = unsafe { read::<u32>(attack, 104) };
                let hts = unsafe { read::<u32>(shapes, 100) };
                if hde == 0 || rows == 0 || hts == 0 || row >= unsafe { read::<u32>(hde, 8) } {
                    return Err((m.id, "missing attack row"));
                }
                let group = u32::from(unsafe { read::<u8>(rows, row * 32 + 25) });
                if group >= unsafe { read::<u32>(hts, 8) } {
                    return Err((m.id, "missing hit shape group"));
                }
            }
        }
        Ok(())
    }
}
