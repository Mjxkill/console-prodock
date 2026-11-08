#!/usr/bin/env python3
"""Acceptance tests for the autostart rootfs profile, hook and init wiring."""
from pathlib import Path
import shutil
import sys
import tempfile

HERE = Path(__file__).resolve().parent
LINUX = HERE.parent
sys.path.insert(0, str(LINUX))
import build as build_mod  # noqa: E402

PROFILES = {
    'prodock': 'profile=prodock\nenabled=1\n',
    'neo': 'profile=prodock\nenabled=0\n',
}


def prepare_build_tree(tmp, board):
    """Real rootfs() with only compiler/make/musl execution boundaries mocked."""
    shutil.copytree(LINUX, tmp / 'linux',
                    ignore=shutil.ignore_patterns('build', 'build-neo', 'downloads', '__pycache__'))
    (tmp / 'games/nebula/assets/packed').mkdir(parents=True)
    (tmp / 'games/nebula/assets/packed/nebula.bin').write_bytes(b'fixture')
    # Task isolation stores protected inputs as 0400 and owned files as 0600.
    # The canonical inittab is 0644 and executable scripts are 0755. Reproduce
    # those modes only in this disposable copy, never in protected inputs.
    for relative, mode in [('rootfs/etc/inittab', 0o644),
                           ('rootfs/init', 0o755),
                           ('rootfs/bin/prodock-autostart', 0o755)]:
        (tmp / 'linux' / relative).chmod(mode)
    # real main() creates BUILD before any stage runs.
    (tmp / 'build').mkdir(parents=True, exist_ok=True)
    build_mod.HERE = tmp / 'linux'
    build_mod.BUILD = tmp / 'build'
    build_mod.BOARD = board
    build_mod.USER_TC = tmp / 'tc/riscv32-prodock-linux-'
    build_mod.musl = lambda: None

    def fake_run(args, **kwargs):
        args = [str(arg) for arg in args]
        out = next((Path(arg[2:]) for arg in args if arg.startswith('O=')), None)
        if out is not None and 'allnoconfig' in args:
            out.mkdir(parents=True, exist_ok=True)
            (out / '.config').write_text('CONFIG_FIXTURE=y\n')

    build_mod.run = fake_run


def test_rootfs_profiles():
    for board, expected in PROFILES.items():
        with tempfile.TemporaryDirectory(prefix='rootfs-profile-') as temporary:
            tmp = Path(temporary)
            prepare_build_tree(tmp, board)
            build_mod.rootfs()
            root = tmp / 'build/rootfs'
            profile = root / 'etc/console-autostart'
            hook = root / 'bin/prodock-autostart'
            init = root / 'init'
            assert profile.read_bytes() == expected.encode('ascii'), (board, profile.read_bytes())
            assert profile.stat().st_mode & 0o777 == 0o444
            assert hook.stat().st_mode & 0o777 == 0o755
            assert init.stat().st_mode & 0o777 == 0o755
            listing = (tmp / 'build/initramfs.list').read_text().splitlines()
            assert f'file /etc/console-autostart {profile} 444 0 0' in listing
            assert f'file /bin/prodock-autostart {hook} 755 0 0' in listing
            assert f'file /init {init} 755 0 0' in listing
    print('PASS rootfs generated CPIO profiles and modes for both boards')


def test_profile_rejection():
    profiles = {
        'missing': None,
        'malformed': b'profile=prodock\nenabled=1\nprofile=prodock\n',
        'extra': b'profile=prodock\nenabled=1\nextra=1\n',
        'crlf': b'profile=prodock\r\nenabled=1\r\n',
        'missing_newline': b'profile=prodock\nenabled=1',
    }
    for kind, content in profiles.items():
        with tempfile.TemporaryDirectory(prefix='rootfs-bad-profile-') as temporary:
            tmp = Path(temporary)
            here = tmp / 'linux'
            (here / 'configs/autostart').mkdir(parents=True)
            if content is not None:
                (here / 'configs/autostart/prodock').write_bytes(content)
            build_mod.HERE = here
            build_mod.BUILD = tmp / 'build'
            build_mod.BOARD = 'prodock'
            build_mod.musl = lambda: (_ for _ in ()).throw(AssertionError('musl must not run'))
            try:
                build_mod.rootfs()
            except ValueError as error:
                assert 'autostart profile' in str(error), (kind, str(error))
            else:
                raise AssertionError('accepted a ' + kind + ' profile')
    print('PASS missing, malformed, extra, CRLF and missing-newline profiles are rejected')


def main():
    test_rootfs_profiles()
    test_profile_rejection()
    import test_autostart_errors
    assert test_autostart_errors.main([str(test_autostart_errors.__file__)]) == 0


if __name__ == '__main__':
    main()
