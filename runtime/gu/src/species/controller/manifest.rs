//! Validate manifest data before any registration. At first use, check the
//! actual motion and hit resources bound by GU before starting playback.
use super::*;
use crate::monster_rewards::manifest::{CompiledRewardRow, compile_row};
use alloc::collections::BTreeSet;
use gu_bindings::monster::rewards::{self, Entry};

impl Move {
    // uModel's 16-bank array and GU's own slot resolver. Keep the sample
    // number only. Motion resources can be replaced as actors change areas.
    pub(super) fn last_sample(&self, actor: u32) -> Result<u32, &'static str> {
        last_sample(actor, self.clip)
    }
}

pub(crate) fn last_sample(actor: u32, clip: u16) -> Result<u32, &'static str> {
    use crate::gu::{gu, read};
    let bank = u32::from(clip >> 8);
    if bank >= 16 {
        return Err("invalid motion bank");
    }
    let resource = unsafe { read::<u32>(actor, 0xf04 + 4 * bank) };
    if resource == 0 {
        return Err("unbound motion bank");
    }
    let ptr = unsafe { gu!(0xb49e54, resource, u32::from(clip & 255)) };
    if ptr == 0 {
        return Err("empty motion slot");
    }
    Ok(unsafe { read::<u32>(ptr, 8) })
}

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
            if g.min_stage == Some(0) || (g.slot == 0 && (g.any_part || g.min_stage.is_some())) {
                return Err("invalid break stage or capture condition".into());
            }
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
        let limit = if self.extended_moves {
            if !self.wide_moves || self.sync != 0 {
                return Err("extended_moves requires wide_moves and no sync".into());
            }
            4096
        } else if self.wide_moves { 1024 } else { 255 };
        if !(2..=limit).contains(&self.moves.len()) || self.initial > 126 {
            return Err("invalid controller size or initial move".into());
        }
        let mut terminal = BTreeSet::from([self.slain]);
        if let Some(id) = self.air_slain {
            terminal.insert(id);
        }
        if let Some(captures) = self.captured {
            if captures.iter().any(|&id| terminal.contains(&id)) {
                return Err("capture must use a separate terminal pose".into());
            }
            terminal.extend(captures);
        }
        if let Some(p) = &self.jump_slain {
            if !self.actions
                || !terminal.insert(p.movement)
                || !(0.001..=8.).contains(&p.gravity)
                || !(0.01..=192.).contains(&p.speed)
            {
                return Err("invalid airborne terminal pose or descent".into());
            }
        }
        self.indices = alloc::vec![u16::MAX; limit];
        for (i, m) in self.moves.iter().enumerate() {
            let key = usize::from(m.id);
            if key >= limit || self.indices[key] != u16::MAX {
                return Err("invalid or duplicate controller move".into());
            }
            self.indices[key] = i as u16;
            let windows = m.slain_windows();
            if m.on_slain.is_some() && !(1..=64).contains(&windows.len())
                || windows.windows(2).any(|w| w[1][0] < w[0][1])
            {
                return Err("empty, excessive or overlapping terminal windows".into());
            }
            for &[_, _, id] in windows {
                if self.jump_slain.as_ref().is_some_and(|p| p.movement == id) {
                    return Err("airborne terminal pose requires an active jump".into());
                }
                terminal.insert(id);
            }
        }
        if terminal.iter().any(|&id| self.node(id).is_none()) {
            return Err("missing terminal move".into());
        }
        for m in &mut self.moves {
            m.terminal = terminal.contains(&m.id);
            if self
                .jump_slain
                .as_ref()
                .is_some_and(|p| p.movement == m.id && p.impact <= m.first)
            {
                return Err("missing airborne terminal lead-in".into());
            }
        }
        if !self.selectable(self.initial) || self.reaction.is_some_and(|id| !self.selectable(id)) {
            return Err("invalid controller entry or reaction".into());
        }
        if self.air_reaction.is_some_and(|id| !self.selectable(id))
            || [self.air_reaction, self.air_slain]
                .into_iter()
                .flatten()
                .any(|id| {
                    self.node(id).is_none_or(|m| {
                        !m.hits.is_empty()
                            || !m.flight.is_some_and(actions::Flight::vertical_landing)
                    })
                })
        {
            return Err(
                "air reactions and deaths require a vertical landing without attacks".into(),
            );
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
        if let Some(limit) = self.reaction_frames {
            if !self.native || !self.actions || self.reaction_tracks.is_empty()
                || self.grip_pose || self.grip_frames.is_some() || !(1..=1200).contains(&limit)
            {
                return Err("stationary reactions need tracks, actions, callback, 1..1200 frames and no grip".into());
            }
        } else if !self.reaction_tracks.is_empty() {
            return Err("stationary tracks require reaction_frames".into());
        }
        if self.grip_pose && (!self.actions || self.grip_frames.is_none()) {
            return Err("grip poses require actions and a continuous grip".into());
        }
        if !self.grip_pose && !self.grip_tracks.is_empty() {
            return Err("grip tracks require grip_pose".into());
        }
        if self.directions.len() > usize::from(self.attack_rows) {
            return Err("more directions than declared HDE rows".into());
        }
        if self.zones.len() > 256 || !self.actions && !self.zones.is_empty() {
            return Err("zones require actions and at most 256 rows".into());
        }
        if self.sync_effects && (self.sync == 0 || !self.actions) {
            return Err("sync_effects requires sync and actions".into());
        }
        if let Some(frames) = self.grip_frames
            && (!self.native || self.watch_joints.is_empty() || !(1..=600).contains(&frames))
        {
            return Err("invalid continuous grip duration or missing callback/joint".into());
        }
        if !self.elemental_damage.is_empty() {
            let mut rows = BTreeSet::new();
            if !self.native
                || self.elemental_damage.len() > 1024
                || self.elemental_damage.iter().any(|&[row, total, element]| {
                    row >= self.attack_rows
                        || total > i16::MAX as u16
                        || element == 0
                        || element >= total
                        || !rows.insert(row)
                })
            {
                return Err("invalid elemental damage rows or missing callback".into());
            }
        }
        if self.pose_joints.len() > 64
            || self.pose_joints.contains(&255)
            || (!self.actions && !self.pose_joints.is_empty())
        {
            return Err("pose_joints requires actions and at most 64 joint IDs in 0..254".into());
        }
        if self.combat && !self.actions {
            return Err("controller actions required for combat".into());
        }
        if self.actions && !self.native {
            return Err("controller callback required for actions".into());
        }
        if let Some(req) = &self.observations {
            if !self.native {
                return Err("controller callback required for observations".into());
            }
            req.validate()?;
        }
        if self.watch_joints.len() > 16
            || self.watch_joints.contains(&255)
            || self.detachable_tail && (present & (2 | (31u64 << 46))) != (2 | (31u64 << 46))
        {
            return Err("invalid watched joints or missing tail model/carve resources".into());
        }
        if self.native && owner == 0 {
            return Err("controller requires a registered monster callback".into());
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
                || m.impact_from.is_some_and(|lo| {
                    let impact = m.impact.or_else(|| {
                        self.jump_slain
                            .as_ref()
                            .filter(|p| p.movement == m.id)
                            .map(|p| p.impact)
                    });
                    lo < start || impact.is_none_or(|to| lo >= to)
                })
                || (m.pose_track
                    && (m.track
                        || m.forward != 0.
                        || m.interrupt.is_some()
                        || self.captured.is_some_and(|pair| pair.contains(&m.id))))
                || m.impact.is_some_and(|to| {
                    !self.actions
                        || to <= start
                        || to >= end
                        || m.terminal
                        || m.sustain.map_or(
                            !m.hits.is_empty() || m.interrupt.is_some() || m.track,
                            |[lo, _]| to >= lo,
                        )
                })
                || m.hold_frames
                    .is_some_and(|n| !(1..=3600).contains(&n) || m.sustain.is_none())
                || m.slain_windows()
                    .iter()
                    .any(|&[lo, hi, _]| lo < start || hi <= lo || hi > end)
                || !(0.01..=8.).contains(&m.speed.unwrap_or(1.))
                || !(0.0..=120.).contains(&m.blend.unwrap_or(0.))
                || !(0.0..=180.).contains(&m.turn)
                || !(-1000.0..=1000.).contains(&m.forward)
                || (m.track && m.forward != 0.)
                || m.camera.is_some_and(|shot| !shot.valid())
                || m.flight.is_some_and(|flight| {
                    !flight.valid()
                        || (m.terminal && self.air_slain != Some(m.id))
                        || m.pose_track
                        || m.impact.is_some()
                        || m.track
                        || m.forward != 0.
                })
                || m.links.len() > 255
                || m.hits.len() > 255
                || m.markers.len() > 255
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
            if (!m.grip_hits.is_empty() || m.grip_slam.is_some())
                && (self.grip_frames.is_none()
                    || m.terminal
                    || m.sustain.is_some()
                    || !m.hits.is_empty()
                    || m.grip_slam.as_ref().is_some_and(|slam| {
                        slam.at <= start
                            || slam.at >= end
                            || !(1..=30).contains(&slam.frames)
                            || !(1..=1200).contains(&slam.distance)
                            || slam.loss == 0
                            || !(-4.0..=0.0).contains(&slam.gravity)
                            || m.grip_hits.iter().any(|hit| hit[0] >= slam.at)
                    })
                    || m.grip_hits.len() > 16
                    || m.grip_hits.windows(2).any(|w| w[0][0] >= w[1][0])
                    || m.grip_hits
                        .iter()
                        .any(|&[at, loss]| at <= start || at >= end || !(1..=255).contains(&loss)))
            {
                return Err("invalid grip follow-up timeline".into());
            }
            for (i, h) in m.hits.iter().enumerate() {
                let required = if h.row < 1000 { [26, 28] } else { [27, 29] };
                if (!inherited && required.iter().any(|k| present & (1u64 << *k) == 0))
                    || h.row >= self.attack_rows
                    || h.channel > 1
                    || (h.carry && (h.strike == 0 || h.start != start))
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
    ) -> Result<(), (u16, &'static str)> {
        let actor = ctx.actor_address();
        for m in &self.moves {
            let last = m.last_sample(actor).map_err(|reason| (m.id, reason))?;
            if last == 0
                || last > 65535
                || self
                    .jump_slain
                    .as_ref()
                    .is_some_and(|p| p.movement == m.id && u32::from(p.impact) >= last)
                || u32::from(m.first) >= last
                || m.end.is_some_and(|v| u32::from(v) > last)
                || m.interrupt.is_some_and(|v| u32::from(v) >= last)
                || m.impact.is_some_and(|v| u32::from(v) >= last)
                || m.sustain.is_some_and(|[_, hi]| u32::from(hi) >= last)
                || m.hits.iter().any(|h| u32::from(h.stop) > last + 1)
                || m.grip_hits.iter().any(|e| u32::from(e[0]) >= last)
                || m.grip_slam
                    .as_ref()
                    .is_some_and(|e| u32::from(e.at) >= last)
                || m.markers.iter().any(|e| u32::from(e.at) > last)
            {
                return Err((m.id, "timeline exceeds loaded motion"));
            }
            for h in &m.hits {
                self.check_row(actor, h.row)
                    .map_err(|reason| (m.id, reason))?;
            }
        }
        Ok(())
    }

    // GU 70FFC and 7105C use row numbers >= 1000 for the secondary
    // HDE and HTS resources. Channel 0/1 is independent of this.
    pub(super) fn check_row(&self, actor: u32, id: u16) -> Result<(), &'static str> {
        check_row(actor, id, self.attack_rows)
    }
}

pub(crate) fn check_row(actor: u32, id: u16, limit: u16) -> Result<(), &'static str> {
    use crate::gu::read;
    if id >= limit {
        return Err("undeclared attack row");
    }
    let extra = u32::from(id >= 1000);
    let row = u32::from(id) - 1000 * extra;
    let attack = unsafe { read::<u32>(actor, 0x75d4 + 4 * extra) };
    let shapes = unsafe { read::<u32>(actor, 0x75dc + 4 * extra) };
    if attack == 0 || shapes == 0 {
        return Err("unbound HDE or HTS");
    }
    let hde = unsafe { read::<u32>(attack, 100) };
    let rows = unsafe { read::<u32>(attack, 104) };
    let hts = unsafe { read::<u32>(shapes, 100) };
    if hde == 0 || rows == 0 || hts == 0 || row >= unsafe { read::<u32>(hde, 8) } {
        return Err("missing attack row");
    }
    let group = u32::from(unsafe { read::<u8>(rows, row * 32 + 25) });
    if group >= unsafe { read::<u32>(hts, 8) } {
        return Err("missing hit shape group");
    }
    Ok(())
}
