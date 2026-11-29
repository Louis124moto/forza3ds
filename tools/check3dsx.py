#!/usr/bin/env python3
"""Checks that the 3DSX loader can apply every relocation of a build.

An optimising compiler may express an address as "table minus a large constant".
That links, but the 3DSX format only holds offsets inside the program: the
Homebrew loader (or an emulator) then refuses the file or corrupts the pointer.
Usage: check3dsx.py game.3dsx
"""
import struct
import sys


def check(data):
    magic, header_size, reloc_header_size = struct.unpack_from("<4sHH", data)
    if magic != b"3DSX":
        raise ValueError("not a 3DSX file")
    code, rodata, full_data, bss = struct.unpack_from("<4I", data, 16)

    def pages(size):
        return (size + 0xFFF) & ~0xFFF

    starts = [0, pages(code), pages(code) + pages(rodata)]
    image = bytearray(starts[2] + pages(full_data))
    tables = reloc_header_size // 4
    counts = struct.unpack_from("<%dI" % (3 * tables), data, header_size)
    offset = header_size + 12 * tables
    for start, size in zip(starts, (code, rodata, full_data - bss)):
        image[start:start + size] = data[offset:offset + size]
        offset += size

    bad = []
    for segment in range(3):
        for table in range(tables):
            position = starts[segment]
            for _ in range(counts[segment * tables + table]):
                skip, patch = struct.unpack_from("<2H", data, offset)
                offset += 4
                position += 4 * skip
                for _ in range(patch):
                    value = struct.unpack_from("<I", image, position)[0]
                    kind = value >> 28
                    # Table 0: absolute addresses. Table 1: relative ones.
                    if table < 2 and kind > table:
                        bad.append((0x100000 + position, value))
                    position += 4
    return bad


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    with open(sys.argv[1], "rb") as handle:
        bad = check(handle.read())
    for address, value in bad:
        print("invalid relocation at 0x%08x (value 0x%08x): see "
              "arm-none-eabi-addr2line -f -e game.elf 0x%x" % (address, value, address))
    if bad:
        sys.exit(1)
    print("relocations OK")


if __name__ == "__main__":
    main()
