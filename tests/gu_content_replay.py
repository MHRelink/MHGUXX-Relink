"""Replay Relink Lua, native and WASM startup batches using only the built-in ARM adapter."""
import json
import os
from pathlib import Path
import struct
import sys

# No SDK provider required. Optionally replay an existing legacy client NRO.
if len(sys.argv) != 4:
    sys.exit('usage: gu_content_replay.py <mhgu-mods checkout> <replay image> <test mods dir>')
sys.path.insert(0, str(Path(sys.argv[1]).resolve() / 'plugins/mhgu-sdk-runtime/tests'))
from verify_equipment_registry import ARMOR_SERIES_FNS, EQUIPMENT_HOOKS, install_fake_heap, make_table_obj
from verify_weapon_ids import HOOKS, ROOT
from verify_style import (ART_CAPACITY, ART_READY, MANAGER, boot,
                          character_save, select_character, save_character, service)
from verify_style import hunters, MENU_OPEN, MENU_UPDATE
from verify_trade import A, B, UP, DOWN, RIGHT, Facility, setup_items
from verify_hunter_party import action, replace, state

SAVE = "save_0/relink-content-0.json"
COMPAT = 0x277848
PAD = 0x27EBBC
GAUGE = 0x2A2720


def api_for(g, identifier, magic):
    name = g.alloc(len(identifier)+1)
    g.cpu.mem_write(name, identifier + bytes(1))
    addr = g.run(g.test_get, name, int.from_bytes(magic, 'little'))
    assert addr, identifier
    return addr


def load_adapter(g):
    raw = Path(sys.argv[2]).read_bytes()
    base = 0xf8100000
    version, start, apply, end, text_end, g.test_get, g.compat = struct.unpack_from('<7I', raw)
    assert version == 0x31475552 and base + len(raw) <= end <= 0xf9000000
    assert all(base < f < text_end for f in (start, apply, g.test_get, g.compat))
    g.cpu.mem_map(base, end-base)
    g.cpu.mem_write(base, raw)
    services = g.alloc(36)
    ret = g.alloc(24)

    def attach(addr, handler, previous, _):
        g.hook(ret, addr, handler, previous)
        return 1

    def log(addr, length, kind, _):
        g.logs.append(bytes(g.cpu.mem_read(addr, length)).decode())
        assert kind in (0, 2), g.logs[-5:]

    def load(slot, addr, size, _):
        assert slot == 0
        if SAVE not in g.files:
            return 0xffffffff
        blob = g.files[SAVE]
        if addr:
            assert size == len(blob)
            g.cpu.mem_write(addr, blob)
        return len(blob)

    def store(slot, addr, size, backup):
        assert slot == 0 and backup in (0, 1, 2)
        if not g.write_success:
            return 1
        g.files[(SAVE, backup) if backup else SAVE] = bytes(g.cpu.mem_read(addr, size))
        return 0

    g.hud_entries, g.hud_draws = {}, []

    def hud(code, addr, value, width):
        op, count = divmod(code, 256)
        if not op:
            assert count in (0, 1) and count not in g.hud_entries and base < addr < text_end
            g.hud_entries[count] = addr
        elif op in (6, 7):
            assert (count == 2 if op == 6 else 0 < count <= 120)
            size = 16 if op == 6 else 8 + count
            record = bytes(g.cpu.mem_read(addr, size))
            g.hud_draws.append(record if op == 6 else record[8:].decode())
        return 1

    for i, fn in enumerate((lambda align, size, *_: g.alloc(size), lambda *_: 0, attach, log, load, store,
                            lambda *_: 0xffffffff, hud, lambda *_: 0)):
        code = g.alloc(4)
        g.stub(code, fn)
        g.put(services+4*i, code)
    g.monster_callback = g.get(services+24)
    g.magnet_callback = g.get(services+32)
    assert g.run(start, 0, services, count=45000000) == 0
    return apply


def start(elf, batches, equipment=None, mixed=False):
    g = boot(elf, None, order=())
    g.files[SAVE] = character_save({}, equipment=equipment)
    install_fake_heap(g)
    g.inline_hooks.update(EQUIPMENT_HOOKS, HOOKS, [0x3B9B60, 0x3B9CCC, 0x3A3874, PAD, GAUGE])
    g.grid_hooks = g.grid_hooks | set(HOOKS) | {0x3A3874}
    g.put(0x1839618, 0x1732A68)  # retail species 57 resource directory
    dti = g.get(0x1731E2C + 4 * 44)
    g.put(dti, g.alloc(16))
    g.put(dti+24, 0x3000)
    g.put(0x18533F8, g.alloc(16))  # common large actor DTI
    g.put(0x18533F8+24, 0x3000)
    entry = load_adapter(g)
    # A deferred legacy row must not be stolen by a new mod, or scanned in a new-only session.
    g.files['app:/nativeNX/table/equipment/old.json'] = (
        b'{"weapon":200,"equipments":[{"id":32002,"name":"Old","details":"Legacy","levels":[{"attack":99}]}]}')
    if mixed:
        g.files['app:/nativeNX/table/item/legacy.json'] = b'{"items":[{"id":5501,"name":"Legacy","description":"Old"}]}'
        assert g.run(g.compat, 0, count=45_000_000) == 0, g.logs[-5:]
    buf = g.alloc(65536)

    def send(data, expected=0, owner=0):
        g.cpu.mem_write(buf, data)
        rc = g.run(entry, buf, len(data), owner, count=45_000_000)
        assert rc == expected, (rc, g.logs[-6:])

    assert g.run(entry, buf, 65537) == g.run(entry, 0, 1) == 1
    demo, rows = batches
    send(b'{', 2)
    send(demo.replace(b'swap_x_a', b'registered'), 2)
    send(rows.replace(b'"icon_slot":201', b'"icon_slot":1'), 2)
    send(b'{"items":[{"id":5301,"name":"Early","description":"test"}],"maps":[{"id":71,"areas":0,"name":"Bad"}]}', 2)
    send(b'{"items":[{"id":1,"name":"Protected","description":"test"}]}', 2)
    send(b'{"unexpected":[]}', 2)
    invalid_moves(g, send)
    invalid_smithy(send, demo)
    for invalid in [dict(hts=r'player\hit\..\bad'), dict(spine=[0, 3]), dict(radius=0),
                    dict(joint=255), dict(near={'wide': [0, 0, 1025]})]:
        batch = json.loads(rows)
        batch['styles'][0]['moves'][0]['hits'][0]['sweep'].update(invalid)
        send(json.dumps(batch).encode(), 2)
    send(demo)  # preflight rejection must not consume item 5301
    if mixed:
        send(rows.replace(b'32001', b'32002'), 2)
    send(rows)
    stage = api_for(g, b'mhgu::Stage', b'STG2')
    assert g.run(g.get(stage+4), 60), g.logs[-4:]
    send(b'{"ports":["mh4u-maps"]}', 2)
    query = g.get(api_for(g, b'mhgu::WeaponRegistryV9', b'WPN9')+28)
    old = g.run(query, 32002, 0)
    assert (old and g.half(old) == 99) if mixed else not old, g.logs[-6:]
    send(demo, 2)
    if mixed:
        assert g.run(g.compat, 1, count=45_000_000) == 0
        legacy(g, send)
    select_character(g, 0)
    return g, send


def legacy(g, send):
    from verify_item_registry import alloc_cstr, pack_item_reg, find_service
    for name, tag in [(b'Stage', b'STG2'), (b'EquipmentManagerV1', b'EQM1'),
                      (b'EquipmentEffectV1', b'EEF1'), (b'EquipmentTraitV1', b'ETR1'),
                      (b'StyleRegistryV4', b'SRG4'), (b'WeaponRegistryV9', b'WPN9'),
                      (b'MonsterBehaviorV3', b'MHB3'), (b'MonsterCombatV2', b'MCB2'),
                      (b'MonsterNetworkV1', b'MNW1'), (b'MonsterRewards', b'MRW1'),
                      (b'GatherNodeV1', b'GTN1'), (b'ItemRegistry', b'ITM1'), (b'AmuletRegistry', b'AML1'),
                      (b'WeaponCustomizationV1', b'WCM1'), (b'WeaponCustomizationV2', b'WCM2')]:
        assert find_service(g, b'mhgu::' + name, tag) == api_for(g, b'mhgu::' + name, tag)
    api = find_service(g, b'mhgu::ItemRegistry', b'ITM1')
    provider = g.alloc(12)
    v1 = find_service(g, b'mhgu::WeaponCustomizationV1', b'WCM1')
    v2 = find_service(g, b'mhgu::WeaponCustomizationV2', b'WCM2')
    assert g.run(g.get(v1), 200, provider) == 0 and g.run(g.get(v2), 200, provider) == 2
    text = alloc_cstr(g, 'Old plugin')
    for item, rc in [(5502, 0), (5301, 1)]:
        arg = pack_item_reg(g, item_id=item, names=text, descriptions=text)
        assert g.run(g.get(api), arg) == rc
    send(b'{"items":[{"id":5502,"name":"Duplicate","description":"New"}]}', 2)
    assert all(g.run(g.get(api+8), i) for i in (5501, 5502, 5301, 5302)), g.logs[-6:]
    if nro := os.environ.get('GU_LEGACY_MAP_NRO'):
        ex = g.load(Path(nro), 0x9200000)
        for callback in ('forge_onLoad', 'forge_onInit'):
            g.run(ex[callback], MANAGER)
        stage = find_service(g, b'mhgu::Stage', b'STG2')
        assert all(g.run(g.get(stage+4), i) for i in (70, 71)), g.logs[-6:]
        print('frontier_maps.nro + Relink: both maps registered')
    print('Old SDK descriptor lookup, JSON scan, ABI registrations and duplicate protection OK')


def optional_ports(g, send, names):
    from gu_ports import ports
    from unicorn import UC_HOOK_CODE, arm_const as arm
    from verify_style import setup_controller, CHANGE_ACTION
    chosen = {ports.PORTS[n]['weapon']: ports.PORTS[n]['style'] for n in names if n in ports.handoff.SOURCES}
    # Capture registered controller pointers without adding test-only entry points to the guest.
    register, selected = service(g)
    controllers = {}

    def capture(cpu, *_):
        desc = cpu.reg_read(arm.UC_ARM_REG_R0)
        controllers[g.get(desc)] = g.get(desc+20)

    trace = g.cpu.hook_add(UC_HOOK_CODE, capture, begin=register, end=register)
    for name in names:
        batch, _ = ports.registration(name)
        payload = ports.encode(batch)
        send(payload)
        if name in ports.handoff.SOURCES:
            send(payload, 2)
        print('Optional port registered:', name)
    g.cpu.hook_del(trace)
    if not chosen:
        return
    if 'mhgu-utilities' not in names:
        send(b'{"ports":["mhgu-utilities"]}')
    assert g.hud_entries.keys() == {0, 1}
    frame = g.hud_entries[1]
    g.run(frame, 1, 0, 0, 0)
    g.files[SAVE] = character_save(chosen)
    select_character(g, 0)
    for weapon, style in chosen.items():
        assert g.run(selected, weapon) == style, (weapon, style, g.logs[-4:])
        assert controllers[style] and g.get(controllers[style]+12) == style
    if 12 in chosen:
        assert {0x649C48, 0x11CAC78, 0x176AD0} <= g.hooks.keys()
    if 3 in chosen:
        assert {0xE23C8, 0x29DEF8, 0x2EE5A4, 0x2A3E50} <= g.hooks.keys()
        # Both internal callbacks must replay the displaced words and resume at GU's next instruction.
        g.cpu.reg_write(arm.UC_ARM_REG_R4, 0x120000)
        assert g.run(g.hooks[0x29DEF8], until=0x29DF00) == 0x2808
        assert g.cpu.reg_read(arm.UC_ARM_REG_R1) == 0x122808
        g.cpu.reg_write(arm.UC_ARM_REG_R9, 0)
        replace(g, 0x2F0670, lambda *_: 7)
        assert g.run(g.hooks[0x2EE5A4], until=0x2EE5B0) == 7

    actor, eq, _ = hunters(g)
    control, quest, record, inputs = (g.alloc(n) for n in (1024, 4096, 256, 64))
    g.put(0x188CA48, control)
    g.put(0x188AD90, quest)
    g.put(quest+80, 2)
    g.put(quest+164, record)
    g.put(record+8, 123)
    g.put(actor+0x13cc, 1)
    g.put(actor+0x13d6, 100)
    g.put(actor+0x1c, 0x3f800000)
    g.put(actor+0x13e0, 0x447a0000)
    g.cpu.mem_write(actor+0x2749, b'\x01')
    g.cpu.mem_write(eq+0x356, struct.pack('<3H', 1, 2, 3))
    setup_controller(g, actor)
    replace(g, g.originals[CHANGE_ACTION], lambda p, group, slot, _: action(g, p, group, slot))
    for addr in (0x2F1900, 0x2A98AC, 0x27F678, 0x2A25F0):
        replace(g, addr, lambda *_: 0)
    motions = []

    def submit_motion(p, request, *_):
        motion = g.get(request)
        motions.append(motion)
        g.put(p+0x4b4, 0x500+motion-5000)
        g.cpu.mem_write(p+0x500, struct.pack('<ff', 0, 47 if motion == 5023 else 150))

    def draw():
        g.hud_draws.clear()
        g.run(frame, 0, 0x44a00000, 0x44340000, 0)  # 1280 x 720

    replace(g, 0x2A8D10, submit_motion)
    for kind, vt, key in [(2, 0x174AC20, 0x40), (12, 0x174FB80, 0x40), (3, 0x174B4F0, 0x20)]:
        if kind not in chosen:
            continue
        g.put(actor, vt)
        g.put(g.run(g.get(vt+20))+16, 0x1886BB8)
        g.cpu.mem_write(eq+0x4d4, bytes([kind]))
        action(g, actor, 1, 0)
        g.put(actor+0x13fc, key)
        g.put(actor+0x1404, key)
        ctrl = controllers[chosen[kind]]
        g.put(actor+0x1410, 100 if kind == 2 else 0)
        motions.clear()
        tick = g.get(ctrl)
        assert g.run(tick, actor, inputs) == 0
        assert state(g, actor) == (16, 0x8004 if kind == 3 else 0x8000)
        g.put(actor+0x1404, 0)
        for _ in range(4 if kind == 12 else 1):
            g.run(tick, actor, inputs)
        assert motions == [{2: 5023, 12: 5047, 3: 5046}[kind]], (kind, motions, g.logs[-3:])
        if kind == 2:
            # Release after 296 ticks: 54 ticks of windup plus 240 to reach rank 5.
            g.put(actor+0x1c, 0x41000000)
            for _ in range(36):
                g.run(tick, actor, inputs)
            g.put(actor+0x13fc, 0)
            g.run(tick, actor, inputs)
            g.put(actor+0x1c, 0x3f800000)
            g.run(tick, actor, inputs)
            assert motions == [5023, 5085] and state(g, actor) == (16, 0x8001)
        g.run(frame, 1, 0, 0, 0)
        draw()
        if kind == 12:
            assert '可演奏旋律' in g.hud_draws
            hit, enemy = actor+0x3020, g.alloc(0x1430)
            g.put(hit+12, actor)
            g.put(hit+109, 1)
            g.put(enemy+0x1428, g.alloc(4))
            replace(g, 0x11CAC78, lambda *_: 9)
            for serial in (1, 1, *range(2, 22)):
                g.put(hit+52, serial)
                assert g.run(g.hooks[0x11CAC78], actor, hit, enemy, 1) == 9
                if serial in (1, 21):
                    g.run(frame, 1, 0, 0, 0)
                    draw()
                    assert f'{min(serial, 20):2}/20' in g.hud_draws
        if kind == 3:
            empty = list(g.hud_draws)
            assert empty
            g.cpu.reg_write(arm.UC_ARM_REG_R9, actor)
            for off, value in [(0x31e0, 1), (0x3256, 2), (0x2510, 16)]:
                g.cpu.mem_write(actor+off, bytes([value]))
            replace(g, 0x2F0670, lambda *_: 1)
            for _ in range(3):
                assert g.run(g.hooks[0x2EE5A4], until=0x2EE5B0) == 1
            g.run(frame, 1, 0, 0, 0)
            draw()
            assert len(g.hud_draws) > len(empty), 'three confirmed guards should fill the first socket'
        g.run(g.get(ctrl+4), actor, 5)  # Retired
        g.run(g.get(ctrl+4), 0xdead0000, 5)
        draw()
        assert not g.hud_draws
    print('Extreme style selection, local motion requests, HUD and retirement passed:', sorted(chosen))


