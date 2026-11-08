#!/usr/bin/env python3
"""Optional Linux game tests: real sd_package.main()/argparse, temporary
synthetic repo; HERE/BUILD module globals are patched to it, mirroring the
actual layout (packaging build under <repo>/linux/build); no test-only root
parameter. Hand-packed ELF32 RV32 fixtures (struct) neither run nor qualify
the game. Simulated boundaries: board_contract (fake module), subprocess
make; manifest and output files real. Without options: package unchanged;
valid pair: exact LUMA3D.ELF copy + GAME.SHA digests, each refusal BEFORE
any write; no build, no hardware, no hardcoded game digest.
"""
import contextlib, io
import hashlib
import json
import struct
import subprocess
import sys
import tempfile
import types
import unittest
from pathlib import Path
from unittest import mock

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import sd_package

EHDR = '<16sHHIIIIIHHHHHH'
PT_LOAD, PT_DYNAMIC, PT_INTERP = 1, 2, 3
CODE = bytes(range(16))   # 16 fixture bytes in the executable segment
DATA = bytes(range(8))    # 8 fixture bytes in the RW segment
OLD_FILES = {'UBOOT.BIN', 'LINUX.BIN', 'LUMA.BIN', 'LUMA.DAT',
             'ORBITAL.BIN', 'ORBITAL.DAT'}


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def corrupt(data, offset, fmt, value):
    out = bytearray(data)
    struct.pack_into(fmt, out, offset, value)
    return bytes(out)


def build_elf(ei_class=1, ei_data=1, e_type=2, e_machine=243, entry=0x10000,
              loads=None, extra=(), phnum=None, phoff=None, truncate=0):
    """Construct a small little-endian ELF32 with PT_LOAD segments
    (vaddr, flags, data) and optional PT_INTERP/PT_DYNAMIC rejection cases.
    Header fields can be made inconsistent independently."""
    loads = list(loads) if loads is not None else [(0x10000, 5, CODE), (0x20000, 6, DATA)]
    phdrs = [(1,) + seg for seg in loads] + [(t, 0, 0, b'') for t in extra]
    out = bytearray(52 + 32 * len(phdrs) + sum(len(p[3]) for p in phdrs))
    placed, pos = [], 52 + 32 * len(phdrs)
    for i, (ptype, vaddr, flags, blob) in enumerate(phdrs):
        if ptype == PT_LOAD:
            struct.pack_into('<8I', out, 52 + 32 * i, ptype, pos, vaddr, vaddr,
                             len(blob), len(blob), flags, 4)
        else:
            struct.pack_into('<8I', out, 52 + 32 * i, ptype, 0, 0, 0, 0, 0, 4, 1)
        placed.append((pos, blob)); pos += len(blob)
    for off, blob in placed:
        out[off:off + len(blob)] = blob
    ident = b'\x7fELF' + bytes((ei_class, ei_data, 1, 0)) + b'\x00' * 8
    struct.pack_into(EHDR, out, 0, ident, e_type, e_machine, 1, entry,
                     52 if phoff is None else phoff, 0, 0, 52, 32,
                     len(phdrs) if phnum is None else phnum, 0, 0, 0)
    return bytes(out[:-truncate]) if truncate else bytes(out)


