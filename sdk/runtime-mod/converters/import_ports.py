#!/usr/bin/env python3
"""Convert mhgu-mods registration sources and local converter output, without running plugins."""
import argparse
import json
import os
import re
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib

from tools import frontier_handoff as handoff
from tools import frontier_pack as release
from tools.dalamadur import prepare_quests
from tools.frontier_effects import MOD, MRL, TEX, build_effects, check_material, effect_tables, geometry_rows
from tools.frontier_media import media_rows, unpack_media
from tools.frontier_monsters import GENERATORS, build_bindings, build_monsters
from tools.frontier_timing import (STATE_COUNTS, WEAPONS, equipment, part_clocks, private_steps, program_header,
                                   table_clocks, unused_handoffs)
from tools.frontier_quest import OBJECTIVES, ArenaQuest, Payout, build_arena_quests, emit, has_parameters, members, read_archive, reward_table
from tools.mh4u_data import build_assets, read_data
from tools.port_textures import convert_art, icon_sheet
from tools.monster_port import actors, reward_manifest
from tools.weapon_ids import check_weapons, weapon_sources

ROOT = Path(__file__).resolve().parent
PLUGINS = ROOT / "plugins"
PORTS = json.loads((ROOT / "ports.json").read_bytes())
MAPS = {v["map"]: k for k, v in PORTS.items() if k.endswith("-maps")}
DIFFICULTY = {10334: (4, 24), 10701: (5, 47), 11408: (None, 80)}
LISTS = {"items", "weapons", "armor", "quests", "rewards", "monsters", "maps",
         "icons", "resources", "styles", "controllers"}
# Taken out of the board row by frontier_monster.py / mh4u_monster.py, not discarded.
QUEST_ASSETS = {"main_rewards", "second_rewards", "second_condition", "source_quest", "titles",
                "objective", "hp_rank", "stat_ranks", "stat_increase", "break_slot", "payout", "supplies"}


