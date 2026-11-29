"""Create a TOS1 disk containing one ELF under its filename stem."""

import argparse
from pathlib import Path
import re
import struct


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()

    name = args.elf.stem
    if not re.fullmatch(r"[a-zA-Z0-9_.-]{1,27}", name) or name in {".", ".."}:
        parser.error("the ELF filename stem must be a valid TOS1 root entry")
    if args.elf.resolve() == args.output.resolve():
        parser.error("ELF input and disk output must be different files")

    program = args.elf.read_bytes()
    if not program.startswith(b"\x7fELF") or not 64 <= len(program) <= 32 * 1024:
        parser.error("expected an ELF of 64 bytes to 32 KiB")

    sector_size = 512
    total_sectors = 128
    root_sector = 7
    file_sector = root_sector + 1
    inode_size = 32
    entry_size = 32
    file_sectors = (len(program) + sector_size - 1) // sector_size

    image = bytearray(total_sectors * sector_size)
    struct.pack_into("<7I", image, 0, 0x31534F54, 1, total_sectors, 1, 4, 1,
                     total_sectors - root_sector)
    image[sector_size] = 0b11  # Root inode 0 and program inode 1.
    for bit in range(1 + file_sectors):
        image[6 * sector_size + bit // 8] |= 1 << (bit % 8)

    inode_table = 2 * sector_size
    struct.pack_into("<3I", image, inode_table, 2, entry_size, root_sector)
    struct.pack_into("<3I", image, inode_table + inode_size, 1, len(program), file_sector)
    struct.pack_into("<28sI", image, root_sector * sector_size, name.encode("ascii"), 1)
    start = file_sector * sector_size
    image[start:start + len(program)] = program
    args.output.write_bytes(image)


if __name__ == "__main__":
    main()