def make_repo(td):
    """Synthetic repo mirroring the actual layout: linux/build outputs, two
    bare-metal games with resource manifest, linker script."""
    root = Path(td)
    for d in ('linux/build/uboot/out', 'linux/build/opensbi/platform/generic/firmware',
              'fw_console/build/linux_uboot_ram', 'games/orbital/src'):
        (root / d).mkdir(parents=True, exist_ok=True)
    (root / 'linux/build/uboot/out/u-boot.bin').write_bytes(b'U-BOOT-RAW' + bytes(range(64)))
    (root / 'linux/build/opensbi/platform/generic/firmware/fw_payload.bin').write_bytes(
        b'OPENSBI-PAYLOAD' + bytes(range(64)))
    (root / 'fw_console/build/linux_uboot_ram/console_test.bin').write_bytes(
        b'CONSOLE-LAUNCHER' + bytes(range(56)))
    (root / 'games/orbital/src/orbital.ld').write_text('/* synthetic linker script */\n')
    for game in ('luma', 'orbital'):
        pack = root / 'games' / game / 'assets/packed'
        pack.mkdir(parents=True, exist_ok=True)
        fw = bytes(game, 'ascii') + bytes(range(48))
        ast = bytes(game.upper(), 'ascii') + bytes(range(40))
        (pack / (game + '_fw.bin')).write_bytes(fw)
        (pack / (game + '.bin')).write_bytes(ast)
        (pack / 'firmware.json').write_text(json.dumps(
            {'sha256': sha256(fw), 'assets_sha256': sha256(ast)}))
    return root