def unique(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate key: {key}")
        result[key] = value
    return result


def load(path):
    return json.loads(path.read_bytes(), object_pairs_hook=unique)


def encode(batch):
    data = json.dumps(batch, ensure_ascii=False, allow_nan=False, separators=(",", ":")).encode()
    if not batch or len(data) > 65536:
        raise ValueError(f"empty or oversized registration batch ({len(data)} bytes); split the input")
    return data


def merge(batch, doc):
    for key, rows in doc.items():
        if key in LISTS and isinstance(rows, list):
            if not all(isinstance(r, dict) for r in rows):
                raise ValueError(f"expected objects in {key}")
            batch.setdefault(key, []).extend(rows)
        elif key == "amulets" and isinstance(rows, dict):
            for section, entries in rows.items():
                if section not in {"tiers", "slot_pools", "skill_pools"} or not isinstance(entries, list) or not all(isinstance(r, dict) for r in entries):
                    raise ValueError(f"invalid amulet section {section}")
                batch.setdefault(key, {}).setdefault(section, []).extend(entries)
        elif key in ("effect_presets", "trait_presets") and isinstance(rows, dict):
            existing = batch.setdefault(key, {})
            if existing.keys() & rows.keys():
                raise ValueError(f"duplicate {key}")
            existing.update(rows)
        else:
            raise ValueError(f"unknown or malformed registration: {key}")


def directory(folder):
    if not folder.is_dir() or folder.is_symlink() or folder.absolute() != folder.resolve():
        raise ValueError(f"not a regular input directory: {folder}")
    return folder.resolve()


def tool(folder, name):
    exe = folder / (name + (".exe" if os.name == "nt" else ""))
    if not exe.is_file() or exe.is_symlink() or exe.resolve() != exe or not os.access(exe, os.X_OK):
        raise ValueError(f"missing or invalid local converter: {exe}")
    return exe


def motion_slots(path, lmt):
    magic, version, count = struct.unpack_from("<4sHH", lmt)
    if (magic, version) != (b"LMT\0", 67) or not 0 < count <= 256:
        raise ValueError(f"invalid hunter motion list: {path}")
    slots = struct.unpack_from(f"<{count}I", lmt, 8)
    if not any(slots) or any(off and not 8 + 4*count <= off <= len(lmt) - 64 for off in slots):
        raise ValueError(f"invalid hunter motion slots: {path}")
    return slots


def hunter_motions(exe, dat, name, files):
    weapon_frames = None
    args = [exe, dat, name]
    if name == 'magnet-spike':
        args.append('--with-parts')
    data = subprocess.check_output(args)
    # Older tools and clients with no w13w.mot emit just the original hunter ARC.
    if name == 'magnet-spike' and data.startswith(b'{'):
        header, _, data = data.partition(b'\n')
        parts = json.loads(header, object_pairs_hook=unique)
        weapon_frames = part_clocks(parts)
        files['native-only/w13w.json'] = header
    bank = PORTS[name]["motion_bank"]
    clips = []
    groups = ["0", "2", "4"] + (["reload"] if name == "gunlance-extreme" else [])
    expected = {rf"player\mot\{bank}\{group}" for group in groups}
    for path, kind, _, _, unpack in members(data):
        if path not in expected or kind != 0x76820D81:
            raise ValueError(f"unexpected hunter motion: {path}")
        expected.remove(path)
        lmt = unpack()
        slots = motion_slots(path, lmt)
        if name == "long-sword-extreme" and path.endswith("\\4") and (len(slots) != 189 or not slots[51]):
            raise ValueError("missing long sword instant slash")
        clips.extend(equipment(lmt, slots, path.rsplit("\\", 1)[-1]))
    if expected:
        raise ValueError(f"missing hunter motions: {sorted(expected)}")
    return data, clips, weapon_frames


def tables(folder):
    """Read a nativeNX/table tree or a selected subset. Never load examples implicitly."""
    folder = directory(folder)
    batch = {}
    for path in sorted(folder.rglob("*.json")):
        if path.is_symlink() or path.resolve() != path or not path.is_file():
            raise ValueError(f"not a regular table: {path}")
        parts = path.relative_to(folder).parts
        doc = load(path)
        key = {"item": "items", "quest": "quests", "monster_reward": "rewards"}.get(parts[0])
        if isinstance(doc, list) and key:
            doc = {key: doc}
        if not isinstance(doc, dict):
            raise ValueError(f"expected a table object in {path}")
        if "weapon" in doc:
            if doc.keys() - {"weapon", "archive", "presets", "effect_presets", "trait_presets", "derivations", "equipments"}:
                raise ValueError(f"unexpected weapon key in {path}")
            doc.setdefault("equipments", [])
            doc = {"weapons": [doc]}
        elif parts[:2] == ("equipment", "armor") or "armor" in doc:
            if "equipments" in doc and "armor" in doc:
                raise ValueError(f"ambiguous armor in {path}")
            rows = doc.pop("equipments") if "equipments" in doc else doc.pop("armor")
            defaults = {key: doc.pop(key) for key in ("archive", "part") if key in doc}
            doc["armor"] = [defaults | row for row in rows]
        if "presets" in doc:
            merge(batch, {"effect_presets": doc.pop("presets")})
        merge(batch, doc)
    for kind, field in (("items", "id"), ("quests", "quest_id"), ("maps", "id"), ("icons", "slot"),
                        ("monsters", "id"), ("styles", "id")):
        rows = batch.get(kind, [])
        if len({r[field] for r in rows}) != len(rows):
            raise ValueError(f"duplicate {kind}.{field}")
    if not any(batch.values()):
        raise ValueError("no registration rows")
    return batch


def drops(rows, items):
    total = 0
    for row in rows:
        if set(row) != {"item", "quantity", "weight"} or any(type(v) is not int for v in row.values()):
            raise ValueError(f"invalid drop: {row}")
        item, qty, weight = row["item"], row["quantity"], row["weight"]
        if not (1 <= item <= 2990 or item in items) or not 1 <= qty <= 99 or not 1 <= weight <= 100:
            raise ValueError(f"unknown item or invalid drop: {row}")
        total += weight
        yield item, qty, weight
    if total != 100:
        raise ValueError(f"drop weights sum to {total}, expected 100")


def gathering(points, items):
    # monster-port/src/gathering.rs: PSB stores only loot, not model-dependent geometry.
    if not {"body", "tail"}.intersection(points) or points.keys() - {"body", "tail", "shiny"}:
        raise ValueError("invalid gathering points")
    end = b"\xff\xff\0\0"
    for bank in ("items", "low", "high", "items", "g"):
        data = bytearray(b"\xff" * 26)
        struct.pack_into("<I", data, 0, 0x14120103)
        for slot, name in ((8, "tail"), (5, "body"), (14, "shiny")):
            if name not in points:
                continue
            point = points[name]
            if point.keys() - {"count", "items", "low", "high", "g"} or type(point["count"]) is not int or not 1 <= point["count"] <= (127 if slot == 14 else 255):
                raise ValueError(f"invalid {name} carve point")
            rows = point.get(bank, point["items"])
            first = (len(data) - 26) // 4
            if first + len(rows) >= 80:
                raise ValueError(f"{bank} exceeds 80 PSB records")
            data[slot] = first
            for item, qty, weight in drops(rows, items):
                data.extend(struct.pack("<BBH", weight, qty, item))
            data.extend(end)
        data[4] = (len(data) - 26) // 4
        yield bytes(data) + end * (80 - data[4])


def monster(folder, batch, files, profile, mh4u_quests, gu_native, destination):
    roster = actors(folder / "port.toml")
    frontier = profile["converter"] == "mhfz-monster-port"
    namespace = "frontier" if frontier else "mh4u"
    material_ids = range(20000, 40000) if frontier else range(40000, 43000)
    quest_ids = range(11000000, 12000000) if frontier else range(14000000, 14100000)
    materials = folder / "materials.json"
    if materials.exists():
        merge(batch, load(materials))
    items = {r["id"] for r in batch.get("items", [])}
    if len(items) != len(batch.get("items", [])) or any(type(i) is not int or i not in material_ids for i in items):
        raise ValueError(f"invalid material IDs: {folder}")
    rewards = folder / "rewards.json"
    if rewards.exists():
        reward_manifest(rewards.read_bytes(), {a.species for a in roster}, items)
        merge(batch, load(rewards))
    entities = profile["actors"] = {}
    for actor in roster:
        key = "gathering.json" if actor.role == "body" else f"gathering.{actor.role}.json"
        points = load(folder / key)
        source = actor.profile["source"]
        icon = (10000 if frontier else 14000) + int(source[2:5])
        entities[actor.role] = dict(source=source, species=actor.species, tag=actor.tag,
                                    icon_texture=dict(code=icon, path=fr"GUI\{namespace}\species\{actor.tag}"),
                                    counts={k: v["count"] for k, v in points.items()})
        for bank, data in enumerate(gathering(points, items)):
            files[f"enemy/hagi/hagi_s{bank}_{actor.tag}.psb"] = data
    config = load(folder / "quest.json")
    if set(config) != {"quests", "main_rewards"} or not config["quests"]:
        raise ValueError(f"invalid quest definition: {folder}")
    if folder.name == "em090-dalamadur" and mh4u_quests is not None:
        prepare_quests(config, mh4u_quests)
    roles = {a.role: a for a in roster}
    parties = profile.get("parties", [list(roles)])
    if sorted(r for party in parties for r in party) != sorted(roles):
        raise ValueError("encounters must partition the configured roles")
    teams = {tuple(roles[r].species for r in party): [roles[r] for r in party] for party in parties}
    groups = {key: [] for key in teams}
    encounters = profile["encounters"] = {}
    map_id = profile["map"]
    for quest in config["quests"]:
        number = quest["quest_id"]
        required = quest["required_species"]
        kinds = tuple(required) if isinstance(required, list) else (required,)
        template = quest["unlock"]["quest_id"]
        if (type(number) is not int or number not in quest_ids or number in encounters or kinds not in teams
                or quest.get("required_map") != (map_id if map_id >= 28 else None)
                or quest["icons"] != [entities[teams[kinds][0].role]["icon_texture"]["code"]]
                or quest["unlock"]["kind"] != "mirror" or template not in DIFFICULTY):
            raise ValueError(f"inconsistent quest: {number}")
        batch.setdefault("quests", []).append({k: v for k, v in quest.items() if k not in QUEST_ASSETS})
        encounter = encounters[number] = dict(template=template, actors=[a.tag for a in teams[kinds]])
        if "source_quest" in quest:
            encounter["source_quest"] = quest["source_quest"]
            if mh4u_quests is None:
                if gu_native:
                    raise ValueError("--mh4u-quests or --mh4u-dat required for Dalamadur quest conversion")
                continue  # Keep the source pointer instead of emitting a fabricated empty reward lane.
        inc, hp = DIFFICULTY[template]
        ranks = quest.get("stat_ranks")
        hp = quest.get("hp_rank", hp)
        objective = quest.get("objective", "slay")
        if (objective not in OBJECTIVES or type(hp) is not int or not 0 <= hp <= 255
                or ranks is not None and ("stat_increase" in quest or len(ranks) != 2
                                         or any(type(r) is not int or not 0 <= r <= 255 for r in ranks))):
            raise ValueError(f"invalid difficulty: {number}")
        inc = None if ranks else quest.get("stat_increase", inc)
        encounter.update(hp_rank=hp, stat_ranks=ranks, stat_increase=inc, objective=objective)
        for field in ("titles", "payout", "break_slot", "second_condition"):
            if field in quest:
                encounter[field] = quest[field]
        main = reward_table(quest.get("main_rewards", config["main_rewards"]), items)
        files[f"quest/{number}/rem_7{number%100000:05d}.rem"] = main
        second = supplies = payout = None
        if "second_rewards" in quest:
            second = reward_table(quest["second_rewards"], items, lane=quest.get("second_condition", 2))
            files[f"quest/{number}/rem_8{number%100000:05d}.rem"] = second
        if "supplies" in quest:
            supplies = quest["supplies"]
            files[f"quest/{number}/supp_{number}.sup"] = supplies.slots
            encounter["supply_triggers"] = list(supplies.triggers)
        if "payout" in quest:
            payout = Payout(**quest["payout"])
        groups[kinds].append(ArenaQuest(template, number, inc, hp, main, quest.get("titles"), objective,
                                        ranks, second, quest.get("break_slot"), payout, supplies))
    if gu_native:
        for key, quests in groups.items():
            primary, *extra = teams[key]
            build_arena_quests(gu_native, destination, quests, primary.species, primary.tag, map_id,
                               profile["spawn"], profile["titles"], client=profile["client"],
                               additional=extra, fixed_size_percent=profile.get("fixed_size_percent"))
    for p in [folder / "port.toml", folder / "quest.json", *folder.glob("gathering*.json")]:
        files[p.name] = p.read_bytes()


def registration(name, mh4u_quests=None, gu_native=None, destination=None, *,
                 sheet=None, frontier_dat=None, data_only=False, frontier_media=None, frontier_motions=None,
                 frontier_effects=None, plugins=None, monster_data=None):
    info = dict(PORTS[name])
    folder = PLUGINS / name
    batch, files = {"ports": [name]}, {}
    if name.startswith("em"):
        monster(folder, batch, files, info, mh4u_quests, gu_native, destination)
    if monster_data and info.get('converter') == 'mhfz-monster-port':
        banks, opaque, controllers = monster_data
        source = info['actors']['body']['source']
        controller = controllers[source]
        if controller['source'] != source or not controller['markers'] or not controller['sequences']:
            raise ValueError('invalid monster controller')
        files['native-only/controller.json'] = json.dumps(controller, indent=2).encode()
        info['motion'] = dict(source=source, markers=len(controller['markers']), sequences=len(controller['sequences']),
                              status='converted' if source in banks and banks[source]['clips'] else
                              'unbound' if source in banks else 'ecd' if source in opaque else 'missing')
    if "icon" in info:
        weapon = load(folder / "equipment.json")
        if weapon["weapon"] != info["style"]:
            raise ValueError(f"mismatched weapon class: {name}")
        batch["weapons"] = [weapon]
    if "relics" in info:
        batch["weapons"] = [load(folder / "weapon" / f"w{kind:02}.json") for kind in (0, 1, 11)]
        if sum(len(c["equipments"]) for c in batch["weapons"]) != len(info["relics"]):
            raise ValueError("relic source/model count mismatch")
    if sheet or frontier_dat:
        convert_art(info, destination, sheet, frontier_dat, data_only)
    if frontier_media:
        raw = subprocess.check_output([frontier_media, frontier_dat, name])
        info["media"] = unpack_media(raw, info, destination, files)
    if "motion_bank" in info:
        clips, weapon_frames = [], None
        if frontier_motions:
            files["motions.arc"], clips, weapon_frames = hunter_motions(frontier_motions, frontier_dat, name, files)
            files["native-only/equipment.json"] = json.dumps(clips, indent=2).encode()
        if frontier_effects:
            program = None
            if plugins and not has_parameters(frontier_dat):
                suffix = "." + WEAPONS[info["motion_bank"]][2].decode().lower()
                source, = [f for f in info.get("build", info.get("romfs", [])) if f.endswith(suffix)]
                program = (source, convert_input(plugins / name / "target/assets" / source, "romfs" in info))
            destination.parent.mkdir(exist_ok=True, parents=True)
            info["effects"] = build_effects(frontier_effects, frontier_dat, gu_native, info["motion_bank"],
                                            files, clips, destination.parent, program, weapon_frames)
    files["profile.json"] = json.dumps(info, ensure_ascii=False, indent=2).encode()
    return batch, files


def check_species(src, name):
    # Match the constants generated by monster-port::resources, not a filename alone.
    frontier = PORTS[name]["converter"] == "mhfz-monster-port"
    expected = {"SPECIES" + ("" if frontier else "_" + a.role.upper()): (a.species & 255, a.species >> 8)
                for a in actors(PLUGINS / name / "port.toml")}
    kind = r"(?:mhgu_sdk|gu_bindings)::monster::MonsterKind"
    entries = re.findall(rf"(?m)^\s*pub const (SPECIES\w*):\s*{kind}\s*=\s*"
                         rf"{kind}::large\((\d+),\s*(\d+)\)\.unwrap\(\);", src)
    if len(entries) != len(expected) or {k: (int(a), int(b)) for k, a, b in entries} != expected:
        raise ValueError(f"bindings.rs species mismatch for {name}")


def convert_input(path, runtime):
    if (path.is_symlink() or not path.is_file() or path.resolve() != path
            or not 0 < path.stat().st_size <= (1 if runtime else 32) * 1024**2):
        raise ValueError("symlink, empty or oversized input")
    data = path.read_bytes()
    if path.suffix == ".rs":
        # Only accept trusted converter output. This is Rust source, not a runtime script.
        src = data.decode("utf-8").replace("//! Generated by", "// Generated by")
        if path.name == "bindings.rs":
            name = path.parents[2].name
            check_species(src, name)
            if name in GENERATORS and not all(s in src for s in ('pub const RESOURCES:', 'pub fn motion_sounds(')):
                raise ValueError(f"incomplete Frontier bindings.rs for {name}: resource declarations alone are not playable")
        if path.parents[2].name == 'tarnished':
            attack = {'starscourge': 'CRY', 'ruins': 'WAVE', 'rivers': 'CORPSE_1'}[path.stem]
            if f'pub const {attack}_TIME: Timeline' not in src:
                raise ValueError(f'expected generated timeline, not controller source: {path.name}')
        src = src.replace("crate::sweep::Blade", "crate::ports::tarnished::sweep::Blade")
        src = src.replace("mhgu_sdk::", "gu_bindings::").replace("mhfz_sdk::", "crate::ports::frontier::")
        if not src.strip():
            raise ValueError("empty Rust bindings")
        data = src.encode()
    if path.suffix.startswith(".f") and not path.suffix.endswith("se"):
        expected = path.suffix[1:].upper().encode()
        states = STATE_COUNTS[expected]
        if not data.startswith(program_header(expected)) or data[16+states*24:18+states*24] != b"HZ":
            raise ValueError("wrong action table format/version")
    return data


def battle_assets(folder):
    tables = {name: convert_input(folder/name, True) for name in ('magnet_spike.fmsa', 'frontier_ms_sound.flse')}
    for f in ('routes.bin', 'motion_fx.bin', 'selectors.bin'):
        tables['frontier_ms_'+f] = convert_input(folder/'effects'/f, True)
    return read_archive(folder/'magnet_spike.arc', 128), read_archive(folder/'icon.tex', 1), tables


def motion_audit(raw, bank, clocks):
    hunter, female, parts = {}, {}, {}
    for path, kind, _, _, unpack in members(raw):
        if kind != 0x76820d81 or path.endswith(r'\reload'):
            continue
        is_hunter = path.startswith(rf'player\mot\{bank}' + '\\')
        if not is_hunter and not path.startswith('weapon\\frontier\\magnet_spike\\mot\\'):
            continue
        group = int(path.rsplit('\\', 1)[1])
        lmt = unpack()
        for slot, offset in enumerate(motion_slots(path, lmt)):
            if not offset:
                continue
            frames, loop = struct.unpack_from('<Ii', lmt, offset+8)
            if not frames or not -1 <= loop < frames:
                raise ValueError(f'invalid motion clock: {path} slot {slot}')
            if is_hunter:
                (female if slot >= 128 else hunter)[1000 + group*100 + slot%128] = frames
            else:
                parts[group, slot] = frames
    actions = clocks['actions']
    private = private_steps(actions)
    if not private:
        raise ValueError(f'no private playback in {bank}')
    for step in private:
        clip = step['clip']
        if clip not in hunter or step['start'] >= min(hunter[clip], female.get(clip, hunter[clip])):
            raise ValueError(f'missing or short hunter motion: {bank} {clip}')
        if bank == 'frontier_ms' and step['start'] >= parts.get(divmod(clip-1000, 100), 0):
            raise ValueError(f'missing or short weapon motion: {bank} {clip}')
    return dict(states=WEAPONS[bank][1], active_states=sum(bool(a['steps']) for a in actions),
                steps=sum(len(a['steps']) for a in actions),
                branches=sum(len(a['branches']) for a in actions), events=sum(len(a['events']) for a in actions),
                private_steps=len(private), private_clips=len({s['clip'] for s in private}),
                unused_handoffs=unused_handoffs(bank, actions, hunter.keys() | female.keys(), parts))


def import_weapon(assets, name, info, batch, dest, files, data_only):
    raw, icon, tables = assets
    bank = info['motion_bank']
    program, = [data for key, data in tables.items() if key.endswith('.'+WEAPONS[bank][2].decode().lower())]
    clocks = table_clocks(program, bank, program=True)
    sound, = [data for key, data in tables.items() if key.startswith(bank+'_sound.') and key.endswith('se')]
    end = 2000
    for offset, count in struct.iter_unpack('<HH', sound[:2000]):
        if offset != end:
            raise ValueError(f'invalid {bank} sound directory')
        end += 12*count
    if end != len(sound) or any(not 1 <= ch <= 4 for ch in sound[2003::12]):
        raise ValueError(f'invalid {bank} sound events')
    fx = {Path(k).name.removeprefix('frontier_ms_'): v for k,v in tables.items() if k.endswith('.bin')}
    routes, layers, _ = effect_tables(bank, fx)
    if name == 'magnet-spike':
        if len(routes) < 47 or layers > 65535:
            raise ValueError('invalid Magnet Spike route count')
        check_magnet_spike(raw, icon, batch['weapons'][0], info, layers)
    audit = motion_audit(raw, bank, clocks)
    audit.update(routes=len(routes), motion_fx=len(fx['motion_fx.bin'])//18, sound_events=(end-2000)//12)
    files['native-only/motion-audit.json'] = json.dumps(audit, indent=2).encode()
    if data_only:
        files['native-only/actions.json'] = json.dumps(clocks, indent=2).encode()
    files.update({'target/assets/'+k: v for k,v in tables.items()})
    tag = name.replace('-', '_') if icon else bank.removeprefix('frontier_')
    emit(dest, f'arc/frontier/{tag}.arc', raw)
    if icon:
        emit(dest, info['icon_path'].replace('\\', '/') + '.tex', icon)


def check_magnet_spike(raw, icon, weapon, info, layers):
    if len(icon) != 24+64*64*4 or struct.unpack_from('<4s5I', icon) != (
            b'TEX\0', 0x200080a0, 64<<19 | 64<<6 | 1, 0x10701, 64*64*4, 0):
        raise ValueError('expected a 64x64 Magnet Spike icon')

    motions = {rf'player\mot\frontier_ms\{g}': 128+n for g, n in ((0,85), (2,25), (4,100))}
    motions.update({rf'weapon\frontier\magnet_spike\mot\{g}': n for g, n in ((0,85), (1,70), (2,25), (4,100))})
    shapes = {rf'player\hit\frontier_ms\melee_{i}' for i in range(1,9)}
    shapes.update((r'player\hit\frontier_ms\shock', r'player\hit\frontier_ms\bind_finisher'))
    models = {row['model'] for row in weapon['equipments']}
    textures, materials, seen = set(), set(), set()
    media, effects = [], []
    total = 0
    for entry in members(raw):
        path, kind, flags, _, unpack = entry
        total += flags & 0x1fffffff
        if total > 256*1024**2 or (path, kind) in seen:
            raise ValueError(f'oversized or duplicate Magnet Spike resource: {path}')
        seen.add((path, kind))
        if path.startswith(('sound\\', 'GUI\\')):
            media.append(entry)
        elif path.startswith('effect\\'):
            effects.append(entry)
        elif kind == 0x76820d81 and path in motions:
            if len(motion_slots(path, unpack())) != motions.pop(path):
                raise ValueError(f'wrong motion bank size: {path}')
        elif kind == 0x5653c1b0 and path in shapes and unpack().startswith(b'HTS\0'):
            shapes.remove(path)
        elif kind == TEX and any(path.startswith(m+'_') for m in models) and unpack().startswith(b'TEX\0'):
            textures.add(path)
        elif kind == MRL and path in models:
            check_material(unpack(), textures)
            materials.add(path)
        elif kind == MOD and path in materials and unpack().startswith(b'MOD\0'):
            models.remove(path)
        else:
            raise ValueError(f'unexpected Magnet Spike resource: {path}')
    if models or motions or shapes:
        raise ValueError(f'incomplete Magnet Spike archive: {sorted(models | motions.keys() | shapes)}')
    media_rows(media, info)
    geometry_rows(effects, info['motion_bank'], layers)


def write_mod(base, name, batch, dependency):
    base.mkdir(exist_ok=True, parents=True)
    (base / "content.json").write_bytes(encode(batch))
    ini = f"[mod]\nid = gu-{name}\nname = GU {name}\nversion = 1.0.0\nkind = lua\napi = 1\ngame = 1.4.0\nlua = main.lua\n"
    if dependency:
        ini += f"\n[dependencies]\ngu-{dependency} = >=1.0.0\n"
    (base / "mod.ini").write_bytes(ini.encode())
    (base / "main.lua").write_bytes(b'assert(rm.register_content(assert(rm.asset_read("content.json"))))\n')


def export(names, output, plugins=None, data_only=False, table_dir=None, mh4u_quests=None, gu_native=None,
           mh4u_dat=None, frontier_dat=None, mh4u_tools=None, frontier_motions=None, frontier_media=None,
           frontier_effects=None, frontier_monsters=None, magnet_spike_assets=None, frontier_pack=None,
           monster_bindings=None, vita_elf=None, frontier_handoff=None):
    if not names and not table_dir or table_dir and names:
        raise ValueError("select ports or --tables, not both")
    if names == ["all"]:
        if frontier_pack or frontier_handoff:
            names = [n for n, port in PORTS.items() if (frontier_pack and release.supported(n, port))
                     or (frontier_handoff and n in handoff.SOURCES)]
        else:
            # Preserve the original all --plugins build when no handoff is supplied.
            names = [n for n in PORTS if data_only or n not in handoff.SOURCES]
    if len(set(names)) != len(names) or set(names) - PORTS.keys():
        raise ValueError("unknown or duplicate port; see --list")
    if output.exists() or output.is_symlink():
        raise ValueError(f"output already exists: {output}")
    trio = set(names).intersection(handoff.SOURCES)
    if frontier_handoff:
        if not trio or (not frontier_pack and (plugins or set(names) != trio)) or any((table_dir, magnet_spike_assets,
                mh4u_quests, gu_native, mh4u_dat, frontier_dat, mh4u_tools, frontier_motions, frontier_media,
                frontier_effects, frontier_monsters, monster_bindings, vita_elf)):
            raise ValueError('--frontier-handoff requires handoff ports without other source converters')
    elif trio and (not data_only or frontier_pack):
        raise ValueError('missing --frontier-handoff for ' + ', '.join(sorted(trio)))
    if vita_elf and (not monster_bindings or frontier_pack):
        raise ValueError('--vita-elf requires --monster-bindings without --frontier-pack')
    if monster_bindings:
        if not set(names).intersection(GENERATORS):
            raise ValueError('--monster-bindings requires a Frontier monster')
        if frontier_pack:
            if not data_only:
                raise ValueError('ARC resource bindings require --data-only; use --plugins for complete bindings')
        else:
            if (not vita_elf or not frontier_dat or not gu_native or gu_native.name != 'nativeNX'
                    or plugins or data_only or set(names) - GENERATORS.keys()):
                raise ValueError('--monster-bindings requires Frontier monsters, --frontier-dat, --gu-native .../nativeNX '
                                 'and --vita-elf, without --plugins or --data-only')
            vita_elf = vita_elf.absolute()
            if read_archive(vita_elf, 128, header=True) != b'\x7fELF':
                raise ValueError('expected a plain Vita ELF')
        monster_bindings = directory(monster_bindings)
    if frontier_pack:
        if (not set(names) - trio or any(not release.supported(n, PORTS[n]) for n in names if n not in trio)
                or any((magnet_spike_assets, mh4u_quests, gu_native, mh4u_dat, frontier_dat, mh4u_tools,
                        frontier_motions, frontier_media, frontier_effects, frontier_monsters))):
            raise ValueError('--frontier-pack requires packaged ports without other source converters')
        external = [n for n in names if n.startswith('em') or n == 'tarnished']
        if plugins and (data_only or not external):
            raise ValueError('--plugins with --frontier-pack is only for monster or tarnished build inputs')
        if external and not data_only and not plugins:
            raise ValueError('missing --plugins build inputs for ' + ', '.join(external) + '; or use --data-only')
    if magnet_spike_assets is not None:
        if names != ['magnet-spike'] or plugins or data_only or frontier_dat:
            raise ValueError('--magnet-spike-assets requires only magnet-spike, without --plugins, --frontier-dat or --data-only')
        magnet_spike_assets = directory(magnet_spike_assets)
    if mh4u_tools:
        if (data_only or plugins or not mh4u_dat or not gu_native or gu_native.name != "nativeNX"
                or not names or set(names) - {"mh4u-maps", "em090-dalamadur"}):
            raise ValueError("--mh4u-tools requires mh4u-maps or em090-dalamadur, --mh4u-dat and "
                             "--gu-native .../nativeNX, without --data-only or --plugins")
        mh4u_tools = directory(mh4u_tools)
    if plugins:
        plugins = directory(plugins)
    if mh4u_quests:
        if "em090-dalamadur" not in names:
            raise ValueError("--mh4u-quests requires em090-dalamadur")
        mh4u_quests = read_archive(mh4u_quests.absolute(), 128)
    sheet = None
    if mh4u_dat:
        mh4u_dat = mh4u_dat.absolute()
        if any("icon_tiles" in PORTS[name] for name in names):
            sheet = icon_sheet(read_data(mh4u_dat, "core_common.arc"))
        elif not mh4u_tools:
            raise ValueError("--mh4u-dat requires a MH4G/MH4U monster port or --mh4u-tools")
        if "em090-dalamadur" in names and mh4u_quests is None:
            mh4u_quests = read_data(mh4u_dat, "quest01.arc")
    weapons = {n for n in names if "motion_bank" in PORTS[n]}
    if frontier_effects:
        if not data_only or not frontier_dat or not gu_native or not weapons:
            raise ValueError("--frontier-effects requires --data-only, --frontier-dat, --gu-native and a Frontier weapon port")
        frontier_effects = tool(directory(frontier_effects), "frontier-effects")
    if frontier_motions:
        if not data_only or not frontier_dat or not weapons:
            raise ValueError("--frontier-motions requires --data-only, --frontier-dat and a Frontier weapon port")
        frontier_motions = tool(directory(frontier_motions), "frontier-motions")
    monsters = {n for n in names if PORTS[n].get("converter") == "mhfz-monster-port"}
    if frontier_monsters:
        if not data_only or not frontier_dat or not monsters:
            raise ValueError("--frontier-monsters requires --data-only, --frontier-dat and a Frontier monster port")
        frontier_monsters = tool(directory(frontier_monsters), "frontier-monsters")
    media_ports = weapons | monsters
    if frontier_media:
        if not data_only or not frontier_dat or not media_ports:
            raise ValueError("--frontier-media requires --data-only, --frontier-dat and a Frontier weapon or monster port")
        frontier_media = tool(directory(frontier_media), "frontier-media")
    if frontier_dat:
        if not frontier_motions and not frontier_media and not frontier_effects and not any(
                "weapon_tile" in PORTS[n] or "map_txb_index" in PORTS[n]
                or PORTS[n].get("converter") == "mhfz-monster-port" for n in names):
            raise ValueError("--frontier-dat requires a Frontier icon or map port")
        frontier_dat = directory(frontier_dat)
        if (frontier_dat / "dat").is_dir() and not (frontier_dat / "mhf.bin").exists():
            frontier_dat = directory(frontier_dat / "dat")
        if monster_bindings:
            for table in ('mhfdat.bin', 'mhfsdt.bin', 'mhfemd.bin'):
                header = read_archive(frontier_dat/table, 64, header=True)
                if len(header) < 4 or header in (b'ecd\x1a', b'exf\x1a'):
                    raise ValueError(f'expected plain {table} for monster bindings')
    if gu_native:
        if not mh4u_tools and not frontier_effects and not any(name.startswith("em") for name in names):
            raise ValueError("--gu-native requires a monster port, --frontier-effects or --mh4u-tools")
        gu_native = directory(gu_native)
    deps = {name: MAPS.get(PORTS[name].get("map")) for name in names if name.startswith("em")}
    names = list(dict.fromkeys([dep for dep in deps.values() if dep] + names))
    manifests = [(slug, p) for slug, p in weapon_sources() if slug in names]
    if manifests:
        check_weapons(manifests, sources=weapon_sources())
    missing, features = [], []
    output.parent.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        stage = Path(tmp).resolve() / "out"
        if frontier_pack:
            release.unpack(frontier_pack, stage.parent)
        handoff_data = handoff.read(frontier_handoff, trio, PORTS) if frontier_handoff else {}
        monster_data = None
        if frontier_monsters:
            controllers = json.loads(read_archive(frontier_monsters.with_suffix('.json'), 1), object_pairs_hook=unique)
            banks, opaque = build_monsters(frontier_monsters, frontier_dat, stage/'converter/frontier-monsters')
            monster_data = banks, opaque, controllers
        for name in names or ["tables"]:
            info = PORTS.get(name, {})
            base = stage / "runtime_mods" / f"gu-{name}"
            dest = (stage / "converter" / name if data_only else base) / "romfs/nativeNX"
            batch, files = (tables(table_dir), {}) if table_dir else registration(
                name, mh4u_quests, gu_native, dest, sheet=sheet, frontier_dat=frontier_dat, data_only=data_only,
                frontier_media=frontier_media if name in media_ports else None,
                frontier_motions=frontier_motions, frontier_effects=frontier_effects, plugins=plugins,
                monster_data=monster_data)
            assets = battle_assets(magnet_spike_assets) if magnet_spike_assets else None
            if name in handoff_data:
                arc, events, headers = handoff_data[name]
                bank = dest / f"arc/player/quest/w{info['weapon']:02}.arc"
                bank.parent.mkdir(parents=True, exist_ok=True)
                bank.write_bytes(arc)
                files['events.csv'] = events
                files.update(headers)
            elif frontier_pack:
                assets = release.port_assets(stage.parent, name, info, batch, files, dest)
                if monster_bindings and name in GENERATORS:
                    tag = json.loads(files['profile.json'])['actors']['body']['tag']
                    src = subprocess.check_output([tool(monster_bindings, 'frontier-resources'),
                        PLUGINS/name/'port.toml', dest/f'arc/enemy/{tag}.arc']).decode('utf-8')
                    check_species(src, name)
                    files['native-only/resources.rs'] = src.replace('mhgu_sdk::', 'gu_bindings::').encode()
            if assets:
                import_weapon(assets, name, info, batch, dest, files, data_only)
            if data_only:
                files["content.json"] = encode(batch)
            else:
                write_mod(base, name, batch, deps.get(name))
                if monster_bindings and name in GENERATORS:
                    plugins = stage.parent / 'plugins'
                    build_bindings(tool(monster_bindings, GENERATORS[name]), frontier_dat, gu_native, vita_elf,
                                   PLUGINS/name/'port.toml', plugins/name, dest, files)
                if mh4u_tools:
                    plugins = stage.parent / "plugins"
                    exe = tool(mh4u_tools, "mh4u-stage-port" if name == "mh4u-maps" else "dalamadur-assets")
                    build_assets(exe, mh4u_dat, gu_native, PLUGINS / name, plugins / name, dest, files)
                if "build" in info:
                    features.append(name)
                inputs = info.get("build", info.get("romfs", []))
                for file in inputs:
                    rel = Path(name) / "target/assets" / file
                    local = files.pop('target/assets/'+file, None)
                    if plugins is None and local is None:
                        missing.append(str(rel))
                        continue
                    try:
                        data = local if local is not None else convert_input(plugins / rel, "romfs" in info)
                        if (name == 'tarnished' and local is not None and (plugins/rel).exists()
                                and convert_input(plugins/rel, False) != local):
                            raise ValueError('routes disagree with packaged tarnished.arc')
                    except (OSError, ValueError) as e:
                        missing.append(f"{rel}: {e}")
                        continue
                    dest = (base / "romfs/nativeNX/relink" / name / file if "romfs" in info
                            else stage / "plugins" / rel)
                    dest.parent.mkdir(exist_ok=True, parents=True)
                    dest.write_bytes(data)
            for path, data in files.items():
                dest = stage / "converter" / name / path
                dest.parent.mkdir(exist_ok=True, parents=True)
                dest.write_bytes(data)
        if missing:
            raise ValueError("missing or invalid converter inputs:\n" + "\n".join(missing))
        stage.rename(output)
    return features


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ports", nargs="*", help="port names or all")
    parser.add_argument("--plugins", type=Path, help="trusted local mhgu-mods/plugins with target/assets")
    parser.add_argument("--frontier-pack", type=Path, help="original 202612260750 Frontier .7z (bsdtar, data only from NRO)")
    parser.add_argument("--frontier-handoff", type=Path, help="20261227 Hammer / Hunting Horn / Lance source ZIP")
    parser.add_argument("--monster-bindings", type=Path, help="trusted monster tools for ARC resources or a full Frontier build")
    parser.add_argument("--vita-elf", type=Path, help="matching plain Frontier Vita ELF for full monster bindings")
    parser.add_argument("--magnet-spike-assets", type=Path, help="trusted local magnet-spike-battle output with icon.tex")
    parser.add_argument("--gu-native", type=Path, help="local GU 1.4.0 nativeNX templates for quests or weapon FX")
    parser.add_argument("--mh4u-quests", type=Path, help="MH4G/MH4U quest01.arc for the three Dalamadur missions")
    parser.add_argument("--mh4u-dat", type=Path, help="extracted MH4U/MH4G RomFS or plain MH4G CCI: quests and icons")
    parser.add_argument("--mh4u-tools", type=Path, help="trusted local mh4u-stage-port and dalamadur-assets directory for MH4G")
    parser.add_argument("--frontier-dat", type=Path, help="local Frontier PC client root or dat directory (Pillow for icons and map bounds)")
    parser.add_argument("--frontier-motions", type=Path, help="trusted local frontier-motions directory (hunter-only, --data-only)")
    parser.add_argument("--frontier-monsters", type=Path, help="trusted frontier-monsters directory (plain PAC motion banks and controller timing, --data-only)")
    parser.add_argument("--frontier-effects", type=Path, help="trusted frontier-effects directory (FX and timing, --data-only)")
    parser.add_argument("--frontier-media", type=Path, help="trusted frontier-media directory (SFX and HUD, --data-only)")
    parser.add_argument("--tables", type=Path, help="convert one nativeNX/table tree instead of named ports")
    parser.add_argument("--out", type=Path, help="new output directory; never overwrite")
    parser.add_argument("--data-only", action="store_true", help="emit converter data only, not installable mods")
    parser.add_argument("--list", action="store_true")
    args = parser.parse_args()
    if args.list:
        for name, info in PORTS.items():
            print(name, info.get("converter", "builtin"), *info.get("build", info.get("romfs", [])))
        return
    if not args.out:
        parser.error("--out is required")
    try:
        features = export(args.ports, args.out, args.plugins, args.data_only, args.tables, args.mh4u_quests,
                          args.gu_native, args.mh4u_dat, args.frontier_dat, args.mh4u_tools, args.frontier_motions,
                          args.frontier_media, args.frontier_effects, args.frontier_monsters, args.magnet_spike_assets,
                          args.frontier_pack, args.monster_bindings, args.vita_elf, args.frontier_handoff)
    except (KeyError, OSError, TypeError, ValueError, AttributeError, IndexError, StopIteration,
            struct.error, zlib.error, subprocess.CalledProcessError) as e:
        parser.error(str(e))
    if features:
        print(f'RELINK_GU_ASSETS={(args.out.resolve() / "plugins").as_posix()}')
        print('GU_CARGO_FLAGS="--features ' + ','.join(features) + '"')
    if not args.data_only and not args.mh4u_tools and not args.magnet_spike_assets and not args.frontier_pack and not args.frontier_handoff:
        print("Provide matching local RomFS resources separately; do not load duplicate NRO or table rows.")


if __name__ == "__main__":
    main()
