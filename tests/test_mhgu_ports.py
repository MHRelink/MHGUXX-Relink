"""Offline registration converter checks. The ARC, action and cue fixtures are synthetic."""
import json
import os
from pathlib import Path
import re
import struct
import sys
import tempfile
import tomllib
from types import SimpleNamespace
import unittest
from unittest.mock import patch
import zipfile
import zlib

from gu_ports import populate, ports
from tools import frontier_effects as fx, frontier_timing as timing
from tools import frontier_monsters as monsters, monster_timing
from tools import frontier_media, frontier_quest as quest, mh4u_data, port_textures as art

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ports.ROOT.parent))
import rmod_check


# Minimal, compressed test archives; no game data needed.
def arc(version, entries):
    data = bytearray(struct.pack('<4sHHI', b'ARC\0', version, len(entries), 0) + bytes(80 * len(entries)))
    for i, (name, kind, blob) in enumerate(entries):
        packed = zlib.compress(blob)
        struct.pack_into('<64s4I', data, 12 + 80*i, name.encode(), kind, len(packed), len(blob), len(data))
        data.extend(packed)
    return data


def sound_banks(base, banks):
    rows = []
    for bank in banks:
        path = base+'\\'+bank
        wave = path+r'\w00'
        sb = struct.pack('<4s7I', b'SBKR',4,1,1,0,0x08020001,0,0) + wave.encode()+b'\0'
        sb += struct.pack('<I72xBB2x', 0x79c47b59,1,1)
        sr = bytearray(188)
        struct.pack_into('<4sII20xI', sr,0,b'SRQR',5,1,184)
        struct.pack_into('<HB5xB',sr,52,4096,1,1)
        struct.pack_into('<HH',sr,52+28,65535,1)
        struct.pack_into('<I',sr,184,188)
        sr.extend(path.encode()+b'\0')
        dsp = bytearray(376)
        struct.pack_into('<3I84xII',dsp,0,2,0x01000001,8,14,44100)
        rows.extend([(path,0x15d782fb,sb), (path,0x1bcc4966,sr), (wave,0x79c47b59,dsp)])
    return rows


def particles(bank, layers):
    prefix = 'effect\\'+bank+'\\'
    mrl = struct.pack('<4s5I12x64s', b'MRL\0', 34,1,1,0xb2d34c60,24, (prefix+'t').encode())
    efl = bytearray(192)
    struct.pack_into('<4s12xHH', efl, 0, b'EFL\0',1,1)
    struct.pack_into('<64s', efl, 128, (prefix+'m').encode())
    rows = [(prefix+'t',fx.TEX,b'TEX\0'), (prefix+'m',fx.MRL,mrl), (prefix+'m',fx.MOD,b'MOD\0')]
    pel = struct.pack('<4s3I', b'PEL\0',15,0,layers)
    for i in range(layers):
        name = prefix+f'e{i}'
        rows.append((name,fx.EFL,efl))
        pel += bytes([len(name)]) + name.encode() + struct.pack('<49xH110x', i)
    pel += bytes(4)
    return rows + [(prefix+'particles',fx.PEL,pel)], pel


def mission(number, kinds, star):
    blob = bytearray(896)
    blob[4:8] = b'v005'
    struct.pack_into('<I', blob, 8, 240)
    struct.pack_into('<BB2xIB', blob, 240, 0, 40, 260, 255)
    struct.pack_into('<HH', blob, 260, 37, 2)
    struct.pack_into('<II', blob, 0x1c, 420, 438)
    for pos, flag in ((420, 0x8000), (438, 0x8003)):
        struct.pack_into('<IIHHHHH', blob, pos, flag, pos+10, 65535, 100, 38, 2, 65535)
    struct.pack_into('<I', blob, 0x28, 456)
    struct.pack_into('<I', blob, 456, 460)
    for i, kind in enumerate(kinds):
        struct.pack_into('<I5xB', blob, 460+40*i, kind, 1)
    struct.pack_into('<I', blob, 540, 0xffffffff)
    for pos in (0x34, 0x3c):
        struct.pack_into('<HBBBB', blob, pos, 100, 0, 51, 60, 62)
    struct.pack_into('<I', blob, 0xb4, 50)
    struct.pack_into('<IHBxB', blob, 0xbc, 544, number, star, 8)
    struct.pack_into('<IHH', blob, 0xcc, 0x101, kinds[0], 1)
    struct.pack_into('<5I', blob, 544, *([564]*5))
    struct.pack_into('<7I', blob, 564, *([592]*7))
    blob[592] = 65
    return blob