class SdLinuxGameTest(unittest.TestCase):
    def setUp(self):
        fake = types.ModuleType('board_contract')
        fake.calls = []

        def before_build(board='prodock', candidate=False):
            fake.calls.append(('before_build', board, candidate)); return {'board': board}

        def record_build(build, contract):
            fake.calls.append(('record_build', str(build)))

        fake.before_build, fake.record_build = before_build, record_build
        patcher = mock.patch.dict(sys.modules, {'board_contract': fake})
        patcher.start(); self.addCleanup(patcher.stop)
        self.contract = fake
        self.make_calls = []
        run_patcher = mock.patch.object(sd_package.subprocess, 'run', self._fake_run)
        run_patcher.start(); self.addCleanup(run_patcher.stop)

    def tearDown(self):
        tmp = tempfile.gettempdir()
        sys.path[:] = [p for p in sys.path if not p.startswith(tmp)]

    def _fake_run(self, cmd, **kwargs):
        self.make_calls.append(cmd)
        return subprocess.CompletedProcess(cmd, 0)

    def run_main(self, root, argv=()):  # patches module HERE/BUILD; no test-only root parameter
        buf = io.StringIO()
        with (mock.patch.multiple(sd_package, HERE=root / 'linux', BUILD=root / 'linux' / 'build'),
              contextlib.redirect_stdout(buf)):
            sd_package.main(list(argv))
        return buf.getvalue()

    def placed(self, root, name, blob):
        p = root / 'game' / name
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(blob)
        return p

    def symlink(self, root, target_name, link_name, blob):
        target = self.placed(root, target_name, blob)
        link = root / 'game' / link_name
        link.symlink_to(target)
        return link

    def refusal(self, argv_for, needle):
        """Expected rejection: no output or board/make calls; contextual diagnostic."""
        with tempfile.TemporaryDirectory() as td:
            root = make_repo(td)
            with self.assertRaises(ValueError) as ctx:
                self.run_main(root, argv_for(root))
            self.assertIn(needle, str(ctx.exception))
            self.assertEqual(self.contract.calls, [])
            self.assertEqual(self.make_calls, [])
            self.assertFalse((root / 'linux' / 'build' / 'sd').exists())

    def test_options_absent_preserves_existing_package(self):
        with tempfile.TemporaryDirectory() as td:
            root = make_repo(td)
            self.assertIn('Paquet SD prêt', self.run_main(root))
            sd = root / 'linux' / 'build' / 'sd'
            manifest = json.loads((sd / 'manifest.json').read_text())
            self.assertEqual(manifest['board'], 'Tang Mega 138K Pro Dock C37')
            self.assertEqual(manifest['format'], 'PDCKBOOT v1')
            self.assertEqual(set(manifest['files']), OLD_FILES)
            for name, entry in manifest['files'].items():
                blob = (sd / 'PRODOCK' / name).read_bytes()
                self.assertEqual(blob[:8], b'PDCKBOOT')
                self.assertEqual(entry, {'bytes': len(blob), 'sha256': sha256(blob),
                                         'kind': entry['kind'],
                                         'load': sd_package.LAYOUT[entry['kind']][0],
                                         'entry': sd_package.LAYOUT[entry['kind']][1]})
                self.assertNotIn('format', entry)
            self.assertFalse((sd / 'PRODOCK' / 'LUMA3D.ELF').exists())
            self.assertFalse((sd / 'PRODOCK' / 'GAME.SHA').exists())
            console = (root / 'fw_console/build/linux_uboot_ram/console_test.bin').read_bytes()
            self.assertEqual((sd / 'uboot_ram.bin').read_bytes(), console)
            launched = json.loads((sd / 'uboot_ram.json').read_text())
            self.assertEqual(launched['launcher_sha256'], sha256(console))
            self.assertEqual(launched['image_sha256'],
                             sha256((sd / 'PRODOCK' / 'UBOOT.BIN').read_bytes()))
            self.assertTrue((root / 'linux' / 'build' / 'uboot_payload.h').exists())
            self.assertEqual(self.contract.calls,
                             [('before_build', 'prodock', False),
                              ('record_build', str(root / 'linux' / 'build'))])
            self.assertEqual(len(self.make_calls), 1)
            self.assertEqual(self.make_calls[0][0], 'make')
            self.assertIn(str(root / 'fw_console'), self.make_calls[0])

    def test_linux_game_copied_unwrapped_with_manifest_entries(self):
        with tempfile.TemporaryDirectory() as td:
            root = make_repo(td)
            elf = build_elf()
            sha = sha256(elf)
            game_path = self.placed(root, 'firmware.elf', elf)
            # Uppercase supplied digest is accepted; output uses lowercase.
            self.run_main(root, ['--linux-game', str(game_path),
                                 '--linux-game-sha', sha.upper()])
            sd, prodock = root / 'linux' / 'build' / 'sd', root / 'linux' / 'build' / 'sd' / 'PRODOCK'
            self.assertEqual((prodock / 'LUMA3D.ELF').read_bytes(), elf)
            sha_file = (prodock / 'GAME.SHA').read_bytes()
            self.assertEqual(sha_file, (sha + '  LUMA3D.ELF\n').encode('ascii'))
            self.assertEqual(len(sha_file), 77)
            files = json.loads((sd / 'manifest.json').read_text())['files']
            le, gs = files['LUMA3D.ELF'], files['GAME.SHA']
            self.assertEqual(le['bytes'], len(elf))
            self.assertEqual(le['sha256'], sha)
            self.assertEqual(set(le) & {'kind', 'load', 'entry'}, set())
            self.assertIn('format', le)
            self.assertEqual((gs['bytes'], gs['sha256']), (77, sha256(sha_file)))
            self.assertEqual(set(gs) & {'kind', 'load', 'entry'}, set())
            self.assertIn('format', gs)
            self.assertEqual(set(files) - {'LUMA3D.ELF', 'GAME.SHA'}, OLD_FILES)
            for name in OLD_FILES:
                blob = (prodock / name).read_bytes()
                self.assertEqual(blob[:8], b'PDCKBOOT')
                self.assertEqual(files[name]['sha256'], sha256(blob))
            self.assertEqual(self.contract.calls,
                             [('before_build', 'prodock', False),
                              ('record_build', str(root / 'linux' / 'build'))])
            self.assertEqual(len(self.make_calls), 1)

    def test_refusals_before_any_output(self):
        good = build_elf()
        gsha = sha256(good)
        argv_of = lambda path, sha: ['--linux-game', str(path), '--linux-game-sha', sha]

        def dir_case(root):
            (root / 'game').mkdir(parents=True, exist_ok=True)
            return argv_of(root / 'game', gsha)

        def game_case(blob, sha=None, name='game.elf'):  # File fixture with its actual digest
            return lambda root: argv_of(self.placed(root, name, blob), sha or sha256(blob))

        cases = [
            ('only --linux-game', lambda root: ['--linux-game', 'x.elf'], ''),
            ('only --linux-game-sha', lambda root: ['--linux-game-sha', gsha], ''),
            ('malformed digest before file read',
             lambda root: argv_of(root / 'absent.elf', 'deadbeef'), 'SHA256'),
            ('nonhex digest', game_case(good, 'z' * 64), 'SHA256'),
            ('short digest', game_case(good, 'a' * 63), 'SHA256'),
            ('long digest', game_case(good, 'a' * 65), 'SHA256'),
            ('missing file',
             lambda root: argv_of(root / 'game/missing.elf', gsha), 'not found'),
            ('directory', dir_case, 'regular'),
            ('symbolic link', lambda root: argv_of(
                self.symlink(root, 'target.elf', 'link.elf', good), gsha),
             'Symbolic link'),
            ('mismatched digest', game_case(good, sha256(b'different input')), 'differs'),
        ]
        # Corrupt a valid ELF and supply the updated digest.
        bad_blobs = [
            ('non ELF', b'#!/bin/sh\nexit 0\n', 'ELF file'),
            ('ELF64', build_elf(ei_class=2), 'ELF32'),
            ('big endian', build_elf(ei_data=2), 'little-endian'),
            ('non-RISC-V machine', build_elf(e_machine=62), 'RISC-V'),
            ('non-ET_EXEC type', build_elf(e_type=3), 'ET_EXEC'),
            ('invalid e_phentsize', corrupt(good, 42, '<H', 48), 'Malformed'),
            ('truncated phnum', build_elf(phnum=9), 'Truncated'),
            ('out-of-file e_phoff', build_elf(phoff=1 << 20), 'Truncated'),
            ('PT_INTERP', build_elf(extra=(PT_INTERP,)), 'Interpreter'),
            ('PT_DYNAMIC', build_elf(extra=(PT_DYNAMIC,)), 'dynamic'),
            ('truncated segment', build_elf(truncate=12), 'PT_LOAD'),
            ('entry outside executable segments',
             build_elf(entry=0x20000), 'outside executable segments'),
            ('no executable PT_LOAD',
             build_elf(loads=((0x10000, 6, CODE),), entry=0x10000), 'No executable PT_LOAD'),
            ('oversized file',
             good + b'\x00' * (sd_package.MAX_LINUX_GAME_BYTES + 1 - len(good)), 'limit'),
        ]
        for label, blob, needle in bad_blobs:
            cases.append((label, game_case(blob), needle))
        for label, argv_for, needle in cases:
            with self.subTest(case=label):
                if not needle:
                    with tempfile.TemporaryDirectory() as td:
                        root = make_repo(td)
                        with self.assertRaises(SystemExit):
                            self.run_main(root, argv_for(root))
                        self.assertEqual(self.contract.calls, [])
                        self.assertFalse(self.make_calls)
                        self.assertFalse((root / 'linux' / 'build' / 'sd').exists())
                else:
                    self.refusal(argv_for, needle)

    def test_refusal_keeps_previous_output_untouched(self):
        with tempfile.TemporaryDirectory() as td:
            root = make_repo(td)
            self.run_main(root)
            sd = root / 'linux' / 'build' / 'sd'
            before_manifest = (sd / 'manifest.json').read_bytes()
            before_tree = sorted(p.name for p in sd.iterdir())
            game_path = self.placed(root, 'firmware.elf', build_elf())
            with self.assertRaises(ValueError):
                self.run_main(root, ['--linux-game', str(game_path),
                                     '--linux-game-sha', sha256(b'nope')])
            self.assertEqual((sd / 'manifest.json').read_bytes(), before_manifest)
            self.assertEqual(sorted(p.name for p in sd.iterdir()), before_tree)
            self.assertFalse((sd / 'PRODOCK' / 'LUMA3D.ELF').exists())
            self.assertFalse((sd / 'PRODOCK' / 'GAME.SHA').exists())


if __name__ == '__main__':
    unittest.main(verbosity=2)
