#!/usr/bin/env python3
"""Black-box tests for the one-shot Pro Dock autostart hook; boundaries below."""
import hashlib, os, shutil, subprocess, sys, tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
DEFAULT_HOOK = ROOT / 'rootfs/bin/prodock-autostart'
REFERENCE_INIT = ROOT / 'rootfs/init'
PROFILE_ON = 'profile=prodock\nenabled=1\n'
PROFILE_OFF = 'profile=prodock\nenabled=0\n'
GAME = 'LUMA3D.ELF'
DEFAULT = object()
MISSING = object()

# Mocked boundaries: mount, umount, mkdir, sleep, sha256sum and the game are
# logging executable shims in a temporary PATH; device presence uses ordinary
# temporary files; /mnt/sd, /dev/mmcblk0*, /etc/console-autostart, /proc/cmdline
# and /proc/mounts are relocated into a disposable tree.  The hook runs under
# the real /bin/sh.  No hardware, mount or network is touched.

def executable(path, body):
    path.write_text('#!/bin/sh\n' + body + '\n')
    path.chmod(0o755)

def relocate(text, replacements):
    """Single-pass relocation, longest token first."""
    tokens = {}
    for index, (old, new) in enumerate(sorted(replacements, key=lambda item: -len(item[0]))):
        token = f'@@RELOC{index}@@'
        text = text.replace(old, token)
        tokens[token] = str(new)
    for token, new in tokens.items():
        text = text.replace(token, new)
    return text

def check(condition, message, result=None, log=None):
    if condition:
        return
    detail = ''
    if result is not None:
        detail = (f'\n  rc={result.returncode}\n  stdout={result.stdout!r}'
                  f'\n  stderr={result.stderr!r}\n  events={log}')
    raise AssertionError(message + detail)

def count(log, prefix):
    return sum(line.startswith(prefix) for line in log)

def game_runs(log):
    return [line for line in log if line.startswith('game ')]

def mount_source(line):
    return line.split()[-2]

def verify(result, log, *, rc=None, games=None, mounts=None, umounts=None,
           sleeps=None, has=(), not_has=(), quiet=False):
    if rc is not None: check(result.returncode == rc, f'expected rc {rc}', result, log)
    if games is not None: check(len(game_runs(log)) == games, f'expected {games} game run(s)', result, log)
    if mounts is not None: check(count(log, 'mount ') == mounts, f'expected {mounts} mount(s)', result, log)
    if umounts is not None: check(count(log, 'umount ') == umounts, f'expected {umounts} umount(s)', result, log)
    if sleeps is not None: check(count(log, 'sleep ') == sleeps, f'expected {sleeps} sleep(s)', result, log)
    for text in has: check(text in result.stdout, f'missing {text!r}', result, log)
    for text in not_has: check(text not in result.stdout, f'unexpected {text!r}', result, log)
    if quiet:
        check(not any(line.startswith(('game ', 'mount ', 'umount ')) for line in log),
              'unexpected mount/launch/cleanup activity', result, log)

def scenario(fx, expected, **run):
    result, log = fx.run(**run)
    verify(result, log, **expected)
    return result, log

