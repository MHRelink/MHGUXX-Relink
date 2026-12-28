"""Build a single portable ARM guest controller, not a client or a host library."""
import argparse
from pathlib import Path
import os
import struct
import subprocess
import tempfile

SDK = Path(__file__).resolve().parent


def build(sources, output, includes=()):
    with tempfile.TemporaryDirectory() as tmp:
        dest = Path(tmp) / 'controller.rms'
        cmd = [os.getenv('CLANG', 'clang'), '--target=arm-none-eabi', '-march=armv7-a', '-marm',
               '-mhwdiv=arm', '-mfloat-abi=softfp', '-mfpu=vfpv3', '-std=c11', '-Os', '-fpie', '-ffreestanding',
               '-fno-stack-protector', '-fno-strict-aliasing', '-fno-delete-null-pointer-checks',
               '-fvisibility=hidden', '-ffunction-sections', '-fdata-sections', '-Werror',
               '-nostdlib', '-fuse-ld=lld', '-Wl,-pie,--no-undefined,--gc-sections,--oformat=binary',
               '-T', SDK / 'style.ld', '-I', SDK, *[f'-I{p}' for p in includes], *sources, '-o', dest]
        subprocess.run(cmd, check=True)
        data = dest.read_bytes()
        validate(data)
        output.write_bytes(data)


def validate(data):
    magic, code, end, size = struct.unpack_from('<4I', data)
    if (magic != 0x31534D52 or not 16 < code <= end - 44 or (code | end) & 3
            or not end < len(data) <= size <= 1 << 20 or (len(data) - end) % 8):
        raise ValueError('invalid RMS1 image layout or module exceeds 1 MiB')
    previous = 0
    relocated = set()
    for offset, kind in struct.iter_unpack('<II', data[end:]):
        if (kind != 23 or offset & 3 or offset <= previous or not code + 12 <= offset <= end - 4
                or not 16 <= struct.unpack_from('<I', data, offset)[0] < size):
            raise ValueError('expected sorted, internal R_ARM_RELATIVE relocations')
        previous = offset
        relocated.add(offset)
    for i, address in enumerate(struct.unpack_from('<8I', data, code + 12)):
        if i >= 4 and address == 0:
            continue
        if code + 12 + 4*i not in relocated or address >= code or address & 3:
            raise ValueError(f'bad or missing ARM callback {i}')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('-I', dest='include', action='append', type=Path, default=[])
    p.add_argument('output', type=Path)
    p.add_argument('sources', nargs='+', type=Path)
    args = p.parse_args()
    build(args.sources, args.output, args.include)
