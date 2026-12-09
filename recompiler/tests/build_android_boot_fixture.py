"""Generate and recompile a small, authored PowerPC program for the Android probe."""

import argparse
import hashlib
from pathlib import Path
import struct
import subprocess


def build_image():
    entry = 0x1000
    text = struct.pack(
        '>8I',
        0x80A40000,  # lwz r5, 0(r4)
        0x7C632A14,  # add r3, r3, r5
        0x2C03002A,  # cmpwi r3, 42
        0x4082000C,  # bne fail
        0x90640004,  # stw r3, 4(r4)
        0x4E800020,  # blr
        0x3860FFFF,  # fail: li r3, -1
        0x4E800020,  # blr
    )
    file_info = struct.pack('>III', 0xCAFE0402, len(text), 4).ljust(0x60, b'\0')
    names = b'\0.text\0.fileinfo\0.shstrtab\0'
    sections = (
        (b'.text', 1, 6, entry, text),
        (b'.fileinfo', 0x80000004, 0, 0, file_info),
        (b'.shstrtab', 3, 0, 0, names),
    )
    header_size, section_header_size = 52, 40
    image = bytearray(header_size)
    headers = bytearray(section_header_size)  # Null section.
    for name, kind, flags, address, data in sections:
        headers.extend(struct.pack('>10I', names.index(name), kind, flags, address,
                                   len(image), len(data), 0, 0, 4, 0))
        image.extend(data)
    image.extend(bytes((-len(image)) % 4))
    # ELF32, big-endian, PowerPC, with a Wii U file-info section.
    image[:header_size] = struct.pack(
        '>16sHHIIIIIHHHHHH', b'\x7fELF\x01\x02\x01', 0xFE01, 20, 1, entry, 0, len(image), 0,
        header_size, 0, 0, section_header_size, len(sections) + 1, len(sections),
    )
    image.extend(headers)
    return image


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('recompiler', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--game-benchmark', action='store_true',
                        help='Generate the synthetic input for the Android game-library link check')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    rpx = args.output / ('Gambit.rpx' if args.game_benchmark else 'AndroidBootProbe.rpx')
    manifest = args.output / 'AndroidBootProbe.manifest'
    image = build_image()
    rpx.write_bytes(image)
    manifest.write_text(
        '[manifest]\nformat = rebrew-manifest/1\nid = android-boot-probe\n\n'
        f'[identity]\nimage_size = {len(image):#x}\nimage_sha256 = {hashlib.sha256(image).hexdigest()}\n\n'
        '[modules]\n\n[imports]\n\n[entries]\n\n[hooks]\n\n[patches]\n',
        encoding='ascii',
    )
    subprocess.run([args.recompiler, 'manifest', 'seal', '--manifest', manifest], check=True)
    subprocess.run([args.recompiler, 'recompile', '--rpx', rpx, '--manifest', manifest,
                    '--output', args.output], check=True)
    if args.game_benchmark:
        # This fixture has no data sections, but the game target requires an initializer.
        (args.output / 'Gambit_data.cpp').write_text(
            '#include <cstdint>\nvoid Gambit_data_init(uint8_t*) {}\n', encoding='ascii')


if __name__ == '__main__':
    main()
