#!/usr/bin/env python3
"""Sample proven OpenCode work; never schedule, restart or terminate a worker.

Run as the dashboard owner in the host PID namespace. Writes only a bounded
local occupancy history. A lock prevents two sampler instances overwriting one
another; the dashboard reads atomically replaced snapshots without locking.
"""
from __future__ import annotations

import argparse
from datetime import datetime, timezone
import fcntl
import hashlib
import json
import os
from pathlib import Path
import time

from occupancy import CAPACITY, HISTORY_PATH, MAX_SAMPLES, PERIOD_S, WINDOW_S
from workers import _inside, _number, collect_workers

# A process alone does not establish continuing execution. Long provider stalls
# become explicitly excluded after this duration, rather than counting forever.
MAX_ACTIVITY_AGE_S = 180


def activity_time(out):
    """Read the last bounded audit tail; publish no tool arguments or outputs."""
    path = _inside(out / 'isolation/audit.jsonl', out)
    if path is None:
        return None
    try:
        with path.open('rb') as stream:
            size = stream.seek(0, 2)
            stream.seek(max(0, size - 65536))
            lines = stream.read(65536).splitlines()
        for line in reversed(lines):
            try:
                event = json.loads(line)
            except (ValueError, UnicodeError, RecursionError):
                continue
            if (isinstance(event, dict) and event.get('event') in
                    ('tool_start', 'tool_finish', 'test_start', 'test_finish')):
                stamp = _number(event.get('monotonic'))
                if stamp is not None:
                    return stamp
    except OSError:
        pass
    return None


def observe(root, rows, now):
    """Require process + execution state + recent audit event, not queue state."""
    active, excluded = set(), {'queued_or_inactive': 0, 'unproven_or_stale': 0}
    incomplete = any('process_scan_incomplete' in row.get('evidence', {}).get('notes', [])
                     or row.get('evidence', {}).get('process_scan_incomplete') for row in rows)
    for row in rows:
        evidence = row.get('evidence', {})
        if row.get('state') != 'RUNNING' or row.get('runner_status') != 'RUNNING':
            excluded['queued_or_inactive'] += 1
            continue
        pid, ticks = evidence.get('pid'), evidence.get('start_ticks')
        out = _inside(root / evidence.get('out', ''), root)
        if (type(pid) is not int or type(ticks) is not int or
                not evidence.get('opencode_pids') or out is None):
            excluded['unproven_or_stale'] += 1
            continue
        event = activity_time(out)
        if event is None or not 0 <= now - event <= MAX_ACTIVITY_AGE_S:
            excluded['unproven_or_stale'] += 1
            continue
        # No command lines, private paths or user-provided task text in history.
        active.add(hashlib.sha256(f'{pid}:{ticks}'.encode()).hexdigest()[:24])
    overflow = len(active) > CAPACITY
    return dict(t=now, stamp=datetime.now(timezone.utc).isoformat(),
                active=sorted(active)[:CAPACITY], valid=not incomplete and not overflow,
                excluded=excluded, capacity_exceeded=overflow)


def append_sample(history, sample, boot_id):
    """No durations across reboot, non-monotonic clock or sampler restart gaps."""
    old = history.get('samples', []) if isinstance(history, dict) and history.get('boot_id') == boot_id else []
    old = [x for x in old if isinstance(x, dict) and _number(x.get('t')) is not None
           and sample['t'] - WINDOW_S - PERIOD_S <= x['t'] < sample['t']]
    return dict(schema=1, boot_id=boot_id, samples=(old + [sample])[-MAX_SAMPLES:])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument('--once', action='store_true')
    args = parser.parse_args()
    root = args.root.resolve()
    output = root / HISTORY_PATH
    output.parent.mkdir(parents=True, exist_ok=True)
    boot_id = Path('/proc/sys/kernel/random/boot_id').read_text().strip()
    with (output.parent / 'sampler.lock').open('w') as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise SystemExit('A worker occupancy sampler is already running.')
        # A restart begins a new observation history. Do not invent continuity.
        history = {}
        while True:
            rows = collect_workers(root)
            now = time.monotonic()
            history = append_sample(history, observe(root, rows, now), boot_id)
            temporary = output.with_suffix('.tmp')
            temporary.write_text(json.dumps(history, separators=(',', ':')) + '\n')
            os.replace(temporary, output)
            if args.once:
                break
            time.sleep(PERIOD_S)


if __name__ == '__main__':
    main()
