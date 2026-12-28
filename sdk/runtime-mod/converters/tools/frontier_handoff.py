"""Select only verified local compile tables, event sheets and quest banks. No NRO or build scripts."""
import hashlib
import zipfile

# The manifest itself is pinned, not trusted merely because it came with the files.
MANIFEST = 'cada9cab97f6e88e0232025f01451d3b2c1a88a377e7c2873f57a720a5bc1fc4'
SOURCES = {
    'hammer-extreme': ('大锤', 's4_runtime', '1-2-frontier-weapons'),
    'hunting-horn-extreme': ('狩猎笛', 'cn_runtime', 'frontier-extreme-horn'),
    'lance-extreme': ('长枪', 's4_runtime', '1-2-frontier-weapons'),
}
FOLDERS = {
    'jungle_ids.h': 's4_runtime/', 'particles.inc': 's4_runtime/', 's4_motion_ids.h': 's4_runtime/',
    'guard_layers.inc': 's4_runtime/fx/', 'curve_times.inc': 's4_runtime/fx/',
    'extra_layers.inc': '第四季特效/source4001/', 'group4001.inc': '第四季特效/source4001/',
}


def read(path, names, ports):
    def checked(member, digest, limit=256 * 1024):
        entry = archive.getinfo('MHGU/' + member)
        if not 0 < entry.file_size <= limit or not 0 < entry.compress_size <= limit:
            raise ValueError(f'invalid handoff member size: {member}')
        data = archive.read(entry)
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f'handoff checksum mismatch: {member}')
        return data

    try:
        with zipfile.ZipFile(path) as archive:
            if len(archive.namelist()) != len(set(archive.namelist())):
                raise ValueError('duplicate handoff member')
            manifest = checked('SHA256SUMS.txt', MANIFEST).decode('utf8')
            hashes = {row[66:]: row[:64] for row in manifest.splitlines()}
            result = {}
            for name in sorted(names):
                title, stage, mod = SOURCES[name]
                root = 'mod_work/边境极之形' + title + '/'
                bank = f"mods/{mod}/romfs/nativeNX/arc/player/quest/w{ports[name]['weapon']:02}.arc"
                events = root + stage + '/动作事件表.csv'
                headers = {}
                for file in ports[name]['build']:
                    member = root + FOLDERS.get(file, '') + file
                    headers['target/assets/' + file] = checked(member, hashes[member])
                result[name] = (checked(bank, hashes[bank], 8 << 20), checked(events, hashes[events]), headers)
            return result
    except (KeyError, RuntimeError, EOFError, zipfile.BadZipFile) as exc:
        raise ValueError(f'invalid 20261227 handoff: {exc}') from exc
