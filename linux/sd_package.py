#!/usr/bin/env python3
"""Prépare les fichiers de démarrage ; n'accède à aucun disque physique."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import zlib
HERE = Path(__file__).resolve().parent
BUILD = HERE / 'build'
LAYOUT = {1: (0x06000000, 0x06000000, 0x800000),
          2: (0x07c00000, 0x07c00000, 0x2000000),
          3: (0xa0000000, 0xa000000c, 0x10000),
          4: (0xa0000000, 0xa000000c, 0x10000),
          5: (0x04000000, 0, 0x800000), 6: (0x05000000, 0, 0x800000)}
# Optional static RV32 Linux ELF, validated before any output is written.
# Packaging size bound for the optional Linux ELF: 32 MiB of packaging output,
# not a PDCKBOOT loading slot for this image.
MAX_LINUX_GAME_BYTES = 0x2000000
ELF_MAGIC = b'\x7fELF'
EI_CLASS32, EI_LSB, EI_VERSION = 1, 1, 1
ET_EXEC, PT_LOAD, PT_DYNAMIC, PT_INTERP, PF_X = 2, 1, 2, 3, 1
EM_RISCV = 243  # RISC-V e_machine


def wrap(data, kind):
    base, entry, maximum = LAYOUT[kind]
    if not data or len(data) > maximum or (entry and entry - base >= len(data)):
        raise ValueError('Image vide, trop grande ou entrée hors image')
    header = b'PDCKBOOT' + struct.pack('<7I', 1, kind, base, entry, len(data), zlib.crc32(data), 0x1ff)
    return header + struct.pack('<I', zlib.crc32(header)) + data


def _check_rv32_static_exec(data):
    """Accept a bounded static RV32 ELF32 ET_EXEC image: little endian,
    complete program headers, no PT_INTERP/PT_DYNAMIC, and an entry point in
    a file-backed executable PT_LOAD segment. This validates file structure;
    it neither loads the image nor qualifies its runtime behavior."""
    if data[:4] != ELF_MAGIC:
        raise ValueError("The supplied game is not an ELF file")
    if len(data) < 52:
        raise ValueError('Truncated ELF')
    if data[4] != EI_CLASS32:
        raise ValueError('Not ELF32 (ELF64 or unknown class)')
    if data[5] != EI_LSB:
        raise ValueError('Not a little-endian ELF')
    if data[6] != EI_VERSION or len(data) < 52:
        raise ValueError('Unsupported ELF version')
    (e_type, e_machine, e_version, e_entry, e_phoff, _shoff, _flags,
     e_ehsize, e_phentsize, e_phnum, _shentsize, _shnum, _shstrndx) = \
        struct.unpack_from('<HHIIIIIHHHHHH', data, 16)
    if e_type != ET_EXEC:
        raise ValueError('Not an ET_EXEC executable')
    if e_machine != EM_RISCV:
        raise ValueError('Not a RISC-V binary (e_machine=%d)' % e_machine)
    if e_version != EI_VERSION or e_ehsize != 52 or e_phentsize != 32:
        raise ValueError('Malformed ELF32 headers')
    if e_phnum == 0 or e_phoff < 52 or e_phoff + e_phnum * e_phentsize > len(data):
        raise ValueError('Truncated, out-of-file or missing program headers')
    exec_loads = []
    for i in range(e_phnum):
        (p_type, p_offset, p_vaddr, _paddr, p_filesz, p_memsz, p_flags,
         _align) = struct.unpack_from('<8I', data, e_phoff + i * e_phentsize)
        if p_type in (PT_INTERP, PT_DYNAMIC):
            raise ValueError('Interpreter or dynamic ELF rejected: only static images are supported')
        if p_type == PT_LOAD:
            if p_memsz < p_filesz or p_offset + p_filesz > len(data):
                raise ValueError('Truncated or inconsistent PT_LOAD segment')
            if p_vaddr + p_memsz > 0xffffffff:
                raise ValueError('Segment address exceeds RV32 address space')
            if p_flags & PF_X:
                exec_loads.append((p_vaddr, p_filesz))
    if not exec_loads:
        raise ValueError('No executable PT_LOAD segment')
    if not any(base <= e_entry < base + size for base, size in exec_loads):
        raise ValueError("Entry point outside executable segments")


def validate_linux_game(path_text, digest_text):
    """Validate --linux-game/--linux-game-sha and return the exact bytes.
    Call before writing outputs or invoking board/build operations."""
    if not re.fullmatch(r'(?:[0-9a-fA-F]{2}){32}', digest_text):
        raise ValueError('Malformed SHA256 (expected 64 hexadecimal digits)')
    path = Path(path_text)
    if path.is_symlink():
        raise ValueError('Symbolic link rejected: ' + path_text)
    if not path.exists():
        raise ValueError('Game file not found: ' + path_text)
    if not path.is_file():
        raise ValueError('Not a regular file: ' + path_text)
    # Size bound enforced through stat() BEFORE reading the whole optional ELF.
    file_size = path.stat().st_size
    if not file_size or file_size > MAX_LINUX_GAME_BYTES:
        raise ValueError('Game file empty or above the %d-byte limit' % MAX_LINUX_GAME_BYTES)
    data = path.read_bytes()
    if len(data) != file_size:
        raise ValueError('Game file changed between stat and read')
    if hashlib.sha256(data).hexdigest() != digest_text.lower():
        raise ValueError('File SHA256 differs from --linux-game-sha')
    _check_rv32_static_exec(data)
    return data


def main(argv=None):
    """Assembles the SD package from module BUILD; HERE.parent locates the repo."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--candidate', action='store_true')
    parser.add_argument('--linux-game', metavar='PATH',
                        help='static RV32 ELF32 Linux game, copied verbatim to PRODOCK/LUMA3D.ELF')
    parser.add_argument('--linux-game-sha', metavar='SHA256',
                        help='SHA256 of the same file; both game options are required together')
    args = parser.parse_args(argv)
    if (args.linux_game is None) != (args.linux_game_sha is None):
        parser.error('--linux-game and --linux-game-sha must be provided together or both omitted')
    # Restored original interface: module globals BUILD/HERE locate the repo and
    # the output directory; tests patch them in a temporary synthetic repository
    # and there is no test-only root parameter anymore.
    repo = HERE.parent
    build = BUILD
    game_elf = None
    if args.linux_game is not None:
        # Whole optional pair validated BEFORE any write or board/compiler call.
        game_elf = validate_linux_game(args.linux_game, args.linux_game_sha)
    sys.path.insert(0, str(repo / 'tools'))
    from board_contract import before_build, record_build
    contract = before_build('prodock', candidate=args.candidate)
    record_build(build, contract)
    out = build / 'sd/PRODOCK'; out.mkdir(parents=True, exist_ok=True)
    items = [('UBOOT.BIN', 1, build / 'uboot/out/u-boot.bin'),
             ('LINUX.BIN', 2, build / 'opensbi/platform/generic/firmware/fw_payload.bin')]
    for game, code in [('luma', 3), ('orbital', 4)]:
        pack = repo / 'games' / game / 'assets/packed'
        meta = json.loads((pack / 'firmware.json').read_text())
        for suffix, kind, key, dest in [('_fw.bin', code, 'sha256', '.BIN'),
                                        ('.bin', code + 2, 'assets_sha256', '.DAT')]:
            path = pack / (game + suffix)
            if hashlib.sha256(path.read_bytes()).hexdigest() != meta[key]:
                raise ValueError('Ressource différente du manifeste : ' + str(path))
            items.append((game.upper() + dest, kind, path))
    manifest = {'board': 'Tang Mega 138K Pro Dock C37', 'format': 'PDCKBOOT v1', 'files': {}}
    for name, kind, path in items:
        data = wrap(path.read_bytes(), kind)
        (out / name).write_bytes(data)
        manifest['files'][name] = {'bytes': len(data), 'sha256': hashlib.sha256(data).hexdigest(),
                                   'kind': kind, 'load': LAYOUT[kind][0], 'entry': LAYOUT[kind][1]}
    if game_elf is not None:
        # Native Linux ELF: copy verbatim without a PDCKBOOT header, load
        # address or bare-metal image kind.
        (out / 'LUMA3D.ELF').write_bytes(game_elf)
        elf_sha = hashlib.sha256(game_elf).hexdigest()
        sha_line = (elf_sha + '  LUMA3D.ELF\n').encode('ascii')
        if len(sha_line) != 77:
            raise ValueError('GAME.SHA must be exactly 77 bytes')
        (out / 'GAME.SHA').write_bytes(sha_line)
        manifest['files']['LUMA3D.ELF'] = {
            'bytes': len(game_elf), 'sha256': elf_sha,
            'format': 'Static little-endian RV32 ELF32 ET_EXEC, unwrapped Linux image'}
        manifest['files']['GAME.SHA'] = {
            'bytes': 77, 'sha256': hashlib.sha256(sha_line).hexdigest(),
            'format': 'sha256sum line: 64 lowercase hex digits, two spaces, LUMA3D.ELF, newline'}
    (out.parent / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    # Separate volatile launcher for qualifying U-Boot before SD installation.
    raw = (build / 'uboot/out/u-boot.bin').read_bytes()
    (build / 'uboot_payload.h').write_text(
        f'#define UBOOT_BYTES {len(raw)}U\n#define UBOOT_CRC 0x{zlib.crc32(raw):08x}U\n')
    subprocess.run(['make', '-B', '-s', '-C', str(repo / 'fw_console'),
        'MAIN=../linux/boot/uboot_ram.c', 'BUILD=build/linux_uboot_ram',
        'LD=' + str(repo / 'games/orbital/src/orbital.ld'),
        'EXTRA_SRCS=../linux/boot/image.c',
        f'CFLAGS_EXTRA=-I{repo / "linux/boot"} -I{build}'], check=True)
    launcher = (repo / 'fw_console/build/linux_uboot_ram/console_test.bin').read_bytes()
    if not 12 < len(launcher) <= 65536:raise ValueError('U-Boot RAM launcher exceeds ILM')
    (out.parent / 'uboot_ram.bin').write_bytes(launcher)
    (out.parent / 'uboot_ram.json').write_text(json.dumps({
        'image_sha256':hashlib.sha256((out/'UBOOT.BIN').read_bytes()).hexdigest(),
        'launcher_sha256':hashlib.sha256(launcher).hexdigest()},indent=2)+'\n')
    print('Paquet SD prêt dans', out, '(aucune écriture physique)')


if __name__ == '__main__': main()
