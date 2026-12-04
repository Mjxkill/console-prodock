#!/usr/bin/env python3
"""Exercise the shared driver's real public PRESENT and text worker on a controlled clock."""
from pathlib import Path
import subprocess
import tempfile

TESTS = Path(__file__).resolve().parent
DRIVERS = TESTS.parent / 'drivers'


def section(source, start, end):
    first = source.index(start)
    return source[first:source.index(end, first)]


def main():
    gpu = (DRIVERS / 'prodock-gpu.c').read_text()
    text = (DRIVERS / 'prodock-text.h').read_text()
    with tempfile.TemporaryDirectory(prefix='prodock-deadline-') as name:
        work = Path(name)
        (work / 'driver_state.inc').write_text(section(gpu, '#define FB_BASE', 'static int display_wait('))
        (work / 'driver_paths.inc').write_text(
            section(gpu, 'static int present(', 'static long gpu_ioctl(') +
            section(text, 'static void text_flush(', 'static int desktop_open('))
        subprocess.run(['cc', '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        '-I', DRIVERS, '-I', work, TESTS / 'text_deadline.c', '-o', work / 'test'], check=True)
        subprocess.run([work / 'test'], cwd=work, check=True)


if __name__ == '__main__':
    main()
