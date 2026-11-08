#!/usr/bin/env python3
"""Public-API native regressions for the maintained game, with UBSan.

Compile production modules separately (never include a .c file). Capture each
command and its output after execution. This is not a board FPS measurement.
"""
import argparse
import hashlib
import json
import subprocess
import time
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]


def sources():
    """Use the same explicit module inventory as the production Makefile."""
    result = subprocess.run(['make', '--no-print-directory', '-s', 'source-list'], cwd=GAME,
                            check=True, capture_output=True, text=True)
    return [GAME / line for line in result.stdout.splitlines()]


def run(command, out, label, records):
    started = time.monotonic()
    with (out/(label+'.log')).open('w') as log:
        status = subprocess.run(command, cwd=GAME, stdout=log,
                                stderr=subprocess.STDOUT, timeout=180).returncode
    records.append(dict(label=label, argv=command, status=status,
                        seconds=time.monotonic()-started))
    if status:
        raise RuntimeError(f'{label} failed ({status}): {out/(label+".log")}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--case', action='append', default=[],
                        help='Run only named cases; repeat for a targeted regression')
    args = parser.parse_args()
    out = args.out.resolve()/str(time.time_ns())
    out.mkdir(parents=True, exist_ok=False)
    started = time.monotonic()
    flags = ['-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
             '-Wno-misleading-indentation', '-ffp-contract=off',
             '-ffunction-sections', '-fdata-sections', '-fsanitize=undefined',
             '-fno-sanitize-recover=all']
    includes = [f'-I{GAME/p}' for p in
                ('include', 'world', 'minigames', '../../fw_console', '../../linux/drivers')]
    cases = [('movement', 'test_game.c', [], []),
             ('puzzle_legacy', 'puzzle/test_legacy_gpu.c', [], []),
             ('puzzle_geometry', 'puzzle/test_geometry.c', [], []),
             ('puzzle_commands', 'puzzle/test_commands.c', [], []),
             ('puzzle_settled', 'puzzle/test_supervisor.c', [], ['settled']),
             ('puzzle_metadata', 'puzzle/test_supervisor.c', [], ['metadata']),
             ('puzzle_presentation', 'puzzle/test_presentation.c', ['-DTEST_DELTA_FAILURE'], []),
             ('celestial_living', 'celestial/test_living.c', [], []),
             ('celestial_world', 'celestial/test_world.c', [], []),
             ('celestial_save', 'celestial/test_save.c', [], []),
             ('celestial_resources', 'celestial/test_resources.c', [], []),
             ('celestial_mixed', 'celestial/test_resources.c', [], ['--village-first']),
             ('celestial_mixed720', 'celestial/test_resources.c', [], ['--720p','--village-first']),
             ('tour_prelude', 'test_full_tour_prelude.c', ['-Wl,--wrap=l3_village_demo_input'], ['complete']),
             ('tour_cancel_walk', 'test_full_tour_prelude.c', ['-Wl,--wrap=l3_village_demo_input'], ['cancel_walk']),
             ('tour_cancel_progress', 'test_full_tour_prelude.c', ['-Wl,--wrap=l3_village_demo_input'], ['cancel_progress']),
             ('tour_stalled', 'test_full_tour_prelude.c', ['-Wl,--wrap=l3_village_demo_input'], ['stalled']),
             ('tour_edges', 'test_full_tour_edges.c', [], []),
             ('projection480', 'test_render_projection.c', ['-Wl,--wrap=sqrtf'], [str(out/'projection480.commands'),'0','1']),
             ('projection720', 'test_render_projection.c', ['-Wl,--wrap=sqrtf'], [str(out/'projection720.commands'),'1','1'])]
    if set(args.case)-{case[0] for case in cases}:
        parser.error('Unknown --case: '+', '.join(sorted(set(args.case)-{case[0] for case in cases})))
    if args.case:
        cases = [case for case in cases if case[0] in args.case]
    records, objects, hashes = [], [], {}
    projection_objects = []
    passed = False
    try:
        for index, source in enumerate(sources()):
            if source.name == 'main.c':
                continue
            obj = out/f'{index}_{source.stem}.o'
            hashes[str(source.resolve().relative_to(GAME.parents[1]))] = hashlib.sha256(source.read_bytes()).hexdigest()
            extra = ['-fno-builtin-sqrtf'] if source.name == 'render.c' else []
            run(['cc', *flags, *includes, *extra, '-c', str(source), '-o', str(obj)], out,
                'compile_'+source.stem, records)
            objects.append(str(obj))
            if source.name in ('render.c', 'gpu_v1.c', 'gpu_geometry.c'):
                projection_objects.append(str(obj))
        for name, file, definitions, arguments in cases:
            source = GAME/'tests'/file
            hashes[str(source.relative_to(GAME))] = hashlib.sha256(source.read_bytes()).hexdigest()
            binary = str(out/name)
            linked = projection_objects if name.startswith('projection') else objects
            run(['cc', *flags, *includes, *definitions, str(source), *linked,
                 '-Wl,--gc-sections', '-lm', '-o', binary], out, name+'_link', records)
            run([binary, *arguments], out, name, records)
            print(name, 'PASS', flush=True)
        passed = True
    finally:
        report = dict(passed=passed, hardware=False, seconds=time.monotonic()-started,
                      records=records, inputs=hashes,
                      limits=['Native contracts and sanitizers; no board timing or FPS claim.'])
        (out/'RESULT.json').write_text(json.dumps(report, indent=2)+'\n')
        print(out/'RESULT.json', flush=True)
    if not passed:
        raise SystemExit(1)


if __name__ == '__main__':
    main()