def weapon_ports(g, send):
    import gu_ports
    gu_ports.check(g, send)
    assert api_for(g, b'relink::PortCheck', b'PRT1') == 3, g.logs[-5:]
    from verify_style import setup_controller, DISPATCH, WEAPON_DISPATCH, CHANGE_ACTION
    select_character(g, 0)
    p, _, _ = hunters(g)
    network = g.alloc(0x16280)
    g.put(0x18843F0, network)
    g.put(p+5060, g.get(0x1885B58)+124)
    g.put(p, 0x174D838)
    g.put(p+240, g.alloc(128))
    g.put(p+5068, 1)
    g.put(p+5104, 1)
    g.put(p+5078, 100)
    g.put(p+10057, 1)
    g.put(p+28, 0x3f800000)
    g.put(0x188C670, g.alloc(27704))
    setup_controller(g, p)
    replace(g, 0x65FA04, lambda *_: 0x800)
    replace(g, g.originals[CHANGE_ACTION], lambda a, group, slot, _: action(g, a, group, slot))
    for addr in (g.originals[WEAPON_DISPATCH], g.get(0x174D838+792), 0x2A8B34, 0x27D5C4,
                 0x3A5ED0, 0x5584A0, 0x27FE18, 0x27DB78):
        replace(g, addr, lambda *_: 0)
    frames = []

    def callback(ptr, size, *_):
        if not ptr and not size:
            return 1
        assert size == 200
        frames.append(struct.unpack('<50I', g.cpu.mem_read(ptr, size)))
        return request

    replace(g, g.magnet_callback, callback)
    action(g, p, 1, 0)
    change = 1 << 5
    request = change

    def tick():
        before = len(frames)
        g.run(DISPATCH, p)
        assert len(frames) == before+1
        return frames[-1]

    idle = (1, 0)
    # An invalid/missing network state, a paused actor or physical input vetoes the request.
    for address, value in [(0x18843F0, 0), (network+1598, 1), (p+28, 0), (p+5116, 0x200), (p+5172, 64)]:
        saved = g.get(address)
        g.put(address, value)
        assert not tick()[4] and state(g, p) == idle
        g.put(address, saved)
    g.put(p+5088, 0x42c80000)
    for request in (change | 1 << 2, 1 << 31, 1 << 24, 1 << 9):  # multi, unknown, no mark, too costly
        assert tick()[4] & change and state(g, p) == idle
    request = change
    g.put(p+5088, 0)  # no stamina
    assert tick()[4] & change and state(g, p) == idle
    g.put(p+5088, 0x42c80000)
    v = tick()
    assert v[:4] == (200, 1, 3, 0) and v[5:10] == (0, 0, 1, 0, 0xffffffff)
    assert v[19:22] == (200, 400, 100) and state(g, p) == (16, 0x8000 + 90)
    v = tick()
    assert v[5:10] == (1, 1, 16, 0x8000+90, 90) and v[19] == 100
    assert state(g, p) == (16, 0x8000+90)  # no open branch in the synthetic clip
    action(g, p, *idle)
    g.put(p+5112, 0x20)
    g.put(p+5116, 0x20)
    g.put(p+5124, 0x20)
    v = tick()
    assert v[3:5] == (1 << 2, 0) and state(g, p) == (16, 0x8000+18)
    print('Magnet Spike: synchronous state, input priority, solo gates, mode change and costs OK')


def registration_tables(g, send):
    import gu_ports
    gu_ports.other_tables(g, send)