class Fixture:
    def __init__(self, temporary, hook):
        self.tmp = Path(temporary); self.root = self.tmp / 'fixture'; self.root.mkdir()
        self.sd = self.root / 'sd'; (self.sd / 'PRODOCK').mkdir(parents=True)
        self.bin = self.root / 'bin'; self.bin.mkdir()
        self.events = self.root / 'events'
        self.dev = self.root / 'dev'; self.dev.mkdir()
        self.partition = self.dev / 'mmcblk0p1'; self.disk = self.dev / 'mmcblk0'
        self.profile = self.root / 'profile'; self.cmdline = self.root / 'cmdline'
        self.mounts = self.root / 'mounts'
        self.game = self.sd / 'PRODOCK' / GAME
        self.sha_file = self.sd / 'PRODOCK' / 'GAME.SHA'
        shim = self.bin / 'shim'
        executable(shim, 'name=${0##*/}\necho "$name $*" >> "$EVENTS"\n'
                         'case "$name" in mount) exit "${MOUNT_EXIT:-0}";; '
                         'umount) exit "${UMOUNT_EXIT:-0}";; '
                         'mkdir) exit "${MKDIR_EXIT:-0}";; esac\nexit 0')
        for name in ('mount', 'umount', 'sleep', 'mkdir'):
            (self.bin / name).symlink_to(shim)
        self.hook = self.root / 'hook'
        self.hook.write_text(relocate(hook.read_text(), [
            ('/mnt/sd', self.sd), ('/etc/console-autostart', self.profile),
            ('/proc/cmdline', self.cmdline), ('/proc/mounts', self.mounts),
            ('/dev/mmcblk0p1', self.partition), ('/dev/mmcblk0', self.disk)]))
        self.hook.chmod(0o755)

    def remove(self, path):
        if path.is_dir() and not path.is_symlink():
            shutil.rmtree(path)
        elif path.exists() or path.is_symlink():
            path.unlink()

    def run(self, *, profile=PROFILE_ON, cmdline='console=ttyS0\n', mounts='',
            partition=True, disk=True, game_exit=0, mount_exit=0, umount_exit=0,
            mkdir_exit=0, sha_text=DEFAULT, game='normal', sha_tool=None,
            profile_unreadable=False, cmdline_unreadable=False,
            mounts_unreadable=False):
        for path in (self.profile, self.cmdline, self.mounts, self.game,
                     self.sha_file, self.partition, self.disk,
                     self.root / 'bin-sha', self.root / 'bin-min'):
            self.remove(path)
        if partition: self.partition.write_text('')
        if disk: self.disk.write_text('')
        if profile_unreadable: self.profile.mkdir()
        elif profile is not None: self.profile.write_text(profile)
        if cmdline_unreadable: self.cmdline.mkdir()
        else: self.cmdline.write_text(cmdline)
        if mounts_unreadable: self.mounts.mkdir()
        else: self.mounts.write_text(mounts)
        if game != 'missing':
            executable(self.game, 'echo "game $*" >> "$EVENTS"; exit "${GAME_EXIT:-0}"')
            if game == 'nonexec': self.game.chmod(0o644)
        digest = hashlib.sha256(self.game.read_bytes()).hexdigest() if self.game.exists() else '0' * 64
        if sha_text is DEFAULT: self.sha_file.write_text(digest + '  ' + GAME + '\n')
        elif sha_text is not MISSING: self.sha_file.write_text(sha_text)
        self.events.write_text('')
        path = str(self.bin) + ':/usr/bin:/bin'
        if isinstance(sha_tool, str) and sha_tool != 'missing':
            case_bin = self.root / 'bin-sha'; case_bin.mkdir()
            executable(case_bin / 'sha256sum', sha_tool)
            path = str(case_bin) + ':' + path
        elif sha_tool == 'missing':
            restricted = self.root / 'bin-min'; restricted.mkdir()
            (restricted / 'cat').symlink_to('/bin/cat')
            for name in ('mount', 'umount', 'sleep', 'mkdir'):
                (restricted / name).symlink_to(self.bin / 'shim')
            path = str(restricted)
        env = dict(os.environ, PATH=path, EVENTS=str(self.events), GAME_EXIT=str(game_exit),
                   MOUNT_EXIT=str(mount_exit), UMOUNT_EXIT=str(umount_exit), MKDIR_EXIT=str(mkdir_exit), DIGEST=digest)
        result = subprocess.run(['/bin/sh', str(self.hook)], env=env,
                                capture_output=True, text=True, timeout=10)
        return result, self.events.read_text().splitlines()

def test_profile_and_optouts(fx):
    result, log = scenario(fx, dict(rc=0, games=1))
    check(game_runs(log)[0] == 'game --full-tour', 'only --full-tour is passed', result, log)
    scenario(fx, dict(rc=0, quiet=True), profile=PROFILE_OFF)
    for name, bad in {
        'missing': None,
        'unreadable': PROFILE_ON,
        'duplicate': 'profile=prodock\nenabled=1\nprofile=prodock\n',
        'extra': 'profile=prodock\nenabled=1\nextra=1\n',
        'extra-no-newline': 'profile=prodock\nenabled=1\nextra',
        'disabled-extra': 'profile=prodock\nenabled=0\nextra=1\n',
        'wrong-first': 'profile=other\nenabled=1\n',
    }.items():
        run = {'profile_unreadable': True} if name == 'unreadable' else {'profile': bad}
        scenario(fx, dict(rc=1, quiet=True), **run)
    scenario(fx, dict(rc=0, quiet=True, has=('prodock.autoplay=0',)),
             cmdline='console=ttyS0 prodock.autoplay=0\n')
    scenario(fx, dict(rc=0, quiet=True, has=('prodock.selftest=1',)),
             cmdline='console=ttyS0 prodock.selftest=1\n')
    scenario(fx, dict(rc=0, games=1), cmdline='console=ttyS0 prodock.autoplay=0x\n')
    scenario(fx, dict(rc=1, quiet=True), cmdline_unreadable=True)