class TestPorts(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.out = self.root / 'out'

    def test_catalog(self):
        ports.export(['all'], self.out, data_only=True)
        self.assertFalse((self.out/'runtime_mods').exists())
        dest = self.out/'converter'
        self.assertEqual({p.name for p in dest.iterdir()}, ports.PORTS.keys())
        self.assertEqual(len(ports.PORTS), 23)
        for port in ports.PORTS.values():
            if 'motion_bank' in port:
                suffix = '.' + timing.WEAPONS[port['motion_bank']][2].decode().lower()
                self.assertEqual(sum(f.endswith(suffix) for f in port.get('build', port.get('romfs'))), 1)
        self.assertEqual(len(list(ports.PLUGINS.rglob('*.json'))), 46)
        rows = [ports.load(p) for p in dest.glob('*/content.json')]
        self.assertEqual(sum(len(w['equipments']) for r in rows for w in r.get('weapons', [])), 29)
        self.assertEqual([sum(len(r.get(k, [])) for r in rows) for k in ('items','rewards','quests')], [87,17,18])
        self.assertEqual(len(list(dest.rglob('*.psb'))), 45)
        for p in dest.rglob('*.psb'):
            data = p.read_bytes()
            self.assertEqual((len(data), struct.unpack_from('<I', data)[0]), (346, 0x14120103))
            for slot in [5,8,14]:
                if data[slot] == 255:
                    continue
                pos = 26+4*data[slot]
                total = 0
                while data[pos:pos+4] != b'\xff\xff\0\0':
                    total += data[pos]
                    pos += 4
                self.assertEqual(total, 100)
        self.assertEqual(len(list(dest.rglob('*.rem'))), 15)
        for p in dest.rglob('*.rem'):
            data = p.read_bytes()
            end = 24+4*data[9]
            self.assertEqual((len(data), data[8]), (184, 1))
            if data[9]:
                self.assertEqual(sum(data[27:end:4]), 100)
                self.assertEqual(data[end:end+4], b'\0\0\0\xff')
        self.assertEqual(ports.load(dest/'frontier-maps/profile.json')['areas'][1]['shift'], [-8044,0,-8600])
        self.assertEqual(ports.load(dest/'mh4u-maps/profile.json')['areas'][0]['offset'], [6800,5300])
        actors = [a for p in dest.glob('em*/profile.json') for a in ports.load(p)['actors'].values()]
        self.assertEqual(len({a['species'] for a in actors}), 9)
        runtime = ROOT/'runtime/gu/src/ports'
        source = '\n'.join(p.read_text('utf8') for p in runtime.rglob('*.rs'))
        for a in actors:
            icon = a['icon_texture']
            self.assertIn('code: '+str(icon['code'])+',', source)
            self.assertIn(json.dumps(icon['path']), source)
        paths = set(re.findall(r'env!\("RELINK_GU_ASSETS"\),\s*"/([^"\n]+)"', source))
        self.assertEqual(len(paths), 45)
        self.assertEqual(paths, {f'{n}/target/assets/{f}' for n, d in ports.PORTS.items()
                                 if d.get('converter') != 'frontier-handoff' for f in d.get('build', [])})
        handoff = {n: d for n, d in ports.PORTS.items() if d.get('converter') == 'frontier-handoff'}
        self.assertEqual(handoff.keys(), ports.handoff.SOURCES.keys())
        for folder, name, weapon, style in [('hammer', 'hammer-extreme', 2, 51002),
                ('horn', 'hunting-horn-extreme', 12, 51212), ('lance', 'lance-extreme', 3, 51003)]:
            self.assertEqual((handoff[name]['weapon'], handoff[name]['style']), (weapon, style))
            self.assertEqual(ports.load(dest/name/'content.json'), {'ports': [name]})
            path = runtime/'handoff'/folder
            local = {p.name for p in path.rglob('*.h')} | {'relink.h'}
            includes = {Path(h).name for p in path.rglob('*') if p.suffix in ('.c', '.h')
                        for h in re.findall(r'#include "([^"]+)"', p.read_text('utf8'))}
            self.assertEqual(includes - local, set(handoff[name]['build']))
        features = tomllib.loads((ROOT/'runtime/gu/Cargo.toml').read_text('utf8'))['features']
        self.assertEqual(set(features)-{'extreme','replay'}, {n for n, d in ports.PORTS.items() if 'build' in d})

    def test_tables(self):
        example = ports.PLUGINS/'mhgu-sdk-runtime/examples'
        batch = ports.tables(example)
        self.assertEqual([len(batch[k]) for k in ('armor','amulets','weapons','effect_presets','trait_presets',
                                                   'items','quests','rewards')], [6,3,5,5,3,3,5,2])
        self.assertEqual(batch['armor'][0]['archive']['female'], r'arc\example\armor_1300_f')
        folder = self.root/'table/item'
        folder.mkdir(parents=True)
        (folder/'a.json').write_text('[{"id":31001}]')
        path = folder/'b.json'
        for invalid in ('{"items":[{"id":31001}]}','{"items":[],"items":[]}', '{"other":[]}',
                        '{"ports":["tonfa"]}', '{"amulets":{"unknown":[]}}'):
            path.write_text(invalid)
            with self.assertRaises(ValueError):
                ports.export([], self.out, table_dir=folder.parent)
            self.assertFalse(self.out.exists())
        path.write_text('{"items":[{"id":31002}]}')
        ports.export([], self.out, table_dir=folder.parent)
        self.assertEqual(ports.load(self.out/'runtime_mods/gu-tables/content.json')['items'], [{'id':31001},{'id':31002}])
        with self.assertRaises(ValueError):
            ports.encode({'items':['x'*65536]})

    def test_mods(self):
        fixture = SimpleNamespace(files={})
        populate(fixture)
        for path, data in fixture.files.items():
            name, filename = path.split('/')[-2:]
            file = self.root/name/'target/assets'/filename
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_bytes(data)
        names = ['tonfa', 'magnet-spike', 'em057_11-howling-zinogre', 'em090-dalamadur']
        with self.assertRaisesRegex(ValueError, 'bindings.rs'):
            ports.export(names, self.out, self.root)
        self.assertFalse(self.out.exists())
        for name in names[2:]:
            folder = self.root/name/'target/assets'
            folder.mkdir(parents=True)
            src = '//! Generated by test\nuse mhgu_sdk::monster::ActionId;\n'
            for actor in ports.actors(ports.PLUGINS/name/'port.toml'):
                suffix = '' if name == names[2] else '_'+actor.role.upper()
                src += (f'pub const SPECIES{suffix}: mhgu_sdk::monster::MonsterKind = '
                        f'mhgu_sdk::monster::MonsterKind::large({actor.species & 255}, {actor.species >> 8}).unwrap();\n')
            with self.assertRaisesRegex(ValueError, 'species mismatch'):
                ports.check_species(src.replace('large(', 'large(88, ', 1), name)
            if name in monsters.GENERATORS:
                src += 'pub const RESOURCES: &[Resource] = &[];\n'
                (folder/'bindings.rs').write_text(src)
                with self.assertRaisesRegex(ValueError, 'incomplete Frontier'):
                    ports.convert_input(folder/'bindings.rs', False)
                src += 'pub fn motion_sounds(clip: u16) {}\n'
            (folder/'bindings.rs').write_text(src)
            (folder/'ignored.nro').write_bytes(b'test')
        self.assertEqual(ports.export(names, self.out, self.root), names[2:])
        mods = self.out/'runtime_mods'
        self.assertEqual(len(list(mods.iterdir())), 6)
        for m in mods.iterdir():
            self.assertEqual(rmod_check.check_mod(m)[0], [])
        for name, dep in zip(names[2:], ('frontier-maps', 'mh4u-maps')):
            self.assertIn(f'gu-{dep} = >=1.0.0', (mods/('gu-'+name)/'mod.ini').read_text())
            binding = self.out/'plugins'/name/'target/assets/bindings.rs'
            self.assertIn('use gu_bindings::', binding.read_text())
            self.assertEqual(ports.convert_input(binding, False), binding.read_bytes())
        self.assertFalse(list(self.out.rglob('*.nro')))
        self.assertEqual(len(list(mods.glob('*/romfs/nativeNX/relink/*/*'))), 12)
        with self.assertRaisesRegex(ValueError, 'already exists'):
            ports.export(names, self.out)
        for data in (b'', bytes(128), bytes(1024**2 + 1)):
            p = self.root/'tonfa/target/assets/tonfa.ftfa'
            p.write_bytes(data)
            with self.assertRaises(ValueError):
                ports.convert_input(p, True)

    def test_frontier_handoff_limits(self):
        bad = self.root/'bad.zip'
        bad.write_bytes(b'not a ZIP')
        for name, opts, message in [('hammer-extreme', {}, 'missing --frontier-handoff'),
                ('all', dict(frontier_handoff=bad), 'invalid 20261227 handoff'),
                ('all', dict(frontier_handoff=bad, plugins=self.root), 'without other source'),
                ('tonfa', dict(frontier_handoff=bad), 'requires handoff'),
                ('lance-extreme', dict(frontier_handoff=bad, frontier_pack=bad), 'packaged ports'),
                ('lance-extreme', dict(frontier_pack=bad, data_only=True), 'missing --frontier-handoff')]:
            with self.assertRaisesRegex(ValueError, message):
                ports.export([name], self.out, **opts)
        with zipfile.ZipFile(bad, 'w') as z:
            z.writestr('MHGU/SHA256SUMS.txt', 'untrusted')
            z.writestr('../unwanted', 'ignored')
        with self.assertRaisesRegex(ValueError, 'checksum mismatch'):
            ports.export(['hammer-extreme'], self.out, frontier_handoff=bad)
        self.assertEqual(os.listdir(self.root), [bad.name])

    @unittest.skipUnless(os.environ.get('RELINK_FRONTIER_HANDOFF'), 'requires a local 20261227 source ZIP')
    def test_frontier_handoff(self):
        handoff = Path(os.environ['RELINK_FRONTIER_HANDOFF'])
        ports.export(['all'], self.out, data_only=True, frontier_handoff=handoff)
        installed = self.root/'installed'
        self.assertEqual(set(ports.export(['all'], installed, frontier_handoff=handoff)), ports.handoff.SOURCES.keys())
        for name, count in [('hammer-extreme', 287), ('hunting-horn-extreme', 227), ('lance-extreme', 423)]:
            data = self.out/'converter'/name
            mod = installed/'runtime_mods'/('gu-'+name)
            profile = ports.PORTS[name]
            bank = f"romfs/nativeNX/arc/player/quest/w{profile['weapon']:02}.arc"
            arc = (mod/bank).read_bytes()
            self.assertEqual(arc, (data/bank).read_bytes())
            self.assertEqual(struct.unpack_from('<4s2xH', arc), (b'ARC\0', count))
            self.assertEqual((data/'content.json').read_bytes(), (mod/'content.json').read_bytes())
            self.assertGreater(len((data/'events.csv').read_bytes().splitlines()), 1)
            assets = installed/'plugins'/name/'target/assets'
            self.assertEqual(set(os.listdir(assets)), set(profile['build']))
            for path in assets.iterdir():
                self.assertEqual(path.read_bytes(), (data/'target/assets'/path.name).read_bytes())
        self.assertFalse(list(self.root.rglob('*.nro')))
        self.assertFalse(list(self.root.rglob('*.c')))

    def test_frontier_pack_limits(self):
        bad = self.root/'bad.7z'
        bad.write_bytes(b'not the fixed package')
        with patch.object(ports.subprocess, 'run') as run:
            for name, opts, message in [('tonfa', {}, 'SHA-256'), ('mh4u-maps', {}, 'packaged ports'),
                    ('tonfa', dict(frontier_dat=self.root), 'other source'), ('tonfa', dict(plugins=self.root), '--plugins'),
                    ('em111-voljang', {}, 'missing --plugins'), ('tarnished', {}, 'missing --plugins'),
                    ('em111-voljang', dict(monster_bindings=self.root), '--data-only')]:
                with self.assertRaisesRegex(ValueError, message):
                    ports.export([name], self.out, frontier_pack=bad, **opts)
            run.assert_not_called()
        self.assertEqual(os.listdir(self.root), [bad.name])

    def test_frontier_binding_tools(self):
        name, tag = 'em111-voljang', 'em111_00'
        self.assertEqual(monsters.GENERATORS.keys(), {n for n, p in ports.PORTS.items()
                                                      if p.get('converter') == 'mhfz-monster-port'})
        gu = self.root/'nativeNX'
        gu.mkdir()
        vita = self.root/'test.elf'
        opts = dict(monster_bindings=self.root, vita_elf=vita, frontier_dat=self.root, gu_native=gu)
        for key in opts:
            with self.assertRaisesRegex(ValueError, '--monster-bindings'):
                ports.export([name], self.out, **dict(opts, **{key:None}))
        vita.write_bytes(b'no')
        with self.assertRaisesRegex(ValueError, 'Vita ELF'):
            ports.export([name], self.out, **opts)
        vita.write_bytes(b'\x7fELF')
        (self.root/'mhfdat.bin').write_bytes(b'ecd\x1a')
        with self.assertRaisesRegex(ValueError,'plain mhfdat'):
            ports.export([name], self.out, **opts)
        for table in ['mhfdat.bin','mhfsdt.bin','mhfemd.bin']:
            (self.root/table).write_bytes(b'mhf\x1a')
        _, files = ports.registration(name)
        psbs = [(k[:-4].replace('/', '\\'), 0x33a84e14, data) for k, data in files.items() if k.endswith('.psb')]
        cmd = b'EMC\0commands'
        enemy = arc(17, psbs+[(rf'enemy\cmd_tbl\{tag}_cmdtbl', 0x3aabba02, cmd)])
        def generate(args, cwd, check, env):
            self.assertEqual(args[0], 'voljang-assets')
            self.assertEqual(args[args.index('--vita')+1], vita)
            self.assertEqual(args[args.index('--romfs')+1], gu.parent)
            self.assertEqual(env['MHFZ_PYTHON'], sys.executable)
            self.assertEqual(args[-1], cwd/f'{tag}.arc')
            args[-1].write_bytes(enemy)
            args[-1].with_suffix('.bindings.rs').write_text(
                'pub const SPECIES: mhgu_sdk::monster::MonsterKind = mhgu_sdk::monster::MonsterKind::large(111, 0).unwrap();\n'
                'pub const RESOURCES: &[Resource] = &[];\npub fn motion_sounds() {}\n')
        with patch.object(ports,'tool',side_effect=lambda path,exe: exe), patch.object(ports,'convert_art'), \
                patch.object(ports,'build_arena_quests'), patch.object(ports.subprocess,'run',side_effect=generate):
            self.assertEqual(ports.export([name], self.out, **opts), [name])
        nx = self.out/'runtime_mods'/('gu-'+name)/'romfs/nativeNX'
        self.assertEqual((nx/f'arc/enemy/{tag}.arc').read_bytes(), enemy)
        self.assertEqual((nx/f'enemy/{tag}/main.emc').read_bytes(), cmd)
        self.assertIn('gu_bindings::', (self.out/'plugins'/name/'target/assets/bindings.rs').read_text())

    def test_tarnished_inputs(self):
        folder = self.root/'tarnished/target/assets'
        folder.mkdir(parents=True)
        for name, attack in [('starscourge','CRY'), ('ruins','WAVE'), ('rivers','CORPSE_1')]:
            path = folder/f'{name}.rs'
            path.write_text('include!("../target/assets/rivers.rs");')
            with self.assertRaisesRegex(ValueError, 'generated timeline'):
                ports.convert_input(path,False)
            path.write_text(f'pub const {attack}_TIME: Timeline = Timeline {{}};')
            self.assertEqual(ports.convert_input(path,False),path.read_bytes())
        with self.assertRaisesRegex(ValueError, 'routes.bin'):
            ports.export(['tarnished'],self.out,plugins=self.root)
        self.assertFalse(self.out.exists())

    @unittest.skipUnless(os.environ.get('RELINK_FRONTIER_PACK'), 'requires a local 202612260750 Frontier pack')
    def test_frontier_pack(self):
        pack = Path(os.environ['RELINK_FRONTIER_PACK'])
        tools = os.environ.get('RELINK_MONSTER_TOOLS')
        ports.export(['all'], self.out, data_only=True, frontier_pack=pack, monster_bindings=Path(tools) if tools else None)
        dest = self.out/'converter'
        self.assertEqual(len(list(dest.iterdir())), 16)
        self.assertEqual(len(list(dest.rglob('*.gmd'))), 84)
        self.assertEqual(len(list(dest.rglob('*.emc'))), 4)
        self.assertFalse(list(dest.rglob('bindings.rs')))
        self.assertFalse((self.out/'runtime_mods').exists())
        if tools:
            rust = [p.read_text() for p in dest.glob('em*/native-only/resources.rs')]
            self.assertEqual(len(rust),4)
            self.assertEqual(sum(s.count('ResourceSlot::') for s in rust),86)
            self.assertEqual(sum(s.count('pub const SOUND_') for s in rust),6)
            self.assertTrue(all('gu_bindings::' in s and 'mhgu_sdk::' not in s for s in rust))
        self.assertEqual(sorted(p.stat().st_size for p in (dest/'tarnished/target/assets').glob('*_routes.bin')), [12,16,36])
        if tools:
            name = 'em111-voljang'
            partial = dest/name/'native-only/resources.rs'
            renamed = self.root/name/'target/assets/bindings.rs'
            renamed.parent.mkdir(parents=True)
            renamed.write_bytes(partial.read_bytes())
            with self.assertRaisesRegex(ValueError, 'incomplete Frontier'):
                ports.convert_input(renamed,False)
        self.assertEqual(len(list(dest.glob('*/native-only/motion-audit.json'))), 8)
        ms = ports.load(dest/'magnet-spike/native-only/motion-audit.json')
        self.assertEqual([ms[k] for k in ('states','steps','private_steps','private_clips','routes','motion_fx','sound_events')],
                         [165,244,240,136,130,947,1325])
        self.assertEqual([c['clip'] for c in ms['unused_handoffs']], [1441])
        gl = dest/'gunlance-extreme/target/assets'
        self.assertEqual([(gl/n).stat().st_size for n in ('shell_geometry.bin','shell_parameters.bin','reload_hinges.bin')],
                         [684,886,216])
        supported = [p.name for p in dest.iterdir() if p.name not in monsters.GENERATORS and p.name != 'tarnished']
        installed = self.root/'compiled'
        self.assertEqual(len(ports.export(supported, installed, frontier_pack=pack)), 6)
        mods = list((installed/'runtime_mods').iterdir())
        self.assertEqual(len(mods),11)
        for mod in mods:
            self.assertEqual(rmod_check.check_mod(mod)[0], [])
        self.assertFalse(list(self.root.rglob('*.nro')) or list(self.root.rglob('table')))

    def test_magnet_spike_assets(self):
        src = self.root/'battle'
        src.mkdir()
        name = 'magnet-spike'
        opts = dict(magnet_spike_assets=src)
        for names, extra in [(['tonfa'], {}), ([name], dict(plugins=self.root)), ([name], dict(data_only=True))]:
            with self.assertRaisesRegex(ValueError, '--magnet-spike-assets'):
                ports.export(names, self.out, **opts, **extra)
        data = SimpleNamespace(files={})
        populate(data)
        for file in ('magnet_spike.fmsa', 'frontier_ms_sound.flse'):
            (src/file).write_bytes(data.files[f'app:/nativeNX/relink/{name}/{file}'])
        program = bytearray((src/'magnet_spike.fmsa').read_bytes())
        for state in range(165):
            at, = struct.unpack_from('<I', program, 20+24*state)
            op, clip = {0: (2,2), 1: (3,413)}.get(state, (3,1000))
            struct.pack_into('<HH', program, at, op, clip)
        (src/'magnet_spike.fmsa').write_bytes(program)
        (src/'ignored.nro').write_bytes(b'not loaded')
        (src/'effects').mkdir()
        routes = b''.join(struct.pack('<HH',i,1) for i in range(47))
        (src/'effects/routes.bin').write_bytes(routes)
        (src/'effects/selectors.bin').write_bytes(bytes(6))
        (src/'effects/motion_fx.bin').write_bytes(struct.pack('<H16x', 1000))
        icon = art.sprite(64, bytes(64*64*4))
        (src/'icon.tex').write_bytes(icon)
        rows = []
        for model in ('wk400','wk451'):
            path = rf'weapon\frontier\magnet_spike\{model}'
            mrl = struct.pack('<4s5I12x64s', b'MRL\0',34,1,1,0,24, (path+'_spec').encode())
            rows.extend([(path+'_spec',fx.TEX,icon), (path,fx.MRL,mrl), (path,fx.MOD,b'MOD\0')])
        for group, count in [(0,85),(1,70),(2,25),(4,100)]:
            for root, size in [(r'weapon\frontier\magnet_spike\mot',count), (r'player\mot\frontier_ms',count+128)]:
                if group == 1 and size != count:
                    continue
                lmt = struct.pack('<4sHHI', b'LMT\0',67,size,8+4*size) + bytes(4*(size-1)) + struct.pack('<8xIi48x',64,-1)
                rows.append((rf'{root}\{group}',0x76820d81,lmt))
        rows.extend((rf'player\hit\frontier_ms\{row}',0x5653c1b0,b'HTS\0')
                    for row in ['shock', 'bind_finisher']+[f'melee_{i}' for i in range(1,9)])
        base = r'sound\se\pl\frontier_ms'
        rows += sound_banks(base, ('blade','common','weapon','trial','voice_m','voice_f'))
        rows.append((base+r'\feedback',0x358012e8,struct.pack('<4sIIHH',b'VIB\0',538313479,48,60000,3)+bytes(48)))
        for path, width in frontier_media.HUD['frontier_ms'].items():
            size = ((width+15)//16)*16*1024*4
            tex = struct.pack('<4s5I', b'TEX\0',0x200080a0,1024<<19|width<<6|1,0x10701,size,0) + bytes(size)
            rows.append(('GUI\\'+path.replace('/','\\'),fx.TEX,tex))
        rows += particles('frontier_ms',47)[0]
        full = arc(17, rows)
        (src/'magnet_spike.arc').write_bytes(full)
        for file, invalid in [('magnet_spike.arc',arc(17, rows[3:])), ('magnet_spike.arc',arc(17, rows[:-1])),
                              ('icon.tex',icon[:-1]), ('magnet_spike.fmsa',b'FMSA'), ('frontier_ms_sound.flse',bytes(2000)),
                              ('effects/selectors.bin',struct.pack('<HHH',0,0,47))]:
            saved = (src/file).read_bytes()
            (src/file).write_bytes(invalid)
            with self.assertRaises(ValueError):
                ports.export([name], self.out, **opts)
            self.assertFalse(self.out.exists())
            (src/file).write_bytes(saved)
        for offset, value, error in [(at+2,1441,'hunter motion'), (at+4,64,'hunter motion'),
                                     (20, 0,'non-contiguous'), (program.index(b'MSFX'),0,'MSFX'),
                                     (program.index(b'MSHT')+4,119,'shape bank'), (program.index(b'MSPR'),0,'parameters')]:
            bad = program.copy()
            struct.pack_into('<H', bad, offset, value)
            (src/'magnet_spike.fmsa').write_bytes(bad)
            with self.assertRaisesRegex(ValueError, error):
                ports.export([name], self.out, **opts)
            self.assertFalse(self.out.exists())
        (src/'magnet_spike.fmsa').write_bytes(program)
        no_parts = arc(17, [row for row in rows if row[0] != r'weapon\frontier\magnet_spike\mot\0'])
        with self.assertRaisesRegex(ValueError, 'weapon motion'):
            ports.motion_audit(no_parts, 'frontier_ms', timing.table_clocks(program, 'frontier_ms', program=True))
        self.assertEqual(ports.export([name], self.out, **opts), [])
        mod = self.out/'runtime_mods/gu-magnet-spike'
        audit = ports.load(self.out/'converter/magnet-spike/native-only/motion-audit.json')
        self.assertEqual((audit['steps'], audit['private_steps'], audit['private_clips']), (165,163,1))
        self.assertEqual([(cut['clip'],cut['frame']) for cut in audit['unused_handoffs']], [(1441,22)])
        nx = mod/'romfs/nativeNX'
        self.assertEqual(rmod_check.check_mod(mod)[0], [])
        self.assertEqual((nx/'arc/frontier/magnet_spike.arc').read_bytes(), full)
        self.assertEqual((nx/'GUI/frontier_magnet_spike/icon.tex').read_bytes(), icon)
        self.assertEqual((nx/'relink/magnet-spike/frontier_ms_routes.bin').read_bytes(), routes)
        self.assertEqual(len([f for f in nx.rglob('*') if f.is_file()]), 7)
        self.assertFalse((nx/'plugins').exists() or (nx/'table').exists())

    def test_loot(self):
        drop = dict(item=10, quantity=1, weight=100)
        pt = dict(count=1, items=[drop], high=[dict(drop,item=20)])
        banks = list(ports.gathering(dict(body=pt), set()))
        self.assertEqual([p[28] for p in banks], [10,10,20,10,10])
        for row in (dict(drop,weight=0), dict(drop,quantity=100), dict(drop,item=3000)):
            with self.assertRaises(ValueError):
                list(ports.gathering(dict(body=dict(count=2,items=[row])), set()))
            with self.assertRaises(ValueError):
                ports.reward_table([row], set())
        for condition in (10, 'capture', 13):
            groups = [dict(condition=c, entries=[drop]) for c in ('capture',condition)]
            with self.assertRaises(ValueError):
                ports.reward_manifest(json.dumps([dict(species=dict(base=50), rank=1, groups=groups)]), {50}, set())

    def test_source_quests(self):
        path = self.root/'quest01.arc'
        rows = [(fr'quest\m{n}', quest.EXT, mission(n, kinds, star)) for n,kinds,star in (
            (10709,(24,83),7), (10721,(24,83),7), (11030,(110,111),10))]
        international = [('loc\\'+k, t, b) for k,t,b in rows]
        name = 'em090-dalamadur'
        batch, files = ports.registration(name, arc(19, international))
        path.write_bytes(arc(19, rows))
        ports.export([name], self.out, data_only=True, mh4u_quests=path)
        for rel, data in files.items():
            self.assertEqual((self.out/'converter'/name/rel).read_bytes(), data)
        with self.assertRaisesRegex(ValueError, 'duplicate'):
            ports.registration(name, arc(19, rows + international))
        self.assertEqual(len([k for k in files if k.endswith('.rem')]), 6)
        for q in batch['quests']:
            number = q['quest_id']
            self.assertEqual(q.keys() & ports.QUEST_ASSETS, set())
            self.assertEqual(files[f'quest/{number}/supp_{number}.sup'][8:12], struct.pack('<HBB',354,2,0))
            self.assertEqual(files[f'quest/{number}/rem_8{number%100000:05d}.rem'][24:28], struct.pack('<HBB',355,2,100))
        with self.assertRaises(ValueError):
            ports.registration(name, arc(17, []))

    def test_mh4g_cci(self):
        # Only the plain data/core_common.arc path and the verified sheet format.
        name = 'em057_01-stygian-zinogre'
        label = r'lyt\common\texture\cmn_micon_BM_MQ_NOMIP'
        tex = struct.pack('<4s4I', b'TEX\0', 0x200000a5, 0x10008001, 0x10101, 0) + b'\x3f\x12'*(512*512)
        payload = arc(19, [(label, 0x241f5deb, tex)])
        raw = bytearray(8192)
        raw[256:260] = b'NCSD'
        struct.pack_into('<2I', raw, 0x120, 1, 15)
        raw[768:772] = b'NCCH'
        raw[512+0x18f] = 4
        struct.pack_into('<2I', raw, 512+0x1b0, 1, 14)
        struct.pack_into('<4sII64xI', raw, 1024, b'IVFC', 0x10000, 16, 9)
        struct.pack_into('<10I', raw, 1536, 40, 0, 0, 40, 56, 0, 0, 96, 64, 160)
        struct.pack_into('<I', raw, 1536+48, 24)
        struct.pack_into('<6I8s', raw, 1536+64, 0, 0xffffffff, 0xffffffff, 0, 0, 8, 'data'.encode('utf-16le'))
        struct.pack_into('<2I2Q2I30s', raw, 1536+96, 24, 0xffffffff, 0, len(payload), 0, 30,
                         'core_common.arc'.encode('utf-16le'))
        raw[1696:1696+len(payload)] = payload
        image = self.root/'game.cci'
        image.write_bytes(raw)
        ports.export([name], self.out, data_only=True, mh4u_dat=image)
        result = next(self.out.rglob('em057_01.tex')).read_bytes()
        self.assertEqual(result[24:], bytes([17,34,51,255])*16384)
        raw[512+0x18f] = 0
        image.write_bytes(raw)
        with self.assertRaisesRegex(ValueError, 'plain'):
            ports.read_data(image, 'core_common.arc')
        with self.assertRaisesRegex(ValueError, 'invalid Frontier PAC'):
            art.png(struct.pack('<3I', 1, 12, 40), 0, (128,128))

    def test_mh4g_tools(self):
        gu = self.root/'nativeNX'
        gu.mkdir()
        opts = dict(mh4u_dat=self.root, gu_native=gu, mh4u_tools=self.root)
        for wrong in (dict(data_only=True), dict(plugins=self.root), dict(gu_native=None)):
            with self.assertRaisesRegex(ValueError, '--mh4u-tools'):
                ports.export(['mh4u-maps'], self.out, **(opts | wrong))
        with self.assertRaisesRegex(ValueError, 'mh4u-stage-port'):
            ports.export(['mh4u-maps'], self.out, **opts)
        with self.assertRaisesRegex(ValueError, 'invalid MH4G path'):
            mh4u_data._read(self.root, 'data/../other.arc')
        for tag in ('m08', 'm08a00', 'm08a01'):
            quest.emit(self.root, f'data/{tag}.arc', tag.encode())
        for area in (0, 1):
            quest.emit(self.root, f'sound/bgm/str_map/m08/wav/m08_a0{area}d.mca', b'wave')
        with patch.object(ports, 'tool', return_value=self.root/'stage'), patch.object(ports.subprocess, 'run') as run:
            def convert(args, cwd, check):
                self.assertTrue(check)
                self.assertEqual(args[-2:], ['--map-id', '60'])
                self.assertEqual((cwd/'dat/eng/data/m08a01_map.arc').read_bytes(), b'm08a01')
                self.assertEqual((cwd/'dat/loc/data/m08a00.arc').read_bytes(), b'm08a00')
                self.assertEqual((cwd/'dat/sound/bgm/str_map/m08/wav/m08_a01d.mca').read_bytes(), b'wave')
                # A zero exit status with incomplete output must not publish a mod.
                quest.emit(cwd/'nativeNX', 'arc/stage/m60d/m60d.arc', b'stage')
            run.side_effect = convert
            with self.assertRaisesRegex(ValueError, 'output'):
                ports.export(['mh4u-maps'], self.out, **opts)
        self.assertFalse(self.out.exists())
        self.assertFalse(list(gu.iterdir()))

    def test_mh4g_actor_outputs(self):
        profile = {'actors': {'body': {'tag': 'em096_00'}}}
        files = {f'enemy/hagi/hagi_s{i}_em096_00.psb': bytes([i]) for i in range(5)}
        rows = [(k[:-4].replace('/', '\\'), 0x33A84E14, data) for k, data in files.items()]
        cmd = b'EMC\0test'
        rows.append((r'enemy\cmd_tbl\em096_00_cmdtbl', 0x3AABBA02, cmd))
        quest.emit(self.root, 'enemy/em096_00/main.emc', cmd)
        quest.emit(self.root, 'arc/enemy/em096_00.arc', arc(17, rows))
        self.assertIn('enemy/em096_00/main.emc', list(mh4u_data._outputs(profile, self.root, files)))
        files['enemy/hagi/hagi_s4_em096_00.psb'] = b'wrong'
        with self.assertRaisesRegex(ValueError, 'carving'):
            list(mh4u_data._outputs(profile, self.root, files))

    def test_frontier_hunter_only(self):
        name = 'gunlance-extreme'
        options = dict(frontier_dat=self.root, frontier_motions=self.root)
        with self.assertRaisesRegex(ValueError, '--data-only'):
            ports.export([name], self.out, **options)
        lmt = bytearray(struct.pack('<4sHHI', b'LMT\0', 67, 1, 12) + bytes(64+72+16))
        struct.pack_into('<Ii', lmt, 20, 10, -1)
        struct.pack_into('<I', lmt, 12+52, 76)
        struct.pack_into('<H', lmt, 76, 3)
        struct.pack_into('<2I', lmt, 76+64, 2, 148)
        struct.pack_into('<4I', lmt, 148, 1, 9, 0, 1)
        for bad in [(1,9,1,1), (1,8,0,1), (2,9,0,1), (1,0,0,1)]:
            with self.assertRaises(ValueError):
                list(timing.equipment(lmt[:-16]+struct.pack('<4I', *bad), [12], '0'))
        part = dict(group=4,slot=41,frames=31,loop=-1)
        parts = dict(source='w13w.mot', tracks=11, clips=[part])
        self.assertEqual(timing.part_clocks(parts), {(4,41):31})
        for bad in ([part,part], [dict(part,slot=100)], [dict(part,loop=31)]):
            with self.assertRaisesRegex(ValueError, 'w13w'):
                timing.part_clocks(dict(parts, clips=bad))
        rows = [(rf'player\mot\frontier_gl\{key}', 0x76820D81, lmt) for key in (0, 2, 4, 'reload')]
        with patch.object(ports, 'tool', return_value=self.root/'converter'), patch.object(ports.subprocess, 'check_output') as convert:
            for invalid in (rows[:-1], rows + rows[:1], rows[:-1]+[(*rows[-1][:2], lmt[:8]+bytes(68))]):
                convert.return_value = arc(17, invalid)
                with self.assertRaisesRegex(ValueError, 'hunter motion'):
                    ports.export([name], self.out, data_only=True, **options)
                self.assertFalse(self.out.exists())
            convert.return_value = arc(17, rows)
            ports.export([name], self.out, data_only=True, **options)
        self.assertEqual((self.out/'converter'/name/'motions.arc').read_bytes(), arc(17, rows))
        clips = ports.load(self.out/'converter'/name/'native-only/equipment.json')
        self.assertEqual([c['group'] for c in clips], ['0','2','4','reload'])
        self.assertEqual([c.get('clip') for c in clips], [1000,1200,1400,None])
        self.assertEqual(clips[0]['equipment'], [dict(frame=0, duration=9, sockets=[3])])
        self.assertFalse((self.out/'runtime_mods').exists())

    def test_frontier_controllers(self):
        # Cross-check the pinned source readers against the corresponding in-tree Rust ports.
        src = ROOT/'runtime/gu/src/ports'
        ms = src/'magnet_spike'
        read = lambda p: p.read_text(encoding='utf-8')
        rows = timing._magnet(read(ms/'native_media/rows.rs'))
        self.assertEqual(len(rows), 91)
        scene = timing._shock(read(ms/'shock.rs'), read(ms/'fx.rs'))
        self.assertEqual([e['frame'] for e in scene if 'pulse' in e], [6,10,14,20])
        self.assertEqual([e['request'] for e in scene], [15]*10 + [16]*6)
        (self.root/'controller.json').write_text(json.dumps(dict(controller=rows, scene=scene)))
        selectors = {(b, i): 1 for b in [4037,4038] for i in range(100)}
        result = timing.triggers('frontier_ms', self.root, 76, selectors)
        self.assertEqual([e['frame'] for e in result['scene'] if e['request']=='AdvancingImpact'], [0,6,12])
        self.assertTrue(all(e['shared_cursor'] for e in result['controller'] if e['clip'] == 1414))
        self.assertEqual([(e['frame'],e['request']) for e in result['controller'] if e['kind']=='rear_impact'],
                         [(56,16),(56,15)])
        self.assertEqual([(e['audience'],e['frame'],e['arm_events']) for e in result['gates']
                          if e['kind']=='bind_finisher'], [('Local',184,[43]),('Peer',164,[44,43])])
        self.assertEqual([e['row'] for e in result['scene'] if 'pulse' in e], [12]*4)
        body = {clip:dict(frames=n) for clip,n in [(1069,29),(1079,29),(1414,11),(1415,11),(1472,89),(1460,89)]}
        checked = timing.triggers('frontier_ms', self.root, 76, selectors)
        checked['actions'] = [dict(state=61, steps=[dict(clip=1069), dict(clip=1472, start=34)]),
                              dict(state=62, steps=[dict(clip=1414), dict(clip=1472, start=11)])]
        timing.resolve_clocks(checked, 'frontier_ms', body, {(4,41):23})
        self.assertEqual([e['continuation']['state'] for e in checked['controller'] if 'continuation' in e], [61,61])
        self.assertFalse(next(e for e in checked['handoffs'] if e['clip']==1441)['missing_weapon_clip'])
        with self.assertRaisesRegex(ValueError, 'outside weapon motion'):
            timing.resolve_clocks(checked, 'frontier_ms', body, {(4,41):22})
        timing.resolve_clocks(result, 'frontier_ms', body, {(4,40):53})
        cuts = {r['clip']:r for r in result['handoffs']}
        self.assertTrue(cuts[1441]['missing_weapon_clip'])
        self.assertEqual((cuts[1441]['from_joint'], cuts[1441]['to_joint'], cuts[1441]['requires']), (2,8,'blend <= 0'))
        self.assertEqual(cuts[1440]['weapon_frames'], 53)
        events = result['controller']
        continued = [e['continuation'] for e in events if 'continuation' in e]
        self.assertEqual(len(continued), 10)
        for state, target, entry, frames in [(61,1472,34,[34,34]),(62,1472,10,[24,30,30]),
                                             (71,1460,34,[34,34]),(72,1460,10,[24,30,30])]:
            branch = [e for e in continued if e['state']==state]
            self.assertEqual([e['first_unblended_frame'] for e in branch], frames)
            self.assertEqual([e['cursor'] for e in branch], list(range(5-len(frames),5)))
            rows = [events[e['controller_index']] for e in branch]
            self.assertTrue(all(e['clip']==target and e['entry']==entry for e in branch))
            self.assertEqual([r['selector'] for r in rows[-2:]], [1,2])
            self.assertEqual(rows[-1]['offset'], [60,0,60] if target==1472 else [0,0,150])
        events[continued[0]['controller_index']]['selector'] = 2
        with self.assertRaisesRegex(ValueError, 'cursor'):
            timing.resolve_clocks(result, 'frontier_ms', body)
        source = read(src/'switch_axe_extreme/fx/timeline.rs')
        axe = timing._axe(source)
        self.assertEqual(len(axe), 179)
        self.assertTrue(any(e.get('states') == [90,92] for e in axe))
        with self.assertRaisesRegex(ValueError, 'guard'):
            timing._axe(source.replace('&& monster_guard', '&& missing_guard'))
        (self.root/'controller.json').write_text(json.dumps(dict(controller=axe, scene=[])))
        selectors = {(b,i): b-4000 for b in range(4000,4040) for i in range(100)}
        result = timing.triggers('frontier_sa', self.root, 216, selectors)
        rows = result['controller']
        timing.resolve_clocks(result, 'frontier_sa', {1498:dict(frames=80,loop=-1)})
        self.assertNotIn('unreachable', result)
        timing.resolve_clocks(result, 'frontier_sa', {1498:dict(frames=33,loop=-1)})
        self.assertEqual([(e['clip'],e['frame']) for e in result['unreachable']], [(1498,54)])
        for clip in (1065,1490,1498):
            self.assertEqual([e['frame'] for e in rows if e['kind']=='charged_swing' and e['clip']==clip],
                             [24] if clip==1498 else [24,54])
        lead = [e for e in rows if e['clip']==1068 and e['kind']=='charged_swing']
        self.assertEqual([(e['frame'],e['routes']) for e in lead], [(24,[16,17,18,19])])
        self.assertEqual([e['scene_tick_period'] for e in rows if e['kind']=='discharge_glow'], [5,4,4])
        tf = timing.triggers('frontier_tf', self.root, 84, {})
        self.assertEqual([(e['every'],e['route']) for e in tf['scene'] if e['request']=='Dance'], [(8,62),(8,63),(6,64)])
        rows = tf['controller']
        self.assertEqual([(e['frame'],e['cycle']) for e in rows if e['clip']==1409], [(40,0),(100,0),(60,1)])
        self.assertEqual([e['route'] for e in rows if e['kind']=='pierce'], [59,59])
        for full in [False, True]:
            rows = timing.triggers('frontier_gl', self.root, 74, {}, full)['controller']
            self.assertEqual(any(e['kind']=='guard_flash' for e in rows), not full)

    def test_frontier_handoffs_and_observations(self):
        cuts = list(timing._handoffs('frontier_ms'))
        ms = 'frontier_ms'
        actions = [dict(steps=[dict(op=3, clip=1440)])]
        for bank, program, clips, parts in [(ms, [], {1440}, {(4,40)}), (ms, actions, {1440}, None),
                (ms, actions, {1440,1441}, {(4,40)}), (ms, actions, {1440}, {(4,41)}),
                ('frontier_sa', actions, {1440}, {(4,40)}), (ms, actions, {1000}, {(4,40)})]:
            self.assertFalse(timing.unused_handoffs(bank, program, clips, parts))
        actions[0]['steps'].append(dict(op=3, clip=1441))
        self.assertFalse(timing.unused_handoffs(ms, actions, {1440}, {(4,40)}))
        sampled = [e for e in cuts if 'hold_sample' in e]
        self.assertEqual((len(sampled), len({e['clip'] for e in sampled})), (24,22))
        self.assertEqual([(e['frame'],e['from_joint'],e['to_joint'],e['hold_sample'])
                          for e in sampled if e['clip']==1043], [(11,8,12,10),(140,12,8,139)])
        self.assertEqual([(e['clip'],e['frame']) for e in cuts if 'hold_sample' not in e],
                         [(1441,22),(1018,21),(1018,340)])
        tf = timing.triggers('frontier_tf', self.root, 84, {})
        self.assertEqual([(e['hand'],e['frame'],e['on_back']) for e in tf['handoffs'] if e['clip']==1210],
                         [('primary',12,False),('offhand',20,False),('primary',332,True),('offhand',340,True)])
        sns = timing.triggers('frontier_sns', self.root, 23, {})['observations']
        self.assertEqual([(e['part'],e['frame'],e['duration']) for e in sns if e.get('clip')==1437],
                         [('shield',4,14),('blade',28,6)])
        gl = timing.triggers('frontier_gl', self.root, 74, {})['observations']
        self.assertEqual([(e['frame'],e['end_exclusive'],e['target']) for e in gl if e.get('clock')=='press'],
                         [(36,80,9),(36,80,14)])
        ls = timing.triggers('frontier_ls', self.root, 83, {})
        self.assertEqual([e['frame'] for e in ls['controller'] if e['states']==[81]], list(range(36,61,2)))
        self.assertEqual([e['frame'] for e in ls['gates'] if e['kind'].startswith('sweep_')], [26,46])

    def test_frontier_clocks(self):
        data = bytearray(8192)
        data[:4] = b'mhf\x1a'
        struct.pack_into('<3I', data, 0x614, 0x700,0x800,0x900)
        struct.pack_into('<2I', data, 0x700, 74,0xa00)
        struct.pack_into('<6I', data, 0xa00, 1,0x1200,1,0x1220,1,0x1260)
        struct.pack_into('<6H', data, 0x1200, 4,1469,0,4,70,1)
        struct.pack_into('<3H', data, 0x1220, 8,2,3)
        for i, at in enumerate((6,14,24,32)):
            struct.pack_into('<HBbHH', data, 0x1220+at, 0,0,-1,40+i,1)
        struct.pack_into('<H', data, 0x1236, 13)
        struct.pack_into('<HBb4H', data, 0x1260, 1,0,-2,62,1,5,7)
        for entry, pos in [(0x808,0x1340), (0x908,0x1300)]:
            struct.pack_into('<II', data, entry, 1,pos)
            struct.pack_into('<HHI', data, pos, 1469,1,pos+32)
        struct.pack_into('<4H2B3h', data, 0x1360, 50,6,4022,15,0,0,0,-6,0)
        struct.pack_into('<11H', data, 0x1320, 55,6,0,15,4,16,4,0,0,0,0)
        parsed = timing.table_clocks(data, 'frontier_gs')
        action, = parsed['actions']
        self.assertEqual(action['steps'][0]['until'], 70)
        branch, = action['branches']
        self.assertEqual(branch['target'], 13)
        for i, k in enumerate(('accept','close','execute','expire')):
            self.assertEqual(branch[k], (0,0,-1,40+i,1))
        self.assertEqual(action['events'][0]['gate'], (1,0,-2,62,1))
        self.assertEqual(parsed['source_fx'][0]['offset'], (0,-6,0))
        self.assertEqual(parsed['sound'][0]['choices'][:2], [(15,4),(16,4)])
        for at, value in [(0x614,0), (0x618,0), (0x61c,0), (0x700,73), (0xa00,65537), (0x1304,8180), (0x1344,0)]:
            bad = data.copy()
            struct.pack_into('<I', bad, at, value)
            with self.assertRaises(ValueError):
                timing.table_clocks(bad, 'frontier_gs')

    def test_frontier_effects(self):
        name, bank = 'dual-blades-extreme', 'frontier_db'
        opts = dict(data_only=True, frontier_dat=self.root, frontier_effects=self.root, gu_native=self.root)
        for wrong in (dict(data_only=False), dict(gu_native=None), dict(frontier_dat=None)):
            with self.assertRaisesRegex(ValueError, '--frontier-effects'):
                ports.export([name], self.out, **dict(opts, **wrong))
        entries, pel = particles(bank, 1)
        prefix = 'effect\\'+bank+'\\'
        for invalid in [entries[1:], entries[:2]+entries[3:], [('../t',fx.TEX,b'TEX\0')]+entries[1:],
                        entries[:-1]+[(prefix+'particles',fx.PEL,pel+b'x')]+entries[-1:]]:
            with self.assertRaises(ValueError):
                fx.geometry(arc(17,invalid), bank, 1)
        def convert(cmd, check):
            dest = cmd[-1]
            dest.mkdir()
            (dest/'geometry.arc').write_bytes(arc(17, entries))
            (dest/'routes.bin').write_bytes(struct.pack('<HH', *route))
            (dest/'bindings.tsv').write_bytes(b'mesh\tmaterial\ttexture_slot\tatlas\n0\t0\t0\t0\n')
        with patch.object(ports, 'tool', return_value='convert'), patch.object(ports.subprocess, 'run', side_effect=convert):
            for route in [(1,1),(0,0),(0,2)]:
                with self.assertRaises(ValueError):
                    ports.export([name], self.out, **opts)
                self.assertFalse(self.out.exists())
            route = (0,1)
            ports.export([name], self.out, **opts)
            program = bytearray(16+89*24) + b'HZ\x64\0'
            struct.pack_into('<4sHH4I', program, 0, b'FDBA',3,89,0,len(program),1,len(program))
            program += struct.pack('<6H', 4,1450,0,4,50,1)
            quest.emit(self.root, name+'/target/assets/dual_blades.fdba', program)
            target = self.root/'from-program'
            (self.root/'mhfdat.bin').write_bytes(b'ecd\x1a' + bytes(16))
            ports.export([name], target, plugins=self.root, **opts)
            timeline = ports.load(target/'converter'/name/'native-only/effects/triggers.json')
            self.assertEqual(timeline['action_source'], 'dual_blades.fdba')
            self.assertEqual(timeline['actions'][0]['steps'][0]['clip'], 1450)
        dest = self.out/'converter'/name
        summary = ports.load(dest/'profile.json')['effects']
        self.assertFalse(summary['motion_table'])
        self.assertEqual((summary['layers'], summary['observations']), (1,25))
        self.assertIsNone(summary['outside_clip'])
        self.assertIsNone(summary['missing_clips'])
        timeline = ports.load(dest/'native-only/effects/triggers.json')
        self.assertNotIn('actions', timeline)
        self.assertEqual([(e['frame'],e['hand_slot']) for e in timeline['observations'] if e.get('kind')=='aerial_contact'],
                         [(24,0),(30,1),(38,0),(46,1),(54,0)])
        self.assertFalse((dest/'native-only/effects/motion_fx.bin').exists())
        self.assertFalse((self.out/'runtime_mods').exists())

    def test_monster_controllers(self):
        src = ROOT/'runtime/gu/src/ports'
        controllers = {source: monster_timing.controller(source, src/name.replace('-', '_'))
                       for name, source in monster_timing.CONTROLLERS.items()}
        def marks(source, clip):
            return [e for e in controllers[source]['markers'] if e['clip']==clip]
        self.assertEqual([e['marker'] for e in marks('em130',123) if e['frame']==206], [36,37])
        sequence = next(e for e in controllers['em130']['sequences'] if e['slot']==209)
        self.assertEqual(sequence['steps'][0], dict(clip=51,until=90))
        self.assertEqual([e['channel'] for e in marks('em146_b',150)], ['primary','secondary'])
        self.assertEqual(len([e for e in marks('em146_b',195) if e.get('attack')=='ATTACK_STEP_BURST']), 11)
        self.assertTrue(marks('em146_b',195)[-1]['excluded_on_opening'])
        self.assertEqual([e['plus_cue'] for e in marks('em146_b',130) if 'plus_cue' in e], [3])
        for clip in range(145,155):
            self.assertEqual([e['frame'] for e in marks('em095_c',clip)], [96,106])
        fan = marks('em095_c',166)
        self.assertEqual((len(fan),fan[4]['frame'],fan[-1]['frame']), (39,296,398))
        self.assertEqual([e['period'] for e in marks('em158',134) if e['frame']==40], [10,12])
        self.assertEqual([e['frame'] for e in marks('em158',135) if '% 4' in e['guard']], list(range(82,111,4)))
        self.assertEqual([e['attacks'] for e in marks('em158',135) if e['frame']==60], [[16,77]])

    def test_monster_pacs(self):
        name = 'em007_11-varusaburosu'
        options = dict(data_only=True, frontier_dat=self.root, frontier_monsters=self.root)
        for wrong in (dict(data_only=False), dict(frontier_dat=None)):
            with self.assertRaisesRegex(ValueError, '--frontier-monsters'):
                ports.export([name], self.out, **(options | wrong))
        with self.assertRaisesRegex(ValueError, '--frontier-monsters'):
            ports.export(['tonfa'], self.out, **options)
        # Synthetic LMT with one null slot, one 30-frame clip, one static track.
        lmt = bytearray(448)
        struct.pack_into('<4sHHII', lmt, 0, b'LMT\0', 67, 2, 0, 16)
        struct.pack_into('<IIIi3f', lmt, 16, 80, 1, 30, -1, 1.,2.,3.)
        struct.pack_into('<I', lmt, 68, 116)
        struct.pack_into('<4BfII', lmt, 80, 1, 1, 0, 0, 1, 0, 0)
        for i in range(4):
            struct.pack_into('<2I', lmt, 116+72*i+64, 1, 404+8*i)
            struct.pack_into('<2I', lmt, 404+8*i, 0, 30)
        table = struct.pack('<4H2h2I', 0,2,3,0,1001,1003,0,2)
        table += b''.join(struct.pack('<3fh5H8s', 0,1,2,m,f,10,2,5,1,bytes(8))
                          for m,f in [(1001,29),(1001,30),(1002,0)])
        self.assertEqual(next(monsters.motion_fx(struct.pack('<4H2hI',0,1,1,0,-2,-1,0) +
                          struct.pack('<3fh5H8s',0,0,0,-2,0,10,1,2,0,bytes(8)), {}, {10:0}))['status'], 'special_motion')
        meta = dict(joints=[dict(id=10)], roots=[0], carrier=None, clips=[dict(clip=1,frames=30,active=[0],idle=[1],secondary=[])],
                    tables=[len(table)],unbound=[dict(clip=3,channel=2,tracks=1,axes=[])])
        header = json.dumps(meta).encode()+b'\n'
        raw = header+table+lmt
        params = bytearray(4096)
        params[:4] = b'mhf\x1a'
        struct.pack_into('<I', params, 0x8fc, 2400)
        struct.pack_into('<I', params, 2400+4*130, 3000)
        struct.pack_into('<II', params, 3008, 3040, 2)
        for ch in (0,1):
            struct.pack_into('<HHBB6shBB', params, 3040+16*ch, 5, 17, 10, ch, bytes(6), -5, 1, 0)
        t,_ = monsters.unpack(raw, 'em130', params)
        self.assertEqual([e['status'] for e in t['sound']], ['in_range','inactive'])
        self.assertEqual([e['status'] for e in t['effects']], ['in_range','outside_clip','missing_clip'])
        with self.assertRaisesRegex(ValueError, 'alternate'):
            monsters.unpack(raw, 'em095_c', params)
        for broken in (raw[:-1],header+table+lmt[:24]+bytes(4)+lmt[28:],header+table[:12]+bytes(8)+table[20:]+lmt):
            with self.assertRaises(ValueError):
                monsters.unpack(broken, 'em130')
        ctl = dict(source='em130', markers=[dict(clip=3, frame=2)], sequences=[dict(slot=160)])
        (self.root/'frontier-monsters.json').write_text(json.dumps(dict(em130=ctl)))
        for file in ('mhfdat.bin','emmodel/em130.pac','emmodel-hd/em130-hd.pac'):
            quest.emit(self.root, file, b'ecd\x1a'+bytes(20))
        for file in ('emmodel/em007.pac','emmodel-hd/em007-hd.pac','emmodel-hd/em041.pac'):
            quest.emit(self.root, file, bytes(20))
        with patch.object(ports, 'convert_art'), patch.object(ports,'tool',return_value=self.root/'frontier-monsters'), \
                patch.object(ports.subprocess,'check_output') as convert:
            convert.return_value = raw[:-1]
            with self.assertRaises(ValueError):
                ports.export([name], self.out, **options)
            self.assertFalse(self.out.exists())
            convert.reset_mock()
            convert.return_value = raw
            ports.export([name], self.out, **options)
            self.assertEqual([c.args[0][1].name for c in convert.call_args_list], ['em007.pac','em041.pac'])
        dest = self.out/'converter'
        index = ports.load(dest/'frontier-monsters/index.json')
        self.assertEqual(index['tables']['mhfdat.bin'], 'ecd')
        self.assertEqual(set(index['banks']), {'em007','em041'})
        self.assertEqual((dest/'frontier-monsters/em007/fz_pose.lmt').read_bytes(), lmt)
        self.assertEqual(ports.load(dest/name/'profile.json')['motion']['status'], 'ecd')
        self.assertEqual(ports.load(dest/name/'native-only/controller.json'), ctl)
        self.assertFalse((self.out/'runtime_mods').exists())

    def test_frontier_native_cues(self):
        directory = struct.pack('<HH',2000,1) + struct.pack('<HH',2012,0)*499
        event = struct.pack('<HBBBB6x',32,2,1,12,8)
        data = directory + event
        result = frontier_media._native(data, {'iron': [12]})
        self.assertEqual(result, {'file':'native-only/cues.bin', 'events':1, 'unmapped':[]})
        self.assertEqual(frontier_media._native(data, {'iron': []})['unmapped'],
                         [dict(clip=1000,frame=32,bank='iron',cue=12)])
        for bad in (data[:-1], data+b'x', bytes(4)+data[4:], directory+event[:5]+bytes(7)):
            with self.assertRaises(ValueError):
                frontier_media._native(bad, {'iron': [12]})

    def test_frontier_media(self):
        dat = self.root/'dat'
        dat.mkdir()
        name = 'switch-axe-extreme'
        opts = dict(frontier_dat=self.root, frontier_media=self.root)
        for names, options in [([name], opts), (['mh4u-maps'], dict(opts, data_only=True)),
                               ([name], dict(frontier_media=self.root, data_only=True))]:
            with self.assertRaisesRegex(ValueError, '--frontier-media'):
                ports.export(names, self.out, **options)
        base = r'sound\se\pl\frontier_sa'
        rows = sound_banks(base, ('blade','common','weapon'))
        size = 3072*1024*4
        tex = struct.pack('<4s5I', b'TEX\0',0x200080a0,1024<<19|3072<<6|1,0x10701,size,0) + b'\xff'*size
        hud = (r'GUI\frontier_sa\gauge',0x241f5deb,tex)
        pad = (base+r'\feedback',0x358012e8,struct.pack('<4sIIHH',b'VIB\0',538313479,48,60000,3)+bytes(48))
        with patch.object(ports, 'tool', return_value=self.root/'converter'), patch.object(ports.subprocess, 'check_output') as convert:
            wrong_note = bytearray(rows[1][2])
            wrong_note[52+2] = 2
            for invalid in (rows[:1]+[(*rows[1][:2],wrong_note)]+rows[2:], rows[:-1], rows+rows[:1], [(*rows[0][:2],rows[-3][2])]+rows[1:],
                            [(base+r'\..\w00',*rows[2][1:])]+rows,
                            rows+[(r'GUI\frontier_sa\other',0x241f5deb,b'TEX\0')]):
                convert.return_value = arc(17, invalid+[pad,hud])
                with self.assertRaises(ValueError):
                    ports.export([name], self.out, data_only=True, **opts)
                self.assertFalse(self.out.exists())
            convert.return_value = arc(17, rows+[pad,hud])
            ports.export([name], self.out, data_only=True, **opts)
            convert.assert_called_with([self.root/'converter', dat, name])
        out = self.out/'converter'/name
        self.assertEqual(len(list(out.rglob('*.srqr'))),3)
        self.assertEqual((out/'romfs/nativeNX/GUI/frontier_sa/gauge.tex').read_bytes(),tex)
        self.assertFalse((self.out/'runtime_mods').exists())
        self.assertFalse((out/'native-only').exists())
        self.assertEqual(ports.load(out/'profile.json')['media']['waves'],3)

    def test_icon_rounding(self):
        # At (4, 3) the red channel is 153.5 in exact arithmetic, just below it in f32.
        sheet = bytearray(512*512*2)
        struct.pack_into('<4H', sheet, 0, 0x100a, 0x6005, 0xc00e, 0xb00f)
        off = 24 + 64 + 32 + 16
        self.assertEqual(art.mh4u_icon(sheet, 0, 0)[off:off+4], bytes((153, 0, 0, 176)))

    def test_frontier_dat(self):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest('optional Pillow required for Frontier DAT import')
        import io
        def pac(file, index, image):
            raw = io.BytesIO()
            image.save(raw, format='PNG')
            png = raw.getvalue()
            (self.root/file).write_bytes(struct.pack('<I', index+1) + bytes(8*index) +
                                         struct.pack('<II', 12+8*index, len(png)) + png)
        icon = Image.new('RGBA', (128,128), (19,42,61,14))
        icon.putpixel((16,8), (1,2,3,4))
        pac('micon128.bin', 3, icon)
        header = bytearray(2048)
        header[:4] = b'mhf\x1a'
        struct.pack_into('<I', header, 0x51c, 1400)
        struct.pack_into('<H', header, 1400+130*2, 3)
        (self.root/'mhfdat.bin').write_bytes(header)
        pac('mhf.bin', 54, Image.new('RGBA', (512,1024), (1,2,3,4)))
        grid = Image.new('RGBA', (256,256))
        grid.putpixel((127,170), (88,90,90,255))
        grid.putpixel((10,11), (0,200,0,255))
        pac('map.txb', 58, grid)
        names = ['em007_11-varusaburosu', 'frontier-maps', 'tonfa']
        ports.export(names, self.out, data_only=True, frontier_dat=self.root)
        mapped = next(self.out.rglob('em007_11.tex')).read_bytes()
        self.assertEqual(struct.unpack_from('<4s5I', mapped), (b'TEX\0',0x200080a0,0x4002001,0x10701,65536,0))
        self.assertEqual(mapped[24+17*512:28+17*512], bytes([1,2,3,4]))
        self.assertEqual(next(self.out.rglob('icon.tex')).stat().st_size, 16408)
        profile = ports.load(self.out/'converter/frontier-maps/profile.json')
        self.assertEqual(profile['source_bounds_px'], [[127,170,128,171],[10,11,11,12]])
        info = ports.load(self.out/'converter'/names[0]/'profile.json')
        entry = next(iter(info['actors'].values()))['icon_texture']
        self.assertEqual((entry['source'], entry['member']), ('mhfdat.bin', 3))
        (self.root/'mhfdat.bin').unlink()
        with patch.object(art.hashlib, 'sha256') as digest:
            digest.return_value.hexdigest.return_value = 'ee1362fdb39a469656e0f0030cba894f2532b2844ed9a89150beb59003dde93d'
            for key, species, member in [(names[0],130,115), ('em110-supremacy-doragyurosu',95,82)]:
                pac('micon128.bin', member, icon)
                entry = dict(code=10000+species)
                self.assertEqual(art.frontier_icon(self.root, ports.PORTS[key], entry, True), mapped)
                self.assertEqual((entry['source'],entry['member']), ('pc-atlas',member))
        with self.assertRaisesRegex(ValueError, 'mhfdat.bin'):
            ports.export(names, self.root/'missing', frontier_dat=self.root)
        self.assertFalse((self.root/'missing').exists())

    def test_gu_templates(self):
        folder = self.root/'nativeNX/loc/arc/quest'
        folder.mkdir(parents=True)
        (folder/'q0041016.arc').write_bytes(arc(17, [('ex', quest.EXT, bytes(384))]))
        name = 'em111-voljang'
        for source in ports.DIFFICULTY:
            ext = bytearray(384)
            struct.pack_into('<fI4xI', ext, 0, 203.0, 1, source)
            ext[20], ext[32], ext[100], ext[214] = 16, 72, 72, 61
            struct.pack_into('<BBHH', ext, 40, 0, 8, 72, 2)
            struct.pack_into('<7I', ext, 57, 11100, 1200, 1110, 0, 120, 560, 60)
            for i, lang in enumerate(ports.PORTS[name]['titles']):
                struct.pack_into('<16s', ext, 224+i*16, f'{source:07d}_{lang}'.encode())
            links = bytearray(268)
            names = ['b_m16em072_00','first','second','third']
            for index, label in zip((0,8,9,10), names):
                struct.pack_into('<16s', links, 12+index*20, label.encode())
            entries = [(f'{source:07d}', quest.EXT, ext), (f'q{source:07d}', quest.LINK, links)]
            entries += [(label, 0, bytes(48)) for label in names]
            (folder/f'q{source:07d}.arc').write_bytes(arc(17, entries))
        ports.export([name], self.out, data_only=True, gu_native=self.root/'nativeNX')
        files = list(self.out.rglob('*.arc'))
        self.assertEqual(len(files), 3)
        for f in files:
            data = {n: unpack() for n, _, _, _, unpack in quest.members(f.read_bytes())}
            self.assertEqual(struct.unpack_from('<3f',data['b_m19em111_00'],20), (-1989,193,2579))
            ext = data[f.stem[1:]]
            self.assertEqual(ext[20], 19)
            self.assertEqual(ext[40:46], bytes(6))
            self.assertEqual(struct.unpack_from('<7I', ext, 57), (11100, 0, 1110, 0, 0, 560, 0))
        with self.assertRaises(ValueError):
            quest.emit(self.root, '../external', b'')


if __name__ == '__main__':
    unittest.main()