def controlled_species(g, send):
    # Consume actual host batches, not re-serialized test copies. The callback itself
    # runs in test-runtime-mod; here verify the GU side and coexisting service IDs.
    registry = g.get(api_for(g, b'mhgu::MonsterRegistryV1', b'MGR1'))
    ids = [0xb39, 0xc39]
    g.inline_hooks.update((0x31B6E0, 0x31AAF4))
    for owner, backend in enumerate(('native', 'lua', 'wasm'), 1):
        raw = (Path(sys.argv[3]) / f'monster-{backend}.json').read_bytes()
        send(raw, 2)  # missing callback
        send(raw, owner=owner)
        send(raw, 2, owner=owner)  # duplicate kind
        ids.append(json.loads(raw)['monsters'][0]['id'])
    assert all(g.run(g.get(registry+8), i) for i in ids)
    print('Native, Lua and WASM controlled species registered together; unowned and duplicate batches rejected')

    # Drive the actual ARM controller in a synthetic reaction pose. Stub the host
    # decision, actor animation and node pool, not the GU registration/field logic.
    actor, status, clip = g.alloc(0x10000), g.alloc(0x8000), g.alloc(32)
    g.put(actor+0x1428, status)
    g.put(actor+240, clip)
    g.put(actor+0xf04, clip)
    g.put(clip+8, 60)
    g.put(actor+29664, 10)
    g.put(actor+29728, 1)
    g.put(status+880, 100)
    g.put(status+884, 100)
    g.put(0x188ca48, 0)
    for addr in (0xADB3C, 0x7E084, 0xAFF40, 0xB0870, 0x2E846C):
        replace(g, g.trampolines.get(addr, addr), lambda *_: 0)
    replace(g, 0xB49E54, lambda *_: clip)
    frames = []

    observed = set()

    def decide(owner, buf, size, _):
        assert size in (500, 1184) and g.get(buf+104) == 436
        if size == 1184:
            assert owner in (2, 3) and g.get(buf+500) == 684 and g.get(buf+504) == 1
            assert g.get(buf+508) == g.get(buf+12) and g.get(buf+596) == 2
            observed.add(owner)
        frames.append((owner, g.get(buf+8), g.get(buf+432)))
        g.put(buf+436, flags)
        return 0xffffffff

    def tick(kind):
        g.put(actor+46576, kind)
        g.put(actor+46580, kind)
        g.run(g.hooks[0xADB3C], actor)

    replace(g, g.monster_callback, decide)
    flags = 0
    tick(ids[2])
    assert frames == [(1, ids[2], 0)], (frames, g.logs[-4:])
    flags = 4096  # CONTROL_PLATFORM
    tick(ids[3])
    hunter, methods, quest = g.alloc(16384), g.alloc(160), g.alloc(4)
    g.put(hunter, methods)
    g.put(methods+20, quest)
    g.put(methods+136, g.alloc(4))
    g.stub(g.get(methods+136),lambda *_: 0)  # no AI target on synthetic hunter
    g.stub(quest, lambda *_: 0x1886bb8)

    def grounded(x):
        g.cpu.mem_write(hunter+64, struct.pack('<f', x))
        g.put(hunter+11984, 1)
        g.run(g.hooks[0x2E846C], hunter)
        return g.get(hunter+11984) == 0  # forced re-test only inside the surface

    assert grounded(55) and not grounded(56)
    flags = 0
    tick(ids[3])
    assert not grounded(0)

    manager, node = g.alloc(64), g.alloc(128)
    g.put(0x1889EC0, manager)
    g.put(manager+36, node)
    allocated, removed = [], []

    def allocate(*_):
        allocated.append(node)
        g.put(node+112, 1)
        return node

    replace(g, g.trampolines[0x31B6E0], allocate)
    replace(g, g.trampolines[0x31AAF4], lambda _, n, *_a: removed.append(n))
    replace(g, 0x3191A0, lambda *_: 0)  # synthetic area zero
    replace(g, 0x319358, lambda n, drops, *_: g.put(n+56, drops))
    replace(g, 0x31ABAC, lambda *_: 0)
    replace(g, 0x31B16C, lambda *_: node)
    flags = 2048  # CONTROL_GATHER
    tick(ids[4])
    assert allocated == [node] and g.half(node+78) == 2 and g.get(node+100) == 18
    assert g.get(g.get(node+56)) == 100 | 1 << 8 | 43 << 16
    g.cpu.mem_write(status+64, struct.pack('<f', 25))
    tick(ids[4])
    assert frames[-1] == (3, ids[4], 512) and g.get(node+4) == g.get(status+64)
    g.cpu.mem_write(node+78, bytes(2))
    tick(ids[4])
    assert frames[-1] == (3, ids[4], 1024) and allocated == [node]
    flags = 0
    tick(ids[4])
    assert removed == [node]
    flags = 2048
    tick(ids[4])
    g.put(actor+240, 0)  # model unload retires this instance
    tick(ids[4])
    assert removed == [node, node]
    assert observed == {2, 3}, observed
    print('Per-owner callback, platform bounds, moving gather, exhaustion and release passed')

    # Real GU field prop check with simulated player input and action selection.
    players, network = g.alloc(40032), g.alloc(0x16280)
    g.put(0x1885B58, players)
    g.put(0x18843F0, network)
    g.put(players+28, hunter)
    replace(g, 0x276278, lambda *_: hunter)
    replace(g, 0x2AB670, lambda a, group, slot, _: action(g, a, group, slot))
    g.put(actor+240, clip)
    g.put(hunter+5068, 1)
    g.put(hunter+5078, 100)
    g.put(hunter+9504, 97)
    action(g, hunter, 1, 0)
    flags = 8192  # CONTROL_CARRY

    def pickup(press=True):
        g.put(hunter+5116, 0x100 if press else 0)
        g.put(hunter+5124, 0x100 if press else 0)
        tick(ids[4])
        return state(g, hunter)

    g.cpu.mem_write(hunter+64, struct.pack('<f', 100.))
    assert pickup() == (1, 0)  # outside pickup radius
    g.cpu.mem_write(hunter+64, struct.pack('<f', 25.))
    g.cpu.mem_write(network+1598, b'\x01')
    assert pickup() == (1, 0)  # online
    g.cpu.mem_write(network+1598, bytes(1))
    assert pickup(False) == (1, 0)
    g.put(hunter+5172, 64)
    assert pickup() == (1, 0)  # item selector owns A
    g.put(hunter+5172, 0)
    g.put(hunter+12964, g.alloc(128))
    assert pickup() == (1, 0) and g.get(hunter+12964)  # never replace a retail prop
    g.put(hunter+12964, 0)
    assert pickup() == (4096, 9)
    assert g.run(0x2FFD60, hunter) == 2 and not g.get(hunter+12964)
    assert pickup() == (4096, 9) and frames[-1][2] & 2048
    pickup(False)
    assert pickup() == (4096, 3)
    pickup(False)
    assert frames[-1][2] & 4096
    g.put(hunter+12960, 0)
    pickup(False)
    assert frames[-1][2] & 8192
    action(g, hunter, 1, 0)
    assert pickup() == (4096, 9)
    flags = 0
    assert pickup(False) == (1, 0) and not g.half(hunter+12960)
    flags = 8192
    assert pickup() == (4096, 9)
    action(g, hunter, 64, 25)
    assert pickup(False) == (64, 25) and g.half(hunter+9504) == 97
    print('Offline A-button field carry, release, cancellation and damage interruption passed')

    # Drive the guest controller through the same callback packet as all three clients.
    wing = dict(id=0xa39, name='Wing', resource_template=57,
                note=dict(description=[None, 'Wings'], tips=['Tip'], danger=6, capturable=True),
                controller=dict(callback=True, actions=True, initial=0, slain=1, sync=73, sync_effects=True, attack_rows=1, zones=[[44]*10],
                                wide_moves=True, moves=[dict(id=0, clip=1, next=0, interrupt=0), dict(id=1, clip=2, next=1),
                                                        dict(id=1023, clip=1, next=0)]))
    def register(expect):
        send(json.dumps(dict(monsters=[wing])).encode(), expect, owner=1)
    wing['controller']['sync'] = 0
    register(2)
    wing['controller']['sync'] = 73
    wing['note']['danger'] = 9
    register(2)
    wing['note']['danger'] = 6
    wing['controller']['moves'][0]['flight'] = dict(mode=4, velocity=[0, 1, 0])
    register(2)
    wing['controller']['moves'][0]['flight'] = dict(mode=1, velocity=[0, 2, 3], radius=-1)
    register(2)
    wing['controller']['air_reaction'] = 0
    wing['controller']['moves'][0]['flight'] = dict(mode=4, velocity=[1, -2, 0])
    register(2)  # no sideways movement from a reaction
    del wing['controller']['air_reaction']
    del wing['controller']['moves'][0]['flight']
    wing['controller']['moves'][0]['camera'] = dict(weight=0)
    register(2)
    del wing['controller']['moves'][0]['camera']
    register(0)
    dtb = g.alloc(256)
    g.put(actor+30184, dtb)
    g.put(actor+30188, dtb)
    g.put(dtb+132, clip)
    g.put(dtb+197, 1)
    g.put(0x21270e0, dtb)
    g.put(0x1885b58, 0)
    g.put(actor+28, 0x3f800000)
    g.put(actor+29664, 3 | 128 << 8)
    g.put(status+880, 100)
    g.put(status+884, 100)
    g.cpu.mem_write(status+64, bytes(12))
    def mode(on):
        g.cpu.mem_write(status+442, bytes([on]))
    def pos():
        return struct.unpack('<3f', g.cpu.mem_read(status+64, 12))
    replace(g, 0x76154, lambda who, group, slot, mode: g.put(who+29664, group | slot << 8) or 1)
    replace(g, 0x18192c, lambda *_: int(known_floor))  # floor output initialized to zero
    replace(g, 0x1838fc, lambda *_: wall)
    replace(g, 0xbca40, lambda *_: mode(1))
    replace(g, 0xbc8b0, lambda _, on, *args: mode(on))
    replace(g, 0xbf178, lambda *_: int(pos()[1] == 0))
    replace(g, g.trampolines.get(0x9d6f8, 0x9d6f8), lambda _, part, amount, mode: amount)
    def world(owner, buf, size, _):
        if size == 500 and g.get(buf+16) & 128:
            return 0xffffffff
        assert owner == 1 and size == 6004, (owner, size)
        w = buf + 4648
        assert g.get(w) == 1356 and g.get(w+8) == g.get(buf+12)
        if g.get(buf+16) == 16384:
            assert g.get(buf+24) == replica_move
            effects.append(struct.unpack('<7I3f',g.cpu.mem_read(w+620,40)))
            g.put(buf+436, 128)
            g.put(buf+484, 0x41200000)  # no remote travel or AI even with a hostile reply
            return 1
        snapshots.append(bytes(g.cpu.mem_read(w, 1356)))
        shapes.append(struct.unpack('<7I7f', g.cpu.mem_read(buf+1188,56)))
        g.put(buf+436, 128)  # conflicting V2 horizontal travel must not stack
        g.put(buf+484, 0x41200000)
        for i, (kind, slot, fmt, data) in enumerate(commands):
            g.cpu.mem_write(buf+2088+i*80, struct.pack('<4I'+fmt, 80, 1, kind, slot, *data).ljust(80, b'\0'))
        if commit:
            g.put(buf+2084, len(commands))
        return choice
    choice = 0xffffffff
    def fly(op, velocity, *extra):
        commands[:] = [(24, 0, 'I3f', (op, *velocity)), *extra]
        tick(wing['id'])
        return struct.unpack_from('<I', snapshots[-1], 12)[0]
    replace(g, g.monster_callback, world)
    commands, snapshots, shapes = [], [], []
    wall, known_floor, commit = 0, True, True
    g.put(0x21270e0,0)
    fly(1,(0,10,0), (25,0,'6f',(0,10,0,0,20,0)))
    assert pos() == (0,0,0) and not g.half(status+442)
    g.put(0x21270e0,dtb)
    fly(1, (0, 30, 0), (11, 0, 'I2f', (70, 1.5, 2.0)), (12, 2, '2I', (32, 44)),
        (13, 2, 'I', (0,)), (14, 1, '3I', (0, 28, 120)), (25, 0, '6f', (0,10,0,0,20,0)))
    assert snapshots[-1][12] == 128 | 2 | 4
    assert pos() == (0,30,0) and g.get(status+880) == 70, (pos(),g.logs[-5:])
    assert g.half(status+982) == 32 and g.half(status+984) == 44 and g.half(status+23712) == 120
    assert g.cpu.mem_read(g.get(status+1056), 10) == bytes([44])*10
    for i in range(18):
        g.run(g.hooks[0x9D6F8], actor, 3, i+1, 0)
    assert fly(3, (0,0,0)) == 128 | 1 | 4 | 8 | 32 and pos() == (0,30,0)
    assert struct.unpack_from('<II', snapshots[-1], 48) == (16, 2)
    assert struct.unpack_from('<4I', snapshots[-1], 620) == (1, 255, 3, 1)
    wall = 2
    fly(2, (20,-5,0))
    assert pos() == (0,30,0) and struct.unpack_from('<I', snapshots[-1], 48)[0] == 0
    wall = 0
    assert fly(2, (20,-5,0)) & 2 and pos() == (20,25,0)
    # The center ray is clear but the body can start in or graze a wall.
    for addr in (0xc178c0, 0xc17aa0, 0xc179e4, 0xc1c3b8, 0xc1bb28, 0x183240):
        replace(g, addr, lambda *_: 0)
    sweeps = []
    def sweep(_, dst, src, sphere):
        assert struct.unpack('<f',g.cpu.mem_read(sphere+12,4))[0] == 7
        sweeps.append(struct.unpack('<3f',g.cpu.mem_read(src,12)))
        moving = g.cpu.mem_read(src,12) != g.cpu.mem_read(dst,12)
        return int(obstacle == int(moving))
    replace(g, 0xc31ca8, sweep)
    g.put(status+84, 16384)  # +Z in model space becomes world +X
    commands[:] = [(24,0,'I4fI',(2,0,0,8,7,1))]
    for obstacle in (0,1,2):
        tick(wing['id'])
        assert abs(pos()[0] - (28 if obstacle == 2 else 20)) < .001
        if obstacle: assert snapshots[-1][12] & 2
    assert sweeps == [(20,32.5,0)]*5
    g.put(status+84,0)
    g.cpu.mem_write(status+64,struct.pack('<3f',20,25,0))
    g.put(actor+28, 0)
    fly(2, (10,10,10))
    assert pos() == (20,25,0)
    g.put(actor+28, 0x3f800000)
    known_floor = False
    fly(4, (10,-40,0))
    assert pos() == (20,25,0)
    known_floor = True
    fly(4, (10,-40,0))
    assert pos() == (30,0,0) and not g.half(status+442) & 255
    fly(1, (0,5,0))
    g.put(actor+29664, 10)
    fly(2, (10,10,0))
    assert not g.half(status+442) & 255 and pos()[0] == 30
    g.put(actor+29664, 3 | 128 << 8)
    fly(1, (0,5,0))
    commit = False
    fly(2, (10,10,0))
    assert not g.half(status+442) & 255
    print('World: takeoff, hover, dive, probe, blocked, pause, landing, interruption, abort, combat and hit queue passed')

    commit = True
    def settle(*_):
        ratio = struct.unpack('<f', g.cpu.mem_read(status+896, 4))[0]
        # GU multiplies in f32 before truncation (0.42f * 100 = 42, not 41).
        floor, = struct.unpack('<f', struct.pack('<f',ratio*g.get(status+884)))
        g.put(status+880, int(floor))
        return 1
    replace(g, g.trampolines.get(0x97ddc,0x97ddc), settle)
    commands[:] = [(11, 0, 'IffI', (0,0,0,37)), *( (14, i, '3I', (0, 13+i, 70+i)) for i in range(1,6))]
    tick(wing['id'])
    assert g.run(g.hooks[0x97ddc], actor) == 1 and g.get(status+880) == 37 and not g.get(status+896)
    commands.clear()
    tick(wing['id'])
    assert struct.unpack_from('<4I', snapshots[-1], 620) == (4,255,255,33)
    assert struct.unpack_from('<10i', snapshots[-1], 1308) == (*range(14,19), *range(71,76))
    g.put(status+896, 0x3e800000)  # native quest floor survives release
    g.run(g.hooks[0x97ddc], actor)
    assert g.get(status+880) == 25 and g.get(status+896) == 0x3e800000
    print('Settlement: scoped native HP floor, actual HP loss and five buildup/threshold pairs passed')

    cured = []
    def cure(who, *_):
        cured.append(who)
        g.put(status+24072,0)
    replace(g,0xa257c,cure)
    g.put(status+24072,2)
    g.put(status+0x59c,0x3f800000)
    g.put(status+23996,0x3f800000)
    commands[:] = [(14,i,'I',(15+i,)) for i in (6,7,8)]
    tick(wing['id'])
    tick(wing['id'])
    assert cured == [actor] and g.get(status+0x59c) == 0x41b00000 and g.get(status+23996) == 0x41b80000
    g.put(status+0x59c,0)
    g.put(status+23996,0)
    print('Ailments: native poison recovery once and live flash/trap timers passed')

    scene, manager, desc = g.alloc(108), g.alloc(212), g.alloc(64)
    g.put(0x188ca48, scene)
    g.put(scene+28, 5)
    g.put(0x188ad90, manager)
    g.put(manager+164, desc)
    g.put(desc+8, 1)
    cat = g.alloc(14000)
    g.put(0x1885468, manager)
    g.put(cat+13096, desc)
    g.cpu.mem_write(cat+64, struct.pack('<fff',1,2,3))
    replace(g, 0xc2f88, lambda actor, mode, slot, _: cat if slot == 1 else 0)
    replace(g, 0xb70a4, lambda *_: int(cat_available))
    replace(g, 0xc46c8, lambda *_: g.cpu.mem_write(status+464, struct.pack('<fff',1,2,3)))
    cat_available = True
    commands[:] = [(26,0,'II',(3,1))]
    tick(wing['id'])
    commands.clear()
    tick(wing['id'])
    assert struct.unpack_from('<II',snapshots[-1],60) == (2,2) and snapshots[-1][24] == 1
    assert struct.unpack_from('<3f',snapshots[-1],1272) == (1,2,3)
    cat_available = False
    tick(wing['id'])
    assert g.get(status+564) & 255 == 255 and not g.half(status+560)

    roster, parent, pstatus = g.alloc(9800), g.alloc(0x10000), g.alloc(0x8000)
    g.put(0x1851fe0, roster)
    g.put(roster+9492, 1)
    g.put(roster+28+4*3,parent)
    g.put(parent+5160,pstatus)
    for off, value in [(46576,57),(46585,1),(30290,1),(240,clip),(29728,1)]:
        g.put(parent+off,value)
    for off, value in [(416,1),(880,80),(884,160),(438,8),(23744,9)]:
        g.put(pstatus+off,value)
    g.cpu.mem_write(pstatus+64, struct.pack('<fff',30,40,50))
    commands[:] = [(16,3,'5I',(57,8,9,255,1))]
    tick(wing['id'])
    assert snapshots[-1][44] == 1 and struct.unpack_from('<4I',snapshots[-1],140) == (57,8,9,3)
    assert pos() == (30,40,50) and g.get(status+880) == 50
    g.put(pstatus+23744,10)
    g.put(pstatus+880,10)
    tick(wing['id'])
    assert g.get(status+880) == 50
    commands.clear()
    tick(wing['id'])
    assert snapshots[-1][12] & 2
    print('Roster: Palico tracking, release, parent following, HP mirror and changed revision rejected')

    # Execute GU's actual reserve queue and native area-request checks, not a spawn stub.
    g.put(0x1885b58,players)
    g.put(roster+28,actor)
    g.put(actor+46585,1)
    g.put(actor+30290,1)
    g.cpu.mem_write(status+416,b'\1')
    g.put(status+438,7)
    vt = g.alloc(160)
    g.put(vt+136,g.alloc(4))
    g.stub(g.get(vt+136),lambda *_: 1)
    for target in (actor,parent):
        g.put(target,vt)
    for ptr in (scene+73,actor+4180,hunter+4180,parent+4180):
        g.cpu.mem_write(ptr,b'\1')
    routes = g.alloc(16)
    g.put(parent+30244,routes)
    g.put(routes+8,1<<4)
    row = roster+4624
    g.cpu.mem_write(row+4,struct.pack('<HH6B',4119,42,1,0,2,1,0,1))
    def request(*ops):
        commands[:] = ops
        tick(wing['id'])
        commands.clear()
        tick(wing['id'])
        return struct.unpack_from('<I',snapshots[-1],12)[0] & 1792
    summon = (21,0,'3I',(4119,2,2))
    route = (22,3,'4I',(57,8,10,4))
    assert request(summon) == 0 and g.cpu.mem_read(row+11,1)[0] == 1  # ordinary wave, not a summon
    g.cpu.mem_write(row+15,b'\3')
    g.cpu.mem_write(network+1598,b'\1')
    assert request(summon,route) == 0 and not g.get(pstatus+24004)
    g.cpu.mem_write(network+1598,b'\0')
    assert request((21,0,'3I',(4119,1,2)),(22,3,'4I',(57,8,9,4))) == 0  # wrong type + revision
    assert request((22,3,'4I',(57,8,10,3))) == 0  # not in the target's MTD mask
    g.put(roster+28+4*4,parent)
    assert request(route) == 0  # GU chooses by species, so two possible matches are unsafe
    g.put(roster+28+4*4,0)
    assert request(summon,route) == 768
    assert g.half(pstatus+24004) == 0x0401 and g.cpu.mem_read(row+11,1)[0] == 2
    assert struct.unpack('<HHH6B',g.cpu.mem_read(roster+80,12)) == (7,42,4119,2,255,1,9,1,255)
    g.cpu.mem_write(row+11,b'\1')
    assert request(summon,route) == 0 and not g.cpu.mem_read(roster+138,1)[0]
    g.cpu.mem_write(roster+80,bytes(48))
    # A synthetic spawned child; only its actual summoner can select the GU retirement action.
    child, child_status = g.alloc(0x10000), g.alloc(0x8000)
    g.put(roster+32,child)
    for off,value in [(0,vt),(5160,child_status),(240,clip),(46576,4119),(46585,1),(30290,1),
                      (4180,1),(29664,3),(29728,1)]:
        g.put(child+off,value)
    for off,value in [(416,1),(438,42),(880,50),(884,50),(23735,3),(23744,3),(23752,8)]:
        g.put(child_status+off,value)
    leave = (23,1,'3I',(4119,42,3))
    g.put(0x188ae38,g.alloc(3600))
    replace(g,0x49694,lambda *_: 0)
    assert request(leave) == 0 and g.half(child+29664) == 3
    g.put(child_status+23752,7)
    assert request((21,0,'3I',(4119,2,1))) == 0 and not g.cpu.mem_read(roster+90,1)[0]  # at quota
    g.cpu.mem_write(row,bytes(76))
    assert request((23,1,'3I',(4119,42,2))) == 0
    assert request(leave) == 1024 and g.half(child+29664) == 0xff0c
    assert request(leave) == 0
    g.cpu.mem_write(child_status+417,b'\1')  # second phase, no exit animation on the fixture
    g.run(0xa6bb8,child)
    assert g.cpu.mem_read(child_status+23745,1)[0] == 4 and g.get(child_status+880) == 50
    g.put(roster+32,0)
    g.put(0x188ae38,0)
    print('GU summon withdrawal: parent, revision, repeated exit and native nonlethal retirement passed')
    for ptr in (scene+73,actor+4180,hunter+4180,parent+4180):
        g.cpu.mem_write(ptr,b'\0')
    g.put(pstatus+24004,0)
    g.put(roster+28,0)
    g.put(0x1885b58,0)
    print('GU solo reserve and route: native queue, MTD, online, stale, ambiguous and duplicate guards passed')

    # Only matching local controllers may relay settled loss. Never replay accepted hits.
    g.put(pstatus+884,100)
    g.put(pstatus+880,80)
    g.put(pstatus+896,0x3e800000)
    for off,value in [(46576,wing['id']), (46580,wing['id']), (29664,3 | 128 << 8), (28,0x3f800000), (0xf04,clip)]:
        g.put(parent+off,value)
    commands[:] = [(11,0,'IffI',(0,0,0,42))]
    g.run(g.hooks[0xADB3C],parent)
    commands[:] = [(16,3,'5I',(wing['id'],8,10,255,2))]
    tick(wing['id'])
    assert g.get(status+880) == 80
    g.run(g.hooks[0x9D6F8], actor, 3, 60, 0)
    assert g.get(pstatus+880) == 80
    g.run(g.hooks[0x97ddc],actor)
    assert g.get(status+880) == g.get(pstatus+880) == 42, (g.get(status+880),g.get(pstatus+880))
    assert g.get(pstatus+896) == g.get(status+896) == 0x3e800000
    g.put(pstatus+880,72)
    tick(wing['id'])
    assert g.get(status+880) == 72
    g.put(pstatus+23744,11)
    g.run(g.hooks[0x97ddc],actor)
    assert g.get(status+880) == 25 and g.get(pstatus+880) == 72
    commands.clear()
    tick(wing['id'])
    print('Linked health: only settled loss relayed once, parent floor and recycled roster slot protected')

    cam = g.alloc(3000)
    g.put(cam,0x1730d0c)
    g.put(cam+152,1)
    g.put(cam+2140,hunter)
    g.put(cam+60,0x42700000)  # ordinary 60-degree orbit
    g.cpu.mem_write(cam+64,struct.pack('<3f',0,10,100))
    for hook in (0x26e64, 0x21a90):
        replace(g, g.trampolines.get(hook,hook),lambda *_: 1)
    def orbit():
        g.run(g.hooks[0x26e64],cam,3)
        return struct.unpack('<f',g.cpu.mem_read(cam+60,4))[0]
    commands[:] = [(19,0,'4f',(1,20,45,200))]
    x,y,z=pos()
    tick(wing['id'])
    g.put(0x1885b58,players)
    g.put(cam+368,1)
    assert orbit() == 60  # GU special camera takes precedence
    g.put(cam+368,0)
    assert orbit() == 45
    assert struct.unpack('<3f',g.cpu.mem_read(cam+96,12)) == (x,y+20,z)
    assert struct.unpack('<3f',g.cpu.mem_read(cam+64,12)) == (x,10,z+200)
    g.run(g.hooks[0x21a90],cam)
    g.put(0x1885b58,0)
    commands.clear()
    tick(wing['id'])
    g.put(0x1885b58,players)
    assert orbit() == 60
    g.put(0x1885b58,0)
    print('Quest camera: same-area focus, projection restore and special camera guard passed')

    breaks = []
    g.put(desc+16,71)
    g.put(0x18977a0, manager)
    replace(g, 0x4fffd4, lambda *_: 0)
    replace(g, 0x501104, lambda *_: int(bool(breaks)))
    replace(g, 0x500e9c, lambda *_: desc)
    replace(g, 0x501ec0, lambda manager, area, obj, _: breaks.append((manager,area,obj)))
    for expected_map in (72,71,71,71):
        commands[:] = [(17,3,'I',(expected_map,))]
        tick(wing['id'])
    assert [w[12]&64 for w in snapshots[-4:]] == [0,0,64,0], (breaks,[w[12] for w in snapshots[-4:]])
    assert breaks == [(manager,0,3)]
    g.put(0x18977a0,0)
    commands.clear()
    print('Stage: wrong map and repeated destruction suppressed, success reported once')
    g.put(0x188ca48,0)
    g.put(0x1885468,0)

    # Bind an HDE/HTS pair and exercise a live attack against the animated + drawn joint.
    vt, mat, mapping, hde, rows, group = [g.alloc(256) for _ in range(6)]
    g.put(actor,vt)
    g.put(actor+1172,mat)
    g.put(actor+1176,mapping)
    g.put(actor+1168,1)
    g.put(vt+208,g.alloc(4))
    g.stub(g.get(vt+208),lambda *_:mat)
    g.cpu.mem_write(mat, struct.pack('<16f',1,0,0,0,0,1,0,0,0,0,1,0,12,5,4,1))
    g.put(actor+0x75d4,hde)
    g.put(actor+0x75dc,hde)
    g.put(hde+100,group)
    g.put(hde+104,rows)
    g.put(group+4,1)
    g.put(group+8,rows)
    g.put(rows,rows+64)
    replace(g,0x70ffc,lambda *_:rows)
    replace(g,0x7105c,lambda *_:hde)
    replace(g,0x16a4e4,lambda *_:group)
    def init_contact(hit, _, who, row):
        g.put(hit+12,who)
        g.cpu.mem_write(hit+5,b'\x01')
    replace(g,0x168be8,init_contact)
    commands[:] = [(2,0,'4I11fI',(16,0,0,0, 1,0,0, 2,0,0, 0,0,0, 5,8,17)),
                   (5,17,'9f',(10,0,0, 0,0,0, 3,1,1))]
    tick(wing['id'])
    commands.clear()
    tick(wing['id'])
    assert shapes[-1][5] == 1 and shapes[-1][7:13] == (25,5,4,28,5,4), shapes[-1]
    g.cpu.mem_write(mapping+17,b'\xff')
    tick(wing['id'])
    assert shapes[-1][7:13] == (13,5,4,14,5,4), shapes[-1]
    tick(wing['id'])
    assert shapes[-1][5] == 6
    print('Joint hitbox: HDE activation, transformed endpoints, one-frame bone edit and unbinding passed')

    g.put(roster+28,actor)
    g.put(actor+46585,1)
    g.put(actor+30290,1)
    g.put(status+416,1)
    g.put(actor+1172,mat-16)
    g.cpu.mem_write(mapping+17,b'\0')
    def joint_x():
        return struct.unpack('<f', g.cpu.mem_read(mat+48,4))[0]
    seen = []
    replace(g, g.trampolines.get(0x16abac,0x16abac), lambda *_: seen.append(joint_x()) or 7)
    for kind in (18,5):
        commands[:] = [(kind,17,'9f',(10,0,0, 0,0,0, 3,1,1))]
        tick(wing['id'])
        assert g.run(g.hooks[0x16abac],manager) == 7
        assert joint_x() == 12
    assert seen == [22,12], seen
    print('Hurt pass: opted-in joint scoped to native collision; visual BONE leaves it alone')

    # Send using the built-in CommonLarge extension, then replay on a non-owner.
    g.put(status+424,8)
    g.put(status+438,7)
    g.put(status+23744,1)
    g.put(actor+29732,2)
    packet, data, network, process = [g.alloc(256) for _ in range(4)]
    g.cpu.mem_write(data,struct.pack('<4BHBB',0,2,0,1,7,1,0))
    g.put(data+107,3)
    g.put(data+69,128)
    for addr in (0x1eb1e8,0x1f51f4,0xcc154):
        replace(g,g.trampolines.get(addr,addr),lambda *_:1)
    g.run(g.hooks[0x1eb1e8], packet, data)
    assert bytes(g.cpu.mem_read(packet+152,2)) == b'R1'
    g.cpu.mem_write(data+134,bytes(g.cpu.mem_read(packet+152,18)))
    g.put(0x18843f0,network)
    g.put(process+16,1)
    g.put(process+36,1)
    replace(g,0x227b3c,lambda *_:process)
    replace(g,0x49694,lambda *_:2)
    sent = []
    replace(g,0x1f00f8,lambda _,ptr,*args: sent.append(bytes(g.cpu.mem_read(ptr,40))) or 1)
    g.put(status+416,1)
    g.put(status+84,420)
    # The live shot endpoint is compressed relative to the owner after takeoff.
    effects = []
    replica_move = 0
    x,y,z = pos()
    shot = (1,5,'4I12f',(0,0,0,0, x,y,z, 0,0,0, -4,3,20, 5,8,0))
    fly(1,(0,5,0),shot,(20,5,'2I',(3,81)))
    assert len(sent) == 2 and sent[-1][8:12] == b'MRS1', sent
    effect = sent[0]
    assert effect[23] == 0xa5, effect
    g.put(0x18843f0,0)
    g.put(actor+29728,0)
    g.put(status+84,0)
    mode(0)
    g.put(packet,0x1741604)
    callbacks = len(snapshots)
    def deliver(raw,source=2):
        g.cpu.mem_write(packet+8,raw)
        g.run(g.hooks[0x1f51f4],0,packet,1,source)
        tick(wing['id'])
        assert callbacks == len(snapshots)
    deliver(effect,1)
    deliver(effect)
    assert not effects
    deliver(sent[-1],1)
    for off, val in ((18,74),(22,17),(24,0x7fc00000),(6,2)):
        bad = bytearray(sent[-1])
        struct.pack_into('<I' if off == 24 else '<B',bad,off,val)
        deliver(bytes(bad))
    # The right pose with the wrong (previous owner) action sequence must wait.
    deliver(sent[-1])
    assert not g.get(status+84) and not g.half(status+442)
    assert g.run(g.hooks[0xcc154],actor,data,2) == 1
    assert g.run(g.hooks[0xcc154],actor,data,2) == 0
    deliver(sent[-1])
    assert g.get(status+84) == 420 and g.half(status+442)&1
    deliver(effect)
    assert effects == [(5,255,5,0,255,3,81,x-4,y+3,z+20)], effects
    assert pos() == (x,y+5,z)
    print('Replica: opt-in read-only phase, state and projectile snapshot, delivery and dedup passed')
    g.put(status+84,1)
    deliver(sent[-1])
    assert g.get(status+84) == 1
    # A later pose waits for entry two. Unloading drops it without reopening the replay window.
    waiting = bytearray(sent[-1])
    struct.pack_into('<H',waiting,16,2)
    struct.pack_into('<H',waiting,30,2)
    deliver(bytes(waiting))
    g.put(actor+240,0)
    tick(wing['id'])
    g.put(actor+240,clip)
    g.cpu.mem_write(data+136,struct.pack('<H',2))
    assert g.run(g.hooks[0xcc154],actor,data,2) == 1
    deliver(bytes(waiting))
    assert g.get(status+84) == 1
    print('Replica: owner snapshot, remote flight/yaw, wrong member/version/clip, NaN, revision and duplicate rejected')

    # Logical 1023 uses physical FE. Neither its high bits nor flight may corrupt the effect tag.
    g.put(actor+29728,1)
    choice = 1023
    commands.clear()
    tick(wing['id'])
    choice = 0xffffffff
    assert g.half(actor+29664) == 3 | 254 << 8
    sent.clear()
    g.put(0x18843f0,network)
    g.put(status+84,421)
    fly(1,(0,5,0),(20,255,'2I',(4,82)))
    state_only, pose = sent
    assert state_only[22:24] == b'\xff\xd0' and pose[22:24] == b'\xff\x61'
    g.put(0x18843f0,0)
    g.put(actor+29728,0)
    g.put(status+84,0)
    mode(0)
    callbacks, replica_move = len(snapshots), 1023
    deliver(pose)
    deliver(state_only)
    assert g.get(status+84) == 421 and g.half(status+442)&1
    assert effects[-1][2:7] == (255,0,255,4,82)
    print('Replica: wide move 1023 preserved in pose and state-only snapshot')
    g.put(actor+29728,1)
    g.put(0x1851fe0,0)

    # Preserve the lethal settlement even if GU defers the death group for a tick.
    g.put(status+896,0)
    commands.clear()
    tick(wing['id'])
    before = g.get(status+880)
    g.run(g.hooks[0x97ddc], actor)
    tick(wing['id'])
    g.put(actor+29664,11)
    commands[:] = [(11,0,'I',(99,))]
    tick(wing['id'])
    assert before and not g.get(status+880)
    assert struct.unpack_from('<4I', snapshots[-1], 620) == (4,255,255,before)
    print('Lethal settlement reaches the read-only terminal world snapshot')

    mode(0)
    g.put(status+880,100)
    g.put(actor+29664, 3 | 128 << 8)
    g.cpu.mem_write(status+64,bytes(12))
    graph = dict(id=0xa3a, name='Air', resource_template=57, controller=dict(initial=0, slain=3, air_reaction=4, air_slain=5, moves=[
        dict(id=0,clip=1,next=0,flight=dict(mode=1,velocity=[0,10,0]),links=[dict(to=1,flying=True,blocked=False)]),
        dict(id=1,clip=2,next=2,flight=dict(mode=3)),
        dict(id=2,clip=1,next=2,flight=dict(mode=4,velocity=[0,-30,0]),links=[dict(to=0,flying=False,blocked=False)]),
        dict(id=3,clip=2,next=3,camera=dict(weight=1,fov=55)),
        dict(id=4,clip=1,next=0,flight=dict(mode=4,velocity=[0,-4,0])),
        dict(id=5,clip=2,next=5,flight=dict(mode=4,velocity=[0,-7,0]))]))
    send(json.dumps(dict(monsters=[graph])).encode())
    for step, (y,slot) in enumerate([(10,128),(20,129),(20,129),(20,130),(0,130),(0,128)]):
        g.cpu.mem_write(actor+1206,bytes([4 if step%2 else 0]))
        tick(graph['id'])
        assert pos()[1] == y and g.half(actor+29664) == 3 | slot << 8, (step,pos(),g.half(actor+29664))
    assert not g.half(status+442) & 1
    g.cpu.mem_write(actor+1206,b'\0')
    print('Declarative flight: takeoff, airborne links, hover and native landing without a callback passed')
    for group, descent in ((10,4), (11,7)):
        g.put(actor+29664, 3 | 128 << 8)
        tick(graph['id'])
        tick(graph['id'])
        assert pos()[1] == 20
        if group == 11:
            g.put(status+880,0)
            tick(graph['id'])  # GU has not entered group 11 yet
            assert pos()[1] == 20 and g.half(status+442) & 1
        g.put(actor+29664,group)
        for i in range(1, 1 + (20 + descent - 1) // descent):
            if i == 2:  # the falling clip ends well before touchdown
                g.cpu.mem_write(actor+1206,b'\x04')
                g.put(actor+28,0)
                tick(graph['id'])
                assert pos()[1] == 20-descent and g.half(status+442)&1
                g.put(actor+28,0x3f800000)
            tick(graph['id'])
            assert pos()[1] == max(0,20-i*descent) and (g.half(status+442) & 1) == (pos()[1] > 0)
            assert g.half(actor+29664) == group and g.cpu.mem_read(status+417,1)[0] != 255
        tick(graph['id'])
        if group == 10:
            assert g.half(actor+29664) == 3 | 128 << 8
        else:
            assert g.cpu.mem_read(status+417,1)[0] == 255
        g.cpu.mem_write(actor+1206,b'\0')
    g.put(status+880,100)
    g.put(actor+29664, 3 | 128 << 8)
    tick(graph['id'])
    g.put(actor+29664,10)
    known_floor = False
    tick(graph['id'])
    g.cpu.mem_write(actor+1206,b'\x04')
    g.put(actor+28,0x41000000)  # eight scene frames a tick
    for _ in range(37):
        tick(graph['id'])
    assert g.half(status+442)&1 and g.half(actor+29664) == 10
    tick(graph['id'])
    assert not g.half(status+442)&1 and g.half(actor+29664) == 3 | 128 << 8
    g.cpu.mem_write(actor+1206,b'\0')
    g.put(actor+28,0x3f800000)
    known_floor = True
    print('Short air flinch and lethal clips: paused fall, landing before settlement and missing floor timeout passed')

    # No replacement species or CommonLarge graph: the original and a small selector
    # can only request native group-3 slots declared by their own owner.
    override = dict(monster_overrides=[dict(id=57, slots=[1], takeover=True), dict(id=0x1001, slots=[2])])
    send(json.dumps(override).encode(), 2)
    send(json.dumps(override).encode(), owner=2)
    send(json.dumps(override).encode(), 2, owner=2)
    def stock(owner, buf, size, _):
        if size == 500 and g.get(buf+16) & 128:
            return 0xffffffff
        assert owner == 2 and size == 6004
        g.put(buf+2084, 0)
        return choice
    replace(g, g.monster_callback, stock)
    for species, allowed in ((57,1), (0x1001,2)):
        g.put(actor+46580, species & 255)
        g.put(actor+46576, species)
        g.put(actor+29664, 3)
        choice = 127
        g.run(g.hooks[0xADB3C], actor)
        assert g.half(actor+29664) == 3
        choice = allowed
        g.run(g.hooks[0xADB3C], actor)
        assert g.half(actor+29664) == 3 | allowed << 8
        g.run(g.hooks[0x76154],actor,3,4,0)
        assert g.half(actor+29664) == 3 | (allowed if species == 57 else 4) << 8
        g.run(g.hooks[0x76154],actor,3,4,1)
        assert g.half(actor+29664) == 3 | 4 << 8
        g.put(actor+29664,0xff0c)
        g.run(g.hooks[0xADB3C], actor)
        assert g.half(actor+29664) == 0xff0c  # never redirect a native withdrawal
        mode(1)  # a stock flight is not ours to cancel
        g.put(actor+29664, 10)
        g.run(g.hooks[0xADB3C], actor)
        assert g.half(actor+29664) == 10 and g.half(status+442)&1
        mode(0)
    print('Stock override: native and small selectors, conflicts, action allowlist and reaction guard passed')


def tables(g, send):
    items = api_for(g, b'mhgu::ItemRegistry', b'ITM1')
    assert all(g.run(g.get(items+8), item) for item in (5301, 5302))
    maps = api_for(g, b'mhgu::Stage', b'STG2')
    assert g.run(g.get(maps+4), 71)
    species = g.get(api_for(g, b'mhgu::MonsterRegistryV1', b'MGR1'))
    assert all(g.run(g.get(species+8), i) for i in (0xb39, 0xc39))
    desc, quest = g.alloc(128), g.alloc(200)
    g.put(quest+164, desc)
    g.put(desc+44, 2)
    rewards = g.run(0x3a3874, quest, 0xc39)
    assert struct.pack('<BBH', 100, 2, 5302) in g.cpu.mem_read(rewards, 468)
    for bad in [dict(icons=[dict(slot=202, path='conflict')]), dict(resources=[dict(kind='tex', path='..')]),
                dict(monsters=[dict(id=0xd39, name='bad', template=57, resources=[dict(slot=36,path='bad')])]),
                dict(rewards=[dict(species=0xc39, rank=2, groups=[dict(condition='capture',entries=[dict(item=1,quantity=1,weight=100)])])])]:
        send(json.dumps(bad).encode(), 2)
    manager = g.alloc(256)
    assert g.run(0x3B9B60, manager, 11000021) == 1
    assert g.run(0x3B9CCC, manager, 11000021) == 0
    from verify_equipment_registry import AMULET_DATA_FNS, AMULET_SKILL_FNS, AMULET_SLOT_FNS
    send(b'{"amulets":{"tiers":[{"id":15,"name":"Duplicate","details":"Tier"}]}}', 2)
    send(b'{"amulets":{"slot_pools":[{"pool":1,"probs":[1,10,30,60]}]}}', 2)
    send(b'{"effect_presets":{"test:spark":{"template":"another"}}}', 2)
    send(b'{"weapons":[{"weapon":0,"equipments":[{"id":31011,"id":31012,"name":"Bad","details":"Bad","levels":[{"attack":5}]}]}]}', 2)
    tables = g.alloc(1024)
    tier = make_table_obj(g, AMULET_DATA_FNS, 11)
    skills = make_table_obj(g, AMULET_SKILL_FNS, 3)
    slots = make_table_obj(g, AMULET_SLOT_FNS, 2)
    for index, table in ((62, tier), (125, skills), (129, slots)):
        g.put(tables+index*4, table)
    replace(g, g.trampolines[0x13C630], lambda *_: 1)
    g.run(0x13C630, tables)
    assert g.get(tier+100) == 16 and g.get(g.get(tier+108)+15*16+8) == 7777
    assert g.get(skills+100) == 4 and struct.unpack('<Hbb', g.cpu.mem_read(g.get(skills+108)+28, 4)) == (42, 3, 10)
    assert g.get(slots+100) == 3 and g.cpu.mem_read(g.get(slots+108)+20, 4) == bytes([10,30,40,20])
    print('Typed weapon keys, custom amulet tier, skill/slot pools and preset conflicts passed')
    armor = make_table_obj(g, ARMOR_SERIES_FNS, 1287)
    g.stub(g.trampolines[0x129958], lambda *_: 1)
    assert g.run(0x129958, armor, g.alloc(16)) == 1
    assert g.get(armor+100) == 1402 and g.half(g.get(armor+108)+1401*140+16) == 1
    api = api_for(g, b'mhgu::WeaponRegistryV9', b'WPN9')
    for wid, level, attack in [(31001, 0, 82), (31001, 1, 92), (31002, 0, 110), (31003, 0, 110), (32001, 0, 91)]:
        assert g.half(g.run(g.get(api+28), wid, level)) == attack
    clash = dict(id=31004, model_id=1, name='bad', details='bad', levels=[dict(attack=1)],
                 icon_slot=201, icon='GUI\\other')
    send(json.dumps(dict(weapons=[dict(weapon=0, equipments=[clash])])).encode(), 2)
    assert not g.run(g.get(api+28), 31004, 0)
    control = dict(id=60003, weapon=1, art_slots=1, input='swap_x_a')
    binding = dict(id=60003, weapon=1, art_slots=1, name='Existing', details='', controller='registered')
    send(json.dumps(dict(controllers=[control], styles=[dict(binding, art_slots=2)])).encode(), 2)
    send(json.dumps(dict(controllers=[control, control], styles=[binding])).encode(), 2)
    linked = json.dumps(dict(controllers=[control], styles=[binding])).encode()
    send(linked)
    send(linked, 2)
    print('Registered controller binding, slot mismatch and duplicate checks passed')
    print('Items, armor load, stage, variant, quest classification, high-ID weapons and rejection paths passed')


# Equipment-box fixture adapted from mhgu-mods verify_menu.py (runtime/gu/LICENSE-MIT).
def setup_style_box(g):
    actor, _, remote = hunters(g)
    eq = g.run(0x275A30, g.get(0x1885B58))
    g.put(actor + 5060, eq)
    g.cpu.mem_write(eq + 1241, b"\x05")
    network = g.alloc(0x16280)
    g.put(0x18843F0, network)
    ui, panel, info, widgets = [g.alloc(256) for _ in range(4)]
    pad = g.alloc(28000)
    g.put(0x188C670, pad)
    noop = g.alloc(4)
    g.stub(noop, lambda *_: 0)
    vt = g.alloc(128)
    for i in (24, 28, 32, 96):
        g.put(vt + i, noop)
    for p in (widgets, info):
        g.put(p, vt)
    for offset in (12, 48, 84):
        g.run(0x54ED74, ui + offset)
    g.put(panel + 76, g.alloc(160))
    g.put(panel + 88, widgets)
    g.put(widgets + 92, 8)
    g.put(widgets + 112, 0x16398B4)
    g.put(widgets + 120, 2)
    labels, marks, visible = {}, {}, {}

    def label(obj, widget, part, p):
        labels[obj, widget, part] = g.string(p)

    for addr in (0x56EA08, 0x56E808):
        g.stub(addr, label)
    g.stub(0x54533C, lambda _, w, on, _2: visible.update({w: on}))
    g.stub(0x56E530, lambda p, w, part, on: marks.update({(p, w, part): on}))
    # GUI rendering, message catalog, sound, networking, art inventory and actor rebuild are boundaries.
    # The box init, native cursor navigation, yes/no dialog and stock equipment writes run unchanged.
    msg = g.alloc(16)
    g.cpu.mem_write(msg, b"GU text\0")
    for addr in (0x55BC4C, 0x55BC7C):
        g.stub(addr, lambda *_: msg)
    for addr in (
        0x54AAE4,
        0x56DE60,
        0x56DFAC,
        0x6398F4,
        0x56E7B8,
        0x56E528,
        0x570468,
        0x638D34,
        0x638390,
        0x639130,
        0x524040,
        0x4EEB78,
        0x4EEC94,
        0x638730,
        0x638424,
        0x56E538,
        0x56E5A8,
        g.get(0x1749A88 + 352),
    ):
        g.stub(addr, lambda *_: 0)

    def open_box():
        g.run(g.hooks[MENU_OPEN], ui, panel, info, 1)

    def press(mask):
        g.put(pad + 27644, mask)
        g.run(g.hooks[MENU_UPDATE], ui)
        return g.get(ui + 128)

    def row():
        return g.run(0x557D78, ui + 12)

    return open_box, press, row, actor, remote, eq, ui, labels, widgets


def styles(g):
    open_box, press, row, actor, remote, eq, ui, labels, widgets, *_ = setup_style_box(g)
    _, selected = service(g)
    g.cpu.hook_del(g.traps.pop(0x524040))
    g.stub(0x524040, lambda player, art, *_: art in (1, 2, 3, 4, 5, 6, 11, 23))
    g.cpu.hook_del(g.traps.pop(0x54AAE4))  # build the real GU list, not just the cursor
    g.cpu.mem_write(eq+576, struct.pack('<4H', 1, 4, 5, 0))
    open_box()
    assert labels[widgets, 0x4f, 2] == 'Cross Grip' and labels[widgets, 0x4e, 2] == 'No Arts'
    for _ in range(3):
        press(DOWN)
    assert row() == 7 and press(A) == 2 and press(A) == 5
    assert g.run(selected, 0) == 60001
    assert bytes(g.cpu.mem_read(eq+576, 8)) == struct.pack('<4H', 1, 0, 0, 0)
    manager = g.get(0x1885B58)
    assert g.run(ART_CAPACITY, manager, 5) == 1 and g.run(COMPAT, manager, 0, 4) == 1
    g.run(0x557D90, ui+12, 1)
    assert press(A) == 6  # second art allowed even though Valor only has one
    assert press(0x1000) == 6  # X: GU's list of compatible, unlocked Arts
    assert g.get(ui+136) == 1
    assert g.get(ui+144) == 3 and g.half(ui+68) == 3
    assert struct.unpack('<3I', g.cpu.mem_read(g.get(ui+140), 12)) == (1, 2, 3)
    assert press(B) == 5
    g.run(0xE79B4, eq+4, 1, 2)
    g.run(0x557D90, ui+12, 2)
    assert press(A) == 5  # capacity exhausted
    g.stub(g.originals[ART_READY], lambda *_: 1)
    assert g.run(ART_READY, actor, 0) == 1
    g.stub(g.originals[PAD], lambda *_: 7)
    g.stub(0x65F8EC, lambda *_: 0)
    g.put(actor + 5068, 1)
    g.cpu.mem_write(actor + 10057, b'\x01')
    for flags, expected in ((0, (0x100, 0x20, 0x120, 0)), (64, (0x20, 0x100, 0x120, 0))):
        g.put(actor+5172, flags)
        g.cpu.mem_write(actor+5108, struct.pack('<4H', 0x20, 0x100, 0x120, 0))
        g.run(PAD, actor)
        assert struct.unpack('<4H', g.cpu.mem_read(actor+5108, 8)) == expected
    assert press(B) == 1 and row() == 7
    press(UP)
    assert row() == 6 and press(A) == 2 and press(A) == 5
    assert g.run(selected, 0) == 60002
    assert not g.get(eq+576) and press(A) == 5
    assert g.run(ART_READY, actor, 0) == 0 and g.run(ART_READY, remote, 0) == 1
    print('Style box, confirmation, controller, compatible list, capacity 2/0 and local-only ready passed')

    previous = g.files[SAVE]
    save_character(g, success=False)
    assert g.files[SAVE] == previous
    save_character(g)
    saved = g.files[SAVE]
    assert json.loads(saved)['data']['weapon_styles']['0']['selected'] == 60002
    g.files[SAVE] = b'corrupt'
    select_character(g, 0)
    save_character(g)
    assert g.files[SAVE] == b'corrupt'
    # Even successful new-character creation must not replace an unreadable sidecar.
    g.put(MANAGER + 56, 0)
    g.put(MANAGER + 60, 6)
    g.run(g.hooks[0x3E6434], MANAGER)
    assert g.get(MANAGER + 60) == 9 and g.files[SAVE] == b'corrupt'
    g.files[SAVE] = saved
    select_character(g, 0)
    assert g.run(selected, 0) == 60002
    print('Failed save, successful save/reload and damaged sidecar checks passed')


def invalid_moves(g, send):
    def reject(moves, arts=(), banks=()):
        style = dict(id=60001, name='Invalid', details='', weapon=0, controller='stock', art_slots=2,
                     moves=moves, hunter_arts=arts, motion_banks=banks)
        send(json.dumps(dict(styles=[style])).encode(), 2)
        assert g.logs[-1].startswith(('style 60001:', 'batch: unknown field `unknown`')), g.logs[-1]

    m = {'id': 1, 'button': 'x', 'motion': 5102, 'end': 40}
    h = dict(frame=5, duration=4, template=1, power=20)
    a = dict(id=1001, name='Private', cost=12, move_id=1)
    paid = {k: v for k, v in m.items() if k != 'button'}
    reject([m, m])
    reject([m, dict(m, id=2)])
    reject([dict(m, next=2)])
    reject([dict(m, next=2), dict(paid, id=2, next=1)])
    reject([dict(m, hits=[h, dict(h, frame=6)])])
    reject([dict(m, hits=[dict(h, frame=38)])])
    reject([dict(m, branches=[dict(button='a', move_id=1, **{'from': 0, 'to': 40})])])
    reject([paid])
    reject([m], [a])
    reject([paid, dict(m, id=2, next=1)], [a])
    reject([paid], [dict(a, id=190)])
    reject([paid], [dict(a, cost=0)])
    reject([paid], [a, a])
    reject([paid], [a, dict(a, id=1002)])
    reject([paid, dict(m, id=2, branches=[dict(button='b', move_id=1, **{'from': 1, 'to': 3})])], [a])
    reject([dict(m, motion=8001)])
    reject([dict(m, motion=8001)], banks=[r'player\mot\..\bad'])
    reject([dict(m, motion=8128)], banks=[r'player\mot\extra'])
    reject([dict(m, rate=0)])
    reject([dict(m, unknown=True)])
    reject([paid], [dict(a, sp=dict(template=0, cost=15))])
    reject([paid], [dict(a, sp=dict(template=1, cost=11))])
    reject([dict(m, air=dict(forward=8, vertical=2, gravity=0))])
    reject([dict(m, air=dict(forward=8, vertical=-2, gravity=1))])
    shot = dict(hts=r'player\hit\test_edge', origin=[0,0,0], velocity=[0,0,20], radius=8)
    for bad in (dict(radius=0), dict(hts=r'player\hit\..\bad'), dict(velocity=[0,0,0])):
        reject([dict(m, hits=[dict(h, projectile={**shot, **bad})])])
    reject([dict(m, hits=[dict(h, projectile=shot, secondary=True)])])


def invalid_smithy(send, demo):
    for invalid in ('missing', 'paid', 'free', 'duplicate', 'style', 'conflict', 'scale', 'slots', 'remote', 'jump', 'capacity', 'name', 'utf8', 'zero'):
        b = json.loads(demo)
        group, style = b['weapons'][0], b['styles'][0]
        weapon = group['equipments'][1]
        smith = weapon['smithy']
        ash = smith['ashes'][0]
        if invalid == 'capacity': smith['ashes'] = [dict(ash, id=i, name=str(i)) for i in range(1, 17)]
        if invalid == 'name': smith['ashes'].append(dict(ash, id=2))
        if invalid == 'utf8': ash['name'] = [255]
        if invalid == 'zero': ash['id'] = 0
        if invalid == 'missing': ash['move_id'] = 255
        if invalid == 'paid': ash['move_id'] = 3
        if invalid == 'free': ash['move_id'] = 1
        if invalid == 'duplicate': smith['ashes'].append(ash)
        if invalid == 'style': ash['style_id'] = 60002
        if invalid == 'conflict': style['moves'][0]['button'] = 'zr'
        if invalid == 'scale': smith['infusions'] = 'unknown'
        if invalid == 'slots': weapon['levels'].append(dict(attack=190, slots=0))
        if invalid == 'remote': group['weapon'] = style['weapon'] = 10
        if invalid == 'jump': style['moves'][0]['next'] = ash['move_id']
        send(json.dumps(b).encode(), 2)


def custom_moves(g, send):
    from verify_style import DISPATCH, WEAPON_DISPATCH, CHANGE_ACTION
    open_box, press, row, p, remote, eq, ui, labels, _ = setup_style_box(g)
    g.cpu.hook_del(g.traps.pop(0x524040))
    g.stub(0x524040, lambda player, art, *_: art == 1)
    g.cpu.mem_write(eq+576, struct.pack('<4H', 1, 0, 0, 0))
    open_box()
    panel, info = g.get(ui+4), g.get(ui+8)
    for _ in range(3):
        press(DOWN)
    assert row() == 7 and press(A) == 2 and press(A) == 5
    assert press(0x20) == 5 and g.half(eq+576) == 1  # cannot overwrite a retail art
    g.run(0x557D90, ui+12, 1)
    assert press(0x20) == 5
    assert labels[info, 2, 2] == 'Twin Arc' and '100' in labels[info, 3, 2]
    for table in (0x1639978, 0x163996c):
        assert labels[panel, g.get(table+4), 1] == 'Twin Arc'
    assert press(A) == press(A | B) == press(0x8000) == 5  # no retail selection or swap over this slot
    g.run(0x557D90, ui+12, 2)
    assert press(A) == press(0x20) == 5
    assert bytes(g.cpu.mem_read(eq+576, 8)) == struct.pack('<4H', 1, 0, 0, 0)
    save_character(g)
    saved = g.files[SAVE]
    assert json.loads(saved)['data']['weapon_styles']['0']['custom_arts'] == {'60001': [0, 1001, 0]}
    g.run(0x557D90, ui+12, 1)
    assert press(0x1000) == 5 and labels[info, 2, 2] == 'Relink'
    save_character(g)
    assert 'custom_arts' not in json.loads(g.files[SAVE])['data']['weapon_styles']['0']
    doc = json.loads(saved)
    slots = doc['data']['weapon_styles']['0']['custom_arts']['60001']
    for malformed in ([1001, 1001, 0], [0, 190, 0]):
        slots[:] = malformed
        bad = g.files[SAVE] = json.dumps(doc).encode()
        select_character(g, 0)
        save_character(g)
        assert g.files[SAVE] == bad
    slots[:] = [0, 1001, 2123]  # temporarily absent art outside current capacity
    g.files[SAVE] = json.dumps(doc).encode()
    select_character(g, 0)
    assert press(0x1000) == 5
    save_character(g)
    assert json.loads(g.files[SAVE])['data']['weapon_styles']['0']['custom_arts']['60001'] == [0, 0, 2123]
    g.files[SAVE] = saved
    select_character(g, 0)
    assert press(0x80) == 5 and press(A) == 5
    assert press(B) == 1
    press(UP)
    assert press(A) == 2 and press(A) == 5 and not g.get(eq+576)
    assert press(B) == 1
    press(DOWN)
    assert press(A) == 2 and press(A) == 5 and g.get(eq+576) == 1
    assert labels[panel, g.get(0x1639978+4), 1] == 'Twin Arc'
    print('Private art selection, mixed retail slots, capacity, clear, save/reload and style switch passed')

    # Synthetic LMT/HDP records. Keep GU's lookup, motion setter, action transition
    # and collision constructor; stub scene notifications, audio and the ground exit.
    def bank(clips):
        obj, header = g.alloc(112), g.alloc(8 + 256*4)
        g.put(obj+80, 1)
        g.put(obj+100, header)
        g.put(header+4, 256 << 16)
        for slot, frames in clips.items():
            clip = g.alloc(64)
            g.put(clip+8, frames)
            g.put(clip+12, 0xffffffff)
            g.put(clip+52, g.alloc(288))
            g.put(header+8+slot*4, clip)
        return obj

    for addr in (0x2AC690, 0x27C8F8, 0xE6890, 0x2827B4, 0x227B3C, 0x2F722C, 0x2C7E28,
                 0x282FD8, 0x2864C4, 0x2864D4, 0x65F8EC, g.originals[DISPATCH]):
        g.stub(addr, lambda *_: 0)
    for off in (408, 432, 604, 628, 896, 1012, 1356, 1780, 1792, 1796, 1732, 1744, 1748, 1736, 1740, 1724, 1120, 1812):
        g.stub(g.get(0x1749A88 + off), lambda *_: 0)
    g.stub(0x65FA04, lambda *_: 0x800)
    g.stub(0x27C664, lambda *_: 1)
    g.stub(0x13EFDC4, lambda dest, n, *_: g.cpu.mem_write(dest, bytes(n)))
    g.stub(0x16B920, lambda *_: 1)
    g.run(0x1687A8, p+12320)
    hdp, vt, rows = g.alloc(112), g.alloc(72), g.alloc(16+56*7)
    g.put(hdp, vt)
    g.put(vt+64, 0x270D8C)
    g.put(vt+68, 0x270D98)
    g.put(hdp+100, rows)
    g.put(hdp+104, rows+16)
    g.put(rows+8, 7)
    g.put(p+12696, hdp)
    g.put(p+12700, g.alloc(112))
    resources, methods, load, release = [g.alloc(n) for n in (256, 64, 4, 4)]
    g.put(0x2126A64, resources)
    g.put(resources, methods)
    g.put(methods+48, load)
    g.put(methods+60, release)
    g.stub(release, lambda *_: 0)
    extra = bank({2:25, 130:25})
    g.stub(load, lambda _, kind, path, flags: extra if g.string(path) == r'player\mot\extra' else 0)
    stock = bank({102:49, 103:53, 111:81})
    g.put(p+3844+5*4, stock)
    g.put(p+240, g.alloc(32))
    g.put(p+1188, 1)
    g.put(p+5068, 1)
    g.cpu.mem_write(p+5078, struct.pack('<H', 100))
    g.cpu.mem_write(p+10057, b'\x01')
    g.cpu.mem_write(p+1206, b'\x02')
    g.put(p+28, 0x3f800000)
    # Keep GU's own charge and readiness functions for the mixed loadout.
    for actor in (p, remote):
        g.cpu.mem_write(actor+10078, struct.pack('<3H', 300, 32767, 32767))

    def idle(*_):
        g.cpu.mem_write(p+9478, struct.pack('<3H', 1, 0, 0))
        g.cpu.mem_write(p+5, b'\1')

    def tick(frame=0, buttons=0, art=0):
        g.cpu.mem_write(p+1276, struct.pack('<2f', frame+1, frame))
        g.cpu.mem_write(p+5108, struct.pack('<4H', buttons, 0, buttons, 0))
        g.put(p+5180, 0)
        g.run(PAD, p)
        if art:
            g.run(0x285EA0, p, 63 + art)
        g.run(WEAPON_DISPATCH if g.half(p+9478) == 16 else DISPATCH, p)
        return g.half(p+9482)

    g.stub(0x2B6E5C, idle)
    idle()
    hit = p+12320
    assert tick(buttons=0x120) == 0x8001 and g.half(p+1204) == 0x566
    assert tick(9, 0x100) == 0x8001 and not g.half(hit+56)
    assert tick(11) == 0x8001 and g.half(hit+56) == 45
    assert struct.unpack('<f', g.cpu.mem_read(hit+96, 4))[0] == 3
    g.cpu.mem_write(hit+56, bytes(2))
    assert tick(11) == 0x8001 and not g.half(hit+56)  # no duplicate hit in hitstop
    assert tick(15, 0x100) == 0x8002 and g.half(p+1204) == 0x567
    assert g.get(p+5296) == 0x3f8ccccd  # 110%
    assert tick(12) == 0x8002 and g.half(hit+56) == 65
    assert tick(42) == 0 and g.half(p+9478) == 1
    assert not g.half(rows+16+5*56+4) and not g.half(rows+16+6*56+4)
    assert tick(buttons=0x120) == 0x8001
    g.run(CHANGE_ACTION, p, 64, 1, 0)
    assert tick(11) == 1 and g.half(p+9478) == 64
    idle()
    print('Private action IDs, motion, timed HDP hits, hitstop, combo, recovery and interruption passed')

    # GU's status widget receives one private bar at the second slot offset.
    status = 0x64571C
    widget, layout, table, sharp, root, node, parts, front, back = [
        g.alloc(n) for n in (244, 688, 80, 228, 228, 228, 12, 228, 228)]
    g.put(widget+36, layout)
    g.put(layout+248, table)
    g.put(layout+664, 20)
    g.put(table+5*4, sharp)
    g.put(table+10*4, root)
    g.put(root+84, 3)
    g.put(table+18*4, node)
    g.put(node+212, 5)
    g.put(node+216, parts)
    for i, poly in enumerate((front, back), 1):
        g.put(parts+i*4, poly)
        g.put(poly, 0x178fc48)
    bars = {}
    g.stub(g.originals[status], lambda *_: 31)
    g.stub(0x666380, lambda *_: 1)
    g.stub(0x54501C, lambda *_: 18)
    g.stub(0xA38FFC, lambda *_: 3)
    g.stub(0x545BCC, lambda _, i, xy, _2: bars.update(pos=struct.unpack('<2f', g.cpu.mem_read(xy, 8))))
    g.stub(0x545D60, lambda *_: 0)
    g.stub(0xA4E214, lambda poly, size, *_: bars.update({poly: struct.unpack('<f', g.cpu.mem_read(size, 4))[0]}))
    g.stub(0xA4E074, lambda *_: 0)

    def meter():
        bars.clear()
        assert g.run(status, widget) == 31 and bars['pos'] == (75., 3.)
        return bars[front]

    def ready():
        return g.run(ART_READY, p, 1)

    network = g.get(0x18843F0)
    assert tick(buttons=0x120) == 0x8001
    g.cpu.mem_write(network+1598, b'\x01')
    assert tick(10) == 0 and tick(buttons=0x120) == 0
    g.run(CHANGE_ACTION, p, 16, 0x8001, 0)
    assert g.half(p+9482) == 0
    g.run(GAUGE, p, 100)
    assert not ready() and tick(art=2) == 0 and g.get(p+5180) == 2
    g.cpu.mem_write(network+1598, b'\x00')
    assert not ready()
    g.put(p+5172, 64)
    assert tick(buttons=0x120) == 0  # item picker owns input
    g.put(p+5172, 0)
    g.run(GAUGE, remote, 100)
    g.put(p+5068, 0)
    g.run(GAUGE, p, 100)
    g.put(p+5068, 1)
    g.run(GAUGE, p, 99)
    assert not ready() and tick(art=2) == 0 and 15 < meter() < 16
    g.run(GAUGE, p, 1)
    assert g.half(p+10072) == 200 and g.half(p+10074) == 0  # native gauge only for retail ID 1
    assert ready() and meter() == 16 and not g.run(ART_READY, remote, 1) and not g.run(ART_READY, p, 0)
    assert tick(buttons=0x120, art=1) == 0 and g.get(p+5180) == 1  # native command preserved
    g.put(p+3844+5*4, 0)
    assert tick(art=2) == 0 and ready()  # missing resource, no spend
    g.put(p+3844+5*4, stock)
    g.put(rows+8, 6)  # second HDP template is missing
    assert tick(art=2) == 0 and ready()
    g.put(rows+8, 7)
    assert tick(art=2) == 0x8003 and not ready() and g.half(p+1204) == 0x56f
    assert meter() == 0
    assert tick(12) == 0x8003 and g.half(hit+56) == 55
    assert tick(32) == 0x8003 and g.half(hit+56) == 120
    assert g.cpu.mem_read(hit+108, 1) == b'\x05' and g.cpu.mem_read(hit+86, 1) == b'\x0c'
    assert tick(60) == 0
    assert tick(art=2) == 0
    g.run(GAUGE, p, 120)
    assert g.half(p+10072) == 300 and g.run(ART_READY, p, 0)
    assert tick(buttons=0x120) == 0x8001 and tick(19, art=2) == 0x8001 and ready()
    g.put(p+10068, 1)
    assert tick(20) == 0x8003 and not ready() and g.get(p+10068) == 3
    assert tick(60) == 0
    g.run(GAUGE, p, 100)
    assert ready()
    select_character(g, 0)
    assert not ready()
    print('Offline gate, charge/HUD, retail input, missing resources, art cost, multi-hit, cancel, queue and reset passed')

    # A paid private action is not a legal ash target. Only the selected copy's
    # explicitly bound action can start when ZR is pressed.
    assert tick(buttons=0x800) == 0
    doc = json.loads(character_save({0: 60001}, equipment=31002))
    doc['version'] = 3
    doc['data']['equipment_box']['instances']['1']['parameters'] = {'custom': [1, 0, 4]}
    g.files[SAVE] = json.dumps(doc).encode()
    select_character(g, 0)
    g.put(p+5060, g.get(0x1885B58)+124)
    tick()
    g.put(p+5088, 0)
    assert tick(buttons=0x800) == 0
    g.cpu.mem_write(p+5088, struct.pack('<2f', 200, 900))
    g.put(p+4076, 0x4321)
    g.put(p+5280, 0x8000)
    assert tick(buttons=0x800) == 0x8004
    assert g.get(p+4076) == g.get(p+5280) == 0x4321
    assert struct.unpack('<f', g.cpu.mem_read(p+5088, 4))[0] == 110
    g.put(p+10092, 0)
    assert tick(24) == 0x8004 and g.half(hit+56) == 105
    assert g.get(p+10092) and struct.unpack('<f', g.cpu.mem_read(p+5088, 4))[0] == 110
    assert tick(48) == 0
    aim = [0x9000]
    replace(g, 0x27F5D0, lambda *_: aim[0])
    g.put(p+5136, 120)
    assert tick(buttons=0x120) == 0x8001 and g.get(p+4076) == 0x9000
    aim[0] = 0xf000
    assert tick(16, 0x100) == 0x8002 and g.get(p+4076) == 0xc000
    assert tick(42) == 0
    g.put(p+5136, 0)
    g.put(p+5060, eq)
    print('ZR ash, stamina cost, recovery deferral, neutral facing and 67.5-degree chain limit passed')

    # Another style shares the gauge hook, not the IDs, charge or selected slots.
    send(json.dumps({'styles': [{
        'id': 60004, 'weapon': 0, 'controller': 'stock', 'name': 'Alternate', 'details': '', 'art_slots': 3,
        'motion_banks': [r'player\mot\extra'],
        'moves': [{'id': 0, 'motion': 8002, 'start': 2, 'end': 20, 'replace': 19, 'next': 255},
                  {'id': 255, 'motion': 5102, 'end': 25}] +
                 [{'id': i, 'motion': 5102, 'end': 10} for i in (1, 2, 3)],
        'hunter_arts': [dict(id=art, name=str(art), cost=i*10, move_id=i,
                             sp=dict(template=1, cost=30) if i == 1 else None)
                        for i, art in enumerate((191, 1001, 65535), 1)]}]}).encode())
    g.files[SAVE] = character_save({0: 60004})
    select_character(g, 0)
    assert tick() == 0  # retire the previous controller before GU requests its first action
    g.put(eq+576, 0)
    open_box()
    assert row() == 6 and press(A) == 2 and press(A) == 5
    for i, art in enumerate((191, 1001, 65535)):
        g.run(0x557D90, ui+12, i)
        assert press(0x20) == 5 and labels[info, 2, 2] == str(art)
    assert press(B) == 1
    g.run(GAUGE, p, 20)
    assert [g.run(ART_READY, p, i) for i in range(3)] == [1, 1, 0]
    assert tick(art=1) == 0x8001 and tick(10) == 0
    assert [g.run(ART_READY, p, i) for i in range(3)] == [0, 1, 0]
    g.run(GAUGE, p, 10)
    assert tick(art=3) == 0x8003 and tick(10) == 0
    assert [g.run(ART_READY, p, i) for i in range(3)] == [1, 1, 0]
    print('Three custom slots, unique selection, independent costs and shared gauge hook passed')
    open_box()
    assert press(A) == 2 and press(A) == 5
    g.run(0x557D90, ui+12, 0)
    g.cpu.mem_write(eq+1241, b'\x00')
    assert g.cpu.mem_read(0x16398ac, 1)[0] == 1
    g.cpu.mem_write(eq+582, b'\x02')
    assert press(A) == 5
    save_character(g)
    assert 'custom_sp' not in json.loads(g.files[SAVE])['data']['weapon_styles']['0']
    g.cpu.mem_write(eq+582, b'\x00')
    assert press(A) == 5 and labels[panel, g.get(0x1639978), 1] == 'SP 191'
    save_character(g)
    state = json.loads(g.files[SAVE])
    assert state['data']['weapon_styles']['0']['custom_sp'] == {'60004': 1}
    # Keep a second saved SP preference even while its template is unavailable.
    state['data']['weapon_styles']['0']['custom_sp']['60004'] = 3
    g.files[SAVE] = json.dumps(state).encode()
    select_character(g, 0)
    assert press(A) == 5
    save_character(g)
    assert json.loads(g.files[SAVE])['data']['weapon_styles']['0']['custom_sp'] == {'60004': 2}
    assert press(A) == 5
    assert press(B) == 1
    g.run(GAUGE, p, 29)
    assert not g.run(ART_READY, p, 0)
    g.run(GAUGE, p, 1)
    effect = []
    manager = g.get(0x1885b58)
    data = g.get(0x1896b98)
    g.put(0x1896b98, 0)
    assert tick(art=1) == 0 and g.run(ART_READY, p, 0)
    g.put(0x1896b98, data or g.alloc(16))
    replace(g, 0x4cf2d0, lambda db, template, *_: int(template == 1))
    replace(g, 0x278dd8, lambda *args: effect.append(args))
    g.cpu.mem_write(p+13031, b'\x03')
    assert tick(art=1) == 0x8001 and not g.run(ART_READY, p, 0)
    assert tick(5) == 0x8001 and tick(10) == 0
    assert effect == [(manager, g.cpu.mem_read(p+4180, 1)[0], 1, p)] and g.cpu.mem_read(p+10059, 1)[0] & 8
    g.put(0x1896b98, data)
    print('Private SP toggle, retail quota, save/reload, cost, unavailable template and single effect passed')
    g.cpu.mem_write(network+1598, b'\x01')
    g.run(CHANGE_ACTION, p, 16, 19, 0)
    assert g.half(p+9482) == 19  # no private replacement in a network session
    g.cpu.mem_write(network+1598, b'\x00')
    idle()
    for female in (0, 1):
        g.cpu.mem_write(eq+1240, bytes([female]))
        g.run(CHANGE_ACTION, p, 16, 19, 0)
        assert tick() == 0x8000 and g.half(p+1204) == 0xf02 + 128*female
        assert g.get(p+3844+15*4) == extra
        assert tick(20) == 0x80ff and g.half(p+1204) == 0x566
        assert tick(25) == 0
    g.run(CHANGE_ACTION, p, 16, 20, 0)
    assert g.half(p+9482) == 20
    print('Private bank, model variant, native replacement, auto chain and stock fallback passed')

    # Synthetic nine-row HTS, native group lookup, mapped joint and 1706A8 capsule writer.
    g.files[SAVE] = character_save({0: 60002})
    select_character(g, 0)
    idle()
    tick()
    hts, header, groups, group, shapes, methods = [g.alloc(n) for n in (128, 16, 4, 12, 36, 80)]
    g.put(hts, methods)
    g.put(methods+64, 0x16A4D8)
    g.put(methods+68, 0x16A4E4)
    g.put(hts+80, 1)
    g.put(hts+100, header)
    g.put(hts+104, groups)
    g.put(header+8, 1)
    g.put(groups, group)
    g.put(group+4, 9)
    g.put(group+8, shapes)
    for i in range(9):
        g.put(shapes+4*i, g.alloc(48))
    replace(g, load, lambda _, kind, path, flags: hts if g.string(path) == r'player\hit\test_edge' else 0)
    replace(g, 0x887660, lambda *_: 0)
    replace(g, 0x887648, lambda *_: 0)
    replace(g, g.trampolines[0x1696FC], lambda *_: 0)  # distinguish native fallback from expansion
    collision, matrices, joints = g.alloc(10400), g.alloc(320), g.alloc(256)
    g.put(0x1857830, collision)
    g.put(p+1172, matrices)
    g.put(p+1176, joints)
    g.put(p+4076, 0)
    g.cpu.mem_write(p+64, bytes(12))
    stock_shape = g.get(p+12700)

    def sample(frame, x=0, z=40, sn=0, cs=1):
        assert tick(frame) == 0x8005
        g.cpu.mem_write(matrices+16, struct.pack('<16f', cs,0,-sn,0, 0,1,0,0, sn,0,cs,0, x,0,z,1))
        g.put(collision+10288, 0)
        n = g.run(0x1696FC, hit)
        assert n == g.get(collision+10288) and n in (0, 9), n
        return [struct.unpack('<B3x7f', g.cpu.mem_read(collision+8240+32*i, 32)) for i in range(n)]

    assert tick(buttons=0x20) == 0x8005 and not sample(1)
    assert g.get(p+12700) == stock_shape and g.get(hit+132) == hts
    serial = g.half(hit+52)
    swept = sample(2, x=70)
    assert len(swept) == 9 and all(row[:2] == (2, 10) for row in swept), swept
    assert [round(row[2]) for row in swept[3:]] == [60, 50, 40, 30, 20, 10]
    assert not sample(2) and not sample(6)  # hitstop and seek
    swept = sample(7, sn=1, cs=0)
    assert len(swept) == 9 and all(0 < row[5] < 100 and 40 < row[7] < 140 for row in swept[3:])
    assert not sample(8, sn=-1, cs=0)  # half turn
    g.cpu.mem_write(p+4180, b'\x02')
    assert not sample(9)
    g.cpu.mem_write(p+64, struct.pack('<f', 101))
    assert not sample(10) and g.half(hit+52) == serial
    g.cpu.mem_write(p+64, bytes(12))
    assert sample(11)[3][2:] == (0, 0, 10, 0, 0, 40)
    g.cpu.mem_write(hit+52, struct.pack('<H', serial+1))
    assert not sample(12)  # reused contact
    assert sample(21, x=40)[3][5] == 10
    assert sample(31, x=30)[3][5] == 10
    g.put(collision+10288, 56)
    assert not g.run(0x1696FC, hit) and g.get(collision+10288) == 56
    assert tick(45) == 0
    g.put(group+4, 8)
    assert tick(buttons=0x20) == 0x8005 and not sample(1) and g.get(hit+132) == stock_shape
    print('Blade sweep, close range, serial, hitstop, seek, rotation, zone, teleport and HTS fallback passed')
    assert tick(45) == 0
    shot = dict(hts=r'player\hit\test_edge', origin=[0,60,5], velocity=[0,0,25], gravity=2, radius=8)
    send(json.dumps({'styles': [dict(id=60005, weapon=0, controller='stock', name='Flight', details='', sync=1,
        art_slots=0, moves=[
            dict(id=4, button='a', motion=5102, end=12, air=dict(forward=0, vertical=3, gravity=1), next=6,
                 branches=[dict(button='x', move_id=5, **{'from': 1, 'to': 4})]),
            dict(id=5, button='x', motion=5103, end=12, next=6,
                 air=dict(from_air=True, forward=0, vertical=-2, gravity=1)),
            dict(id=6, motion=5102, end=8),
            dict(id=7, button='x', motion=5103, end=4,
                 hits=[dict(frame=1, duration=6, template=5, power=66, projectile=shot)])])]}).encode())
    g.files[SAVE] = character_save({0: 60005})
    select_character(g, 0)
    idle()
    tick()
    land = []
    replace(g, 0x2A84D8, lambda actor, *_: land.append(actor) or 1)
    assert tick(buttons=0x100) == 0x8004 and g.cpu.mem_read(p+10057, 1)[0] & 64
    assert tick(1) == 0x8004
    height = struct.unpack('<f', g.cpu.mem_read(p+68, 4))[0]
    assert height > 0 and tick(1) == 0x8004 and height == struct.unpack('<f', g.cpu.mem_read(p+68, 4))[0]
    assert tick(2, 0x20) == 0x8005 and tick(1) == 0x8006
    assert land == [p] and not g.cpu.mem_read(p+10057, 1)[0] & 64 and tick(8) == 0
    g.cpu.mem_write(p+9478, struct.pack('<3H', 4, 0, 14))
    g.cpu.mem_write(p+10057, b'\x41')
    assert tick(buttons=0x20) == 0x8005 and tick(1) == 0x8006 and tick(8) == 0
    assert land == [p, p]
    print('Air launch, native integration, hitstop, air branch, fall input and landing follow-up passed')

    clock = g.alloc(112)
    g.put(0x2126764, clock)
    g.put(clock+104, 0x3f800000)
    g.cpu.mem_write(p+64, bytes(12))
    assert tick(buttons=0x20) == 0  # not a single-row HTS
    g.put(group+4, 1)
    replace(g, g.originals[0x16ABAC], lambda *_: 0)
    def advance():
        g.put(collision+8224, 0)
        g.put(collision+10288, 0)
        g.run(0x16ABAC, collision)
        return g.get(collision+8224)
    def fire():
        assert tick(buttons=0x20) == 0x8007 and not advance()
        assert tick(1) == tick(1) == 0x8007
        projectile = advance()
        assert projectile and projectile != hit and g.half(projectile+56) == 66 and not g.get(projectile+44)
        assert tick(4) == 0
        return projectile
    projectile = fire()
    assert g.run(0x1696FC, projectile) == 1
    capsule = struct.unpack('<B3x7f', g.cpu.mem_read(collision+8240, 32))
    assert capsule == (2, 8, 0, 60, 5, 0, 59, 30), capsule
    assert advance() == projectile and g.run(0x1696FC, projectile) == 1
    assert struct.unpack('<B3x7f', g.cpu.mem_read(collision+8240, 32)) == (2, 8, 0, 59, 30, 0, 56, 55)
    g.put(collision+10288, 64)
    assert not g.run(0x1696FC, projectile) and g.get(collision+10288) == 64
    g.put(projectile+176, 1)
    g.put(projectile+180, 1)
    assert not advance()
    projectile = fire()
    assert all(advance() == projectile for _ in range(5)) and not advance()
    projectile = fire()
    g.cpu.mem_write(p+4180, b'\x03')
    assert not advance()
    print('Independent projectile, swept capsule, gravity, full buffer, impact, expiry and zone change passed')

    # Build actual GU netPlData / netPlAction packets. Only the sender owns gameplay effects.
    packet, session, profile, process = (g.alloc(n) for n in (192, 128, 1472, 128))
    g.put(0x188CA48, session)
    g.put(session+28, 5)
    g.put(manager+32, remote)
    g.cpu.mem_write(remote+4177, b'\1')
    g.cpu.mem_write(remote+4180, b'\3')
    g.cpu.mem_write(remote+5078, struct.pack('<H', 100))
    g.cpu.mem_write(remote+10057, b'\1')
    g.put(remote+240, g.alloc(128))
    g.put(remote+3844+5*4, stock)
    g.put(remote+1188, 1)
    g.cpu.mem_write(remote+1206, b'\2')
    g.cpu.mem_write(network+1598, b'\1')
    for pc in (0x26E580, 0x4D31E8, 0x4D399C, 0x26FC24, 0x561F44, 0x2FFC1C, 0x2FF984,
               0xE174C, 0x2A2560, 0x2A264C, 0x2E9B7C, 0x280548):
        replace(g, pc, lambda *_: 0)
    for off in (164, 884, 1132, 348, 376, 508, 2020, 2024, 612, 1828, 1992):
        replace(g, g.get(0x1749A88 + off), lambda *_: 0)
    for pc in (0x2A2444, g.get(0x1749A88+136)):
        replace(g, pc, lambda *_: 1)
    replace(g, 0x26E600, lambda dst, src, *_: g.cpu.mem_write(dst, bytes(g.cpu.mem_read(src, 1376))))
    replace(g, 0x26FDE8, lambda obj, value, *_: g.put(obj+1288, value))
    replace(g, 0x26FDDC, lambda obj, *_: g.get(obj+1288))
    for pc in (0x13EFE3C, 0x13EFDD0, 0x13EFFC8):
        replace(g, pc, lambda dst, src, n, _: g.cpu.mem_write(dst, bytes(g.cpu.mem_read(src, n))))
    idle()
    assert tick(buttons=0x20) == 0x8007
    g.run(0x1FED90, packet, p, 0)
    flags = g.get(packet+16)
    assert flags >> 30 == 1 and (flags >> 20) & 255 == 7
    assert g.half(packet+54) == 1 and not g.half(packet+56)
    g.run(0x1FF308, packet, remote)
    assert g.half(remote+9482) == 0  # a bare weapon ID is not an advertisement
    g.put(profile+1400, 0x4D700000 | 60005 << 4)
    g.run(0x202894, process, profile, 1)
    g.put(packet+16, flags ^ 0xc0000000)
    g.run(0x1FF308, packet, remote)
    assert not g.half(remote+9482)
    g.put(packet+16, flags)
    g.run(0x1FF308, packet, remote)
    assert g.half(remote+9482) == 0x8007 and g.get(packet+16) == flags and g.half(packet+54) == 1
    g.run(WEAPON_DISPATCH, remote)
    assert g.half(remote+1204) == 0x567
    g.cpu.mem_write(remote+1280, struct.pack('<f', 2.))
    g.run(0x1FF308, packet, remote)
    g.run(WEAPON_DISPATCH, remote)
    assert g.get(remote+1280) == 0x40000000 and not advance() and not g.half(remote+12320+56)
    assert tick(1) == 0x8007 and advance()
    print('Online opt-in, retail fallback, advertised revision, packet restore, dedup and remote visual-only replay passed')


def workshop(g):
    api = api_for(g, b'mhgu::WeaponRegistryV9', b'WPN9')
    manager = g.alloc(40032)
    g.put(0x1885B58, manager)
    local = manager + 124
    g.stub(0x276278, lambda *_: 0)
    g.stub(0x275A30, lambda *_: local)
    g.put(local+28, 7 | (1 << 16))
    g.put(0x188C670, g.alloc(27704))
    wallet = g.get(0x1897F78)
    g.put(wallet+36, 5000)
    pouch, box, _ = setup_items(g)
    g.stub(0xB84114, lambda *_: 0)
    return api, local, wallet, pouch, box


def trade(g):
    api, _, wallet, pouch, box = workshop(g)
    out = g.alloc(8)
    for smith in (False, True):
        menu = Facility(g, smith)
        menu.connect()
        g.run(0x557D90, menu.cursor, 0)
        menu.press(0x1000)
        menu.press(A)

        assert menu.rows[0] == 'Workshop Edge'
        assert menu.rows[1] == 'Icon' and g.half(menu.header+16+24+4) == 201
        menu.press(A)
        menu.press(A)
        assert g.run(g.get(api+16), 2+int(smith), out) and g.half(out+4) == 31001
        menu.answer_equip(False)
        menu.press(B)
    assert g.get(wallet+36) < 5000 and g.half(pouch+28)+g.half(box+28) == 4
    menu.press(B)
    menu.open_upgrades()
    # Locked branch until the first instance reaches level 2.
    branch = menu.owner+11952
    assert (g.half(branch+6), g.half(branch+10), g.half(branch+12)) == (0x82, 2, 31002)
    before = g.get(wallet+36)
    for key in (A, A, A, 0):
        menu.press(key)
    assert g.run(g.get(api+16), 1, out) and (g.half(out+4), g.half(out+6)) == (31001, 1)
    assert g.get(wallet+36) < before and not g.get(pouch+30) and not g.get(box+30)
    for _ in range(6):
        if g.cpu.mem_read(menu.owner+4, 2) == bytes([7, 1]):
            break
        menu.press(B)
    g.put(box+34, (1 << 16) | 102)
    entries = g.get(g.get(0x18583A8)+28)
    g.cpu.mem_write(g.get(entries+108)+56*102+14, b'\x63')
    menu.press(A)
    assert g.half(branch+6) == 2
    assert g.half(menu.owner+10454) == 31002
    before = g.get(wallet+36)
    for key in (A, A, 0):
        menu.press(key)
    assert g.run(g.get(api+16), 1, out) and (g.half(out+4), g.half(out+6)) == (31002, 0)
    assert g.run(g.get(api+16), 2, out) and g.half(out+4) == 31001
    assert g.get(wallet+36) < before and not g.get(box+34)
    print('Shop, forge, upgrade, derivation, material and price deductions, sibling ID and private icon passed')


def smithy(g, send):
    _, local, wallet, _, _ = workshop(g)
    record = local + 24
    # Same base attack as Workshop Branch, but a light scale on a second rank page.
    light = dict(id=31004, name='Light', details='Light', model_id=1, smithy=dict(infusions='light'),
                 levels=[dict(attack=1)] * 32 + [dict(attack=110, sharpness_level=4, slots=2)])
    send(json.dumps(dict(weapons=[dict(weapon=0, equipments=[light])])).encode())

    def load(wid, inf, ash=0, jewels=None):
        doc = json.loads(character_save({}, equipment=wid, upgrade=32 if wid == 31004 else 0, jewels=jewels))
        if ash or inf:
            doc['version'] = 3
            doc['data']['equipment_box']['instances']['1']['parameters'] = {'custom': [ash, 0, inf]}
        g.files[SAVE] = json.dumps(doc).encode()
        select_character(g, 0)

    expected = [  # attack, affinity, sharpness, free sockets, element, heavy and light magnitudes
        (110, 0, 4, 2, 0, 0, 0), (125, -10, 2, 0, 0, 0, 0), (95, 30, 6, 2, 0, 0, 0),
        (100, 10, 5, 3, 0, 0, 0), (105, 5, 4, 0, 0, 0, 0),
        *((100, 0, 4, 2, e, 24, 18) for e in (1, 2, 3, 5, 4)),
        (100, 0, 4, 2, 6, 14, 11), (95, 0, 3, 1, 7, 11, 9),
        (95, 0, 3, 1, 8, 11, 9), (100, 0, 4, 2, 9, 14, 11),
    ]
    for wid in (31002, 31004):
        for inf, (atk, aff, sharp, slots, elem, heavy, fast) in enumerate(expected):
            load(wid, inf)
            mag = heavy if wid == 31002 else fast
            stats = tuple(g.run(g.hooks[pc], record, 0) for pc in
                          (0xDB7E0, 0xDB88C, 0xDB900, 0xDB66C, 0xDB984, 0xDBA5C))
            assert stats == (atk, aff & 0xffffffff, sharp, slots, elem, mag), (wid, inf, stats)
            base, row = [g.run(pc, 0, record) for pc in (0x13F03C, 0x13F0F0)]
            assert g.run(g.get(g.get(base)+216), base, 0) == row
            assert g.cpu.mem_read(base+21, 1)[0] == elem
            assert struct.unpack('<BhxbHB', g.cpu.mem_read(row+11, 8)) == (sharp, atk, aff, mag, slots)
    load(31002, 255)
    assert g.run(g.hooks[0xDB7E0], record) == 110
    print('All 14 heavy/light infusions, GU stat getters and rank-page vtables passed')

    # Inspect the outgoing copy only, before GU transport. Never put sidecar
    # parameters in the bowgun/kinsect union or advertise unshared stats.
    replace(g, 0x83EC90, lambda *_: 12345)
    sent = []
    replace(g, g.originals[0x202640], lambda _, copy, *_a: sent.append(bytes(g.cpu.mem_read(copy, 108))))
    for inf, ash, expected_id in ((0, 0, 31002), (4, 0, 0), (0, 1, 0)):
        load(31002, inf, ash)
        before = bytes(g.cpu.mem_read(local, 108))
        g.run(g.hooks[0x202640], 0, local, 0)
        copy = sent.pop()
        assert copy[40:64] == bytes(24) and copy[84:88] == b'WID2'
        assert struct.unpack_from('<H', copy, 94)[0] == expected_id
        assert g.cpu.mem_read(local, 108) == before
    print('Smithy parameters stay local and the outgoing GU carrier stays clean')

    from unicorn import UC_HOOK_CODE, arm_const as arm
    player, amounts = g.alloc(14000), []
    g.put(player, 0x1749A88)
    g.put(player+5060, local)
    # Inject a hit source, leaving both Relink gauge paths and the source latch active.
    def hit(cpu, *_):
        cpu.reg_write(arm.UC_ARM_REG_R0, player)
        cpu.reg_write(arm.UC_ARM_REG_R1, 100)
        cpu.reg_write(arm.UC_ARM_REG_PC, g.hooks[GAUGE])

    target = g.originals[0x1722C0]
    g.cpu.hook_add(UC_HOOK_CODE, hit, begin=target, end=target)
    for addr in (GAUGE, 0x11E3690):
        replace(g, g.originals[addr], lambda _, amt, *_a: amounts.append(amt) or 0)
    for inf, scaled in ((1, 100), (4, 120)):
        amounts.clear()
        load(31002, inf)
        g.run(g.hooks[0x1722C0], 0, 0, 0, 0, player)
        g.run(g.hooks[GAUGE], player, 100)
        for kind in (1, 6):
            g.run(g.hooks[0x11E3690], player, 100, kind)
        assert amounts == [scaled, 100, scaled, 100], amounts
    print('Magic only boosts hit and eligible Alchemy gauge gains')

    g.put(g.get(0x18583A8)+44, 1)
    jewel, returned, space = g.alloc(16), [], [0]
    g.put(jewel+4, 1)
    replace(g, 0x194230, lambda _, item, *_a: jewel if item == 2638 else 0)
    replace(g, 0x1999B4, lambda *_: 1)
    replace(g, 0x199934, lambda *_: space[0])
    replace(g, 0x1990DC, lambda _, item, n, *_a: returned.append((item, n)) or 1)

    def section(index):
        f = Facility(g, True)
        f.connect()
        f.press(B)
        f.open_upgrades()
        owner, panel = f.owner, g.alloc(112)
        g.put(g.get(owner+52)+25*4, panel)
        g.put(panel+84, owner+8036)
        labels = {}
        replace(g, 0x56EA08, lambda _, row, part, label: labels.update({row: g.string(label)}))
        replace(g, 0x560E90, lambda *_: 0)
        f.press(A)
        assert g.half(owner+4) == 0x1a07 and g.cpu.mem_read(panel+90, 4) == bytes([0, 1, 1, 0])
        assert [labels[i] for i in (18, 19, 20)] == ['强化武器', '战灰', '质变']
        for _ in range(index):
            f.press(DOWN)
        f.press(A)
        assert g.half(owner+4) == 0x1907 and not g.half(owner+8052)
        return f

    def commit(f, steps, params):
        for key in [DOWN]*steps + [A, A, 0]:
            f.press(key)
        save_character(g)
        doc = json.loads(g.files[SAVE])
        instance = doc['data']['equipment_box']['instances']['1']
        assert doc['version'] == (3 if params else 2) and instance.get('parameters', {}).get('custom') == params, doc
        assert not instance.get('decorations') and g.get(wallet+36) == 5000
        select_character(g, 0)

    load(31002, 3, 1, [2638]*3)
    f = section(2)
    assert f.rows[0] == '质变：厚重' and g.half(f.owner+10452) == 2 and not returned
    assert g.half(f.owner+10452+2*48) == 0x200  # already selected
    f.press(A)
    save_character(g)
    blocked = json.loads(g.files[SAVE])['data']['equipment_box']['instances']['1']
    assert not returned and blocked['decorations'] == [2638]*3 and blocked['parameters']['custom'] == [1, 0, 3]
    space[0] = 3
    commit(section(2), 0, [1, 0, 1])
    assert returned == [(2638, 1)]*3
    commit(section(1), 1, [0, 0, 1])
    f = section(2)
    f.press(RIGHT)
    assert f.rows[5] == '解除质变（标准）'
    f.press(B)
    assert g.half(f.owner+4) == 0x1a07 and not g.half(f.owner+8052)
    f.press(A)
    f.press(RIGHT)
    commit(f, 5, None)
    f = section(1)
    assert f.rows[0] == 'Anchor Cut'
    commit(f, 0, [1])
    # The picker reserves room for both headings and the two reset rows.
    ash_style = dict(id=60005, name='Limits', details='', weapon=0, controller='stock', art_slots=0,
                     moves=[dict(id=1, motion=5102, end=20)])
    ashes = [dict(id=i, name=str(i), style_id=60005, move_id=1) for i in range(1, 31)]
    caps = [dict(id=31005, name='Both', details='Both', model_id=1, levels=[dict(attack=100)],
                 smithy=dict(infusions='heavy', ashes=ashes[:15])),
            dict(id=31006, name='Ashes', details='Ashes', model_id=1, levels=[dict(attack=100)],
                 smithy=dict(ashes=ashes))]
    send(json.dumps(dict(styles=[ash_style], weapons=[dict(weapon=0, equipments=caps)])).encode())
    print('Smithy groups, paging, jewel return, ash limits, bind/unbind and V2/V3 save reload passed')

    # Keep GU's actual page builder and weapon detail handler; stub only the graphics.
    from verify_weapon_views import presentation
    from verify_weapon_catalogue import stub
    load(31002, 4, 1)
    panel, cursor, catalog, labels, numbers, _ = presentation(g)
    sharp = g.alloc(128)
    g.put(catalog+252, sharp)
    g.put(sharp+100, 200)
    g.put(sharp+108, g.alloc(200*32))
    g.put(0x1899220, g.alloc(64))
    g.put(0x1899458, g.alloc(64))
    for pc in (0x546AFC, 0x560F94, 0x13C208):
        stub(g, pc, lambda *_: 0)
    assert g.run(0x57EDAC, record, 0, 0x8048) == 2
    for i, page in enumerate((1, 5)):
        g.cpu.mem_write(cursor+13, bytes([i]))
        g.run(0x57F468, panel, record, 0, 0, 0, 0x10048, 0, 0)
        assert g.get(panel+248) == page
    assert numbers[2, 2] == 105, numbers
    assert labels[6, 1] == 'Workshop Branch\n质变：魔力（狩技积攒×1.2）\n战灰：Anchor Cut', labels
    print('GU detail pages display the selected infusion, adjusted attack and bound ash')


def grid(g):
    from verify_equipment_box import EquipmentGame
    from unicorn.arm_const import UC_ARM_REG_SP
    g.box, g.owner = g.alloc(0x40000), g.alloc(5000)
    g.put(0x1856FE8, g.box)
    g.put(g.owner+88, 2)
    g.put(g.owner+132, 4)
    g.stub(0xDDD48, lambda *_: 0)
    g.stub(0x525878, lambda *_: 0)
    g.stub(0x276278, lambda *_: 0)
    g.put(g.box+32, 7 | (1 << 16))
    doc = json.loads(character_save({}, equipment=31003))
    doc['data']['equipment_box']['positions'] = {'1': 1999}
    g.files[SAVE] = json.dumps(doc).encode()
    select_character(g, 0)
    record = EquipmentGame.in_grid(g, 0x14394C, 0, 19, 99)
    assert g.half(record+4) == 7
    owner = g.alloc(1024)
    g.stub(g.originals[0x72C7E0], lambda *_: 1)
    assert EquipmentGame.in_grid(g, 0x72C7E0, record, 0, first=owner)
    assert g.half(owner+894) == 201 and g.string(g.get(owner+900)) == 'Icon'
    drawn = []
    g.stub(0x56E6A8, lambda *args: drawn.append(g.get(g.cpu.reg_read(UC_ARM_REG_SP))))
    g.stub(0x56E6FC, lambda *_: 0)
    EquipmentGame.in_grid(g, 0x56EA38, 12, 101, record, 0, 0, first=owner)
    assert drawn == [201], drawn
    print('Box record and socket management header retain icon slot 201')

    # Old sidecars omit first-free positions. Sort across page 1/2, acquire
    # native gear without reopening the grid, then rebuild from both banks.
    weapons = {'1': {'equipment': 31002}, '2': {'equipment': 31001},
               '3': {'equipment': 31001, 'upgrade': 1}}
    doc['data']['equipment_box'] = dict(next_id=4, instances=weapons, equipped=3)
    g.files[SAVE] = json.dumps(doc).encode()
    for i in range(102):
        g.put(g.box+32+44*i, (7 if i < 98 else 1) | (i+1) << 16)
    select_character(g, 0)
    query = g.get(api_for(g, b'mhgu::EquipmentManagerV1', b'EQM1')+28)
    info = g.alloc(16)
    EquipmentGame.in_grid(g, 0x14935C, 0)
    EquipmentGame.in_grid(g, 0x1424EC, 0)
    for i in range(102, 105):
        assert g.run(0x1421B4, g.box, 0, 7, i+1) == i
    for _ in range(2):
        save_character(g)
        box = json.loads(g.files[SAVE])['data']['equipment_box']
        assert box['equipped'] == 3 and all(box['instances'][k] == v for k, v in weapons.items())
        assert [box['positions'][k] for k in ('3', '2', '1')] == [98, 99, 100], box
        select_character(g, 0)
        for i, wid in enumerate((31001, 31001, 31002), 98):
            row = EquipmentGame.in_grid(g, 0x143894, 0, i)
            assert EquipmentGame.in_grid(g, query, info, first=row) and g.half(info+4) == wid
            assert EquipmentGame.in_grid(g, g.hooks[0xDB028], first=row) == (2 if i == 98 else 1)
        for i in range(98, 105):
            assert EquipmentGame.in_grid(g, 0x143894, 0, i+3) == g.box+28+44*i
    print('Cross-page sorted weapons survive native acquisitions and two save/reload cycles')


if __name__ == '__main__':
    path = Path(sys.argv[3])
    import verify_style, verify_menu, verify_trade
    verify_style.api_for = verify_menu.api_for = verify_trade.api_for = api_for
    image = (ROOT / 'research/mhgu/main.elf').read_bytes()
    baseline = None
    for backend in ('lua', 'native', 'wasm'):
        files = [path / f'bridge-{backend}-{kind}.json' for kind in ('demo', 'rows')]
        batches = [f.read_bytes() for f in files]
        parsed = list(map(json.loads, batches))
        if baseline is None:
            baseline = parsed
            expected = set('items armor weapons amulets effect_presets trait_presets quests maps '
                           'monsters rewards icons resources styles controllers ports'.split())
            covered = {key for batch in parsed for key, rows in batch.items() if rows}
            assert covered == expected, covered ^ expected
        assert parsed == baseline, backend
        print(f'-- {backend} --')
        game, send = start(image, batches, mixed=True)
        tables(game, send)
        if backend == 'lua':
            weapon_ports(*start(image, batches, 0x1001))
            registration_tables(*start(image, batches))
            if names := os.environ.get('GU_REPLAY_PORTS'):
                optional_ports(*start(image, batches), names.split(','))
            controlled_species(*start(image, batches, mixed=True))
        styles(game)
        custom_moves(*start(image, batches))
        trade(start(image, batches, 31001)[0])
        smithy(*start(image, batches))
        grid(start(image, batches)[0])