def test_mount_selection_and_refusal(fx):
    result, log = scenario(fx, dict(rc=0, games=1, mounts=1, umounts=1, sleeps=0))
    line = [entry for entry in log if entry.startswith('mount ')][0]
    check(mount_source(line) == str(fx.partition), 'partition chosen when present', result, log)
    check('-t vfat' in line and '-o ro,exec' in line, 'mount is vfat and ro', result, log)
    result, log = scenario(fx, dict(rc=8, games=0, mounts=1, umounts=0, sleeps=0),
                           mount_exit=8)
    line = [entry for entry in log if entry.startswith('mount ')][0]
    check(mount_source(line) == str(fx.partition), 'no fallback layout after failure', result, log)
    result, log = scenario(fx, dict(rc=0, games=1, mounts=1), partition=False)
    line = [entry for entry in log if entry.startswith('mount ')][0]
    check(mount_source(line) == str(fx.disk), 'whole disk chosen when partition absent', result, log)
    scenario(fx, dict(rc=8, games=0, mounts=1, umounts=0), partition=False, mount_exit=8)
    scenario(fx, dict(rc=1, quiet=True), partition=False, disk=False)
    scenario(fx, dict(rc=11, mounts=0, umounts=0), mkdir_exit=11)
    scenario(fx, dict(rc=1, quiet=True), mounts_unreadable=True)
    scenario(fx, dict(rc=0, games=1, mounts=0, umounts=0),
             mounts=f'{fx.partition} {fx.sd} vfat ro,exec 0 0\n')
    bad = {
        'foreign': f'/dev/foreign {fx.sd} vfat ro 0 0\n',
        'rw': f'{fx.disk} {fx.sd} vfat rw 0 0\n',
        'noexec': f'{fx.disk} {fx.sd} vfat ro,noexec 0 0\n',
        'wrong-fs': f'{fx.disk} {fx.sd} ext4 ro 0 0\n',
        'duplicate': f'{fx.disk} {fx.sd} vfat ro 0 0\n{fx.partition} {fx.sd} vfat ro 0 0\n',
    }
    for name, table in bad.items():
        scenario(fx, dict(rc=1, quiet=True), mounts=table)

def test_checksum_and_inputs(fx):
    scenario(fx, dict(rc=9, games=0, umounts=1, has=('sha256sum failed',)),
             sha_tool='printf "%s  LUMA3D.ELF\\n" "$DIGEST"; exit 9')
    scenario(fx, dict(rc=1, games=0, umounts=1, has=('checksum mismatch',)),
             sha_text='0' * 64 + '  ' + GAME + '\n')
    scenario(fx, dict(rc=0, games=1))
    digest = hashlib.sha256(fx.game.read_bytes()).hexdigest()
    scenario(fx, dict(rc=1, games=0, umounts=1),
             sha_text=digest + '  ' + GAME + '\nextra')
    for name, text in {
        'uppercase': 'A' * 64 + '  ' + GAME + '\n',
        'one-space': 'a' * 64 + ' ' + GAME + '\n',
        'wrong-name': 'a' * 64 + '  OTHER.ELF\n',
        'extra-line': 'a' * 64 + '  ' + GAME + '\na' * 64 + '  ' + GAME + '\n',
        'no-newline': 'a' * 64 + '  ' + GAME,
        'trailing-blank': 'a' * 64 + '  ' + GAME + '\n\n',
    }.items():
        scenario(fx, dict(rc=1, games=0, umounts=1), sha_text=text)
    scenario(fx, dict(rc=1, games=0, umounts=1), sha_text=MISSING)
    scenario(fx, dict(rc=1, games=0, umounts=1, has=('sha256sum is missing',)), sha_tool='missing')
    scenario(fx, dict(rc=1, games=0, umounts=1, has=('game not found',)), game='missing')
    scenario(fx, dict(rc=1, games=0, umounts=1, has=('not executable',)), game='nonexec')

def test_status_propagation(fx):
    result, log = scenario(fx, dict(rc=7, games=1, umounts=1, has=('game exited with status 7',)),
                           game_exit=7)
    check(game_runs(log)[0] == 'game --full-tour', 'game runs once with --full-tour', result, log)
    scenario(fx, dict(rc=13, games=1, umounts=1, has=('cleanup failed with status 13',),
                      not_has=('SD card unmounted',)), umount_exit=13)
    scenario(fx, dict(rc=7, games=1, umounts=1,
                      has=('game exited with status 7', 'cleanup failed with status 13')),
             game_exit=7, umount_exit=13)
    scenario(fx, dict(rc=7, games=1, umounts=0), mounts=f'{fx.disk} {fx.sd} vfat ro 0 0\n',
             game_exit=7)

def test_reference_init_continues(fx):
    root = fx.tmp / 'init-root'
    if root.exists(): shutil.rmtree(root)
    for name in ['dev/pts', 'proc', 'sys', 'tmp', 'run', 'mnt/sd', 'bin', 'sbin']:
        (root / name).mkdir(parents=True, exist_ok=True)
    (root / 'proc/interrupts').write_text(''); (root / 'sys/bus/platform').mkdir(parents=True)
    (root / 'cmdline').write_text('console=ttyS0\n'); events = root / 'events'; events.write_text('')
    for name, body in {
        'mount': 'echo "mount $*" >> "$EVENTS"',
        'poweroff': 'echo "poweroff $*" >> "$EVENTS"',
        'prodockctl': 'echo "ctl $*" >> "$EVENTS"; exit 0',
        'prodock-runtime': 'echo "runtime" >> "$EVENTS"; exit 0',
        'prodock-autostart': 'echo "hook" >> "$EVENTS"; exit 1',
    }.items():
        executable(root / 'bin' / name, body)
    executable(root / 'sbin/init', 'echo "init" >> "$EVENTS"')
    script = relocate(REFERENCE_INIT.read_text(), [
        ('/dev/pts', root / 'dev/pts'), ('/proc/cmdline', root / 'cmdline'),
        ('/sbin/init', root / 'sbin/init'), ('/mnt/sd', root / 'mnt/sd'),
        ('/dev', root / 'dev'), ('/proc', root / 'proc'), ('/sys', root / 'sys'),
        ('/tmp', root / 'tmp'), ('/run', root / 'run'), ('/bin/', str(root / 'bin') + '/')])
    (root / 'init').write_text(script)
    env = dict(os.environ, PATH=str(root / 'bin') + ':/usr/bin:/bin', EVENTS=str(events))
    result = subprocess.run(['/bin/sh', str(root / 'init')], env=env,
                            capture_output=True, text=True, timeout=10)
    log = events.read_text().splitlines()
    verify(result, log, rc=0, has=('PRODOCK_AUTOSTART_FAILED', 'PRODOCK_LINUX_READY'))
    check('hook' in log and 'init' in log, 'hook failure continues to mocked terminal', result, log)
    check(result.stdout.index('PRODOCK_AUTOSTART_FAILED') < result.stdout.index('PRODOCK_LINUX_READY'),
          'failure marker precedes continuation', result, log)

TESTS = [
    ('profile and opt-outs', test_profile_and_optouts),
    ('mount selection and refusal', test_mount_selection_and_refusal),
    ('checksum and inputs', test_checksum_and_inputs),
    ('status propagation', test_status_propagation),
    ('reference init continuation', test_reference_init_continues),
]

def main(argv):
    hook = DEFAULT_HOOK
    if len(argv) == 3 and argv[1] == '--hook':
        hook = Path(argv[2])
    elif len(argv) != 1:
        print('usage: test_hook.py [--hook PATH]')
        return 2
    if not hook.is_file():
        print('hook not found: ' + str(hook))
        return 2
    print('hook under test: ' + str(hook))
    failures = 0
    with tempfile.TemporaryDirectory(prefix='prodock-hook-') as temporary:
        fixture = Fixture(temporary, hook)
        for name, function in TESTS:
            try:
                function(fixture)
            except Exception as error:
                failures += 1
                print('FAIL ' + name + ': ' + str(error))
            else:
                print('PASS ' + name)
    print(f'{len(TESTS) - failures}/{len(TESTS)} test groups passed')
    return 1 if failures else 0

if __name__ == '__main__':
    sys.exit(main(sys.argv))
