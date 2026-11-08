"""Conservative worker-slot occupancy from actual samples, never task promises.

This module is pure/read-only. The separate sampler owns the bounded history.
An interval counts only workers proven active at BOTH endpoints. Starts/ends
between samples are undercounted rather than inferred. The metric measures
observed OpenCode execution, including tools, not provider GPU utilisation.
"""
from pathlib import Path
import time

if __package__:
    from .workers import _json, _number
else:
    from workers import _json, _number

CAPACITY = 4
TARGET = .8
WINDOW_S = 900
PERIOD_S = 5
MAX_GAP_S = 15
MAX_SAMPLES = 184
HISTORY_PATH = 'TESTS/worker_performance_20261104/occupancy.json'


def empty(status, message):
    return dict(status=status, message=message, capacity=CAPACITY, target=TARGET,
                window_s=WINDOW_S, covered_s=0, elapsed_s=0, slot_seconds=0,
                ratio=None, coverage=0, active=None, excluded=None, updated_at=None)


def calculate(history, now, boot_id):
    """Monotonic seconds govern durations; wall-clock jumps cannot add work."""
    if not isinstance(history, dict) or history.get('schema') != 1:
        return empty('ERROR', 'Occupancy history has an invalid schema.')
    if history.get('boot_id') != boot_id:
        return empty('STALE', 'History belongs to another system boot.')
    samples = history.get('samples')
    if not isinstance(samples, list) or not 1 <= len(samples) <= MAX_SAMPLES:
        return empty('ERROR', 'Occupancy sample count is invalid.')
    previous = None
    for sample in samples:
        if not isinstance(sample, dict):
            return empty('ERROR', 'Occupancy sample is invalid.')
        stamp, active = sample.get('t'), sample.get('active')
        if (_number(stamp) is None or not isinstance(active, list) or len(active) > CAPACITY or
                len(set(str(x) for x in active)) != len(active) or
                any(not isinstance(x, str) or len(x) > 160 for x in active) or
                type(sample.get('valid')) is not bool or
                (previous is not None and stamp <= previous) or stamp > now):
            return empty('ERROR', 'Occupancy timestamps or identities are invalid.')
        previous = stamp
    last = samples[-1]
    age = now - last['t']
    lower = now - WINDOW_S
    covered = slots = 0.0
    for left, right in zip(samples, samples[1:]):
        duration = right['t'] - left['t']
        if not left['valid'] or not right['valid'] or duration > MAX_GAP_S:
            continue
        width = max(0.0, right['t'] - max(lower, left['t']))
        # No extrapolation after the most recent observation, even if alive.
        covered += width
        slots += width * len(set(left['active']) & set(right['active']))
    ratio = slots / (CAPACITY * covered) if covered else None
    elapsed = max(0.0, min(WINDOW_S, now - samples[0]['t']))
    status = 'STALE' if age > MAX_GAP_S else 'COMPLETE' if covered >= WINDOW_S - PERIOD_S else 'PARTIAL'
    message = ('Sampler has stopped updating; this is historical data.' if status == 'STALE' else
               'Full 15-minute window observed.' if status == 'COMPLETE' else
               'Insufficient history for a full 15-minute window; only observed intervals are shown.')
    return dict(status=status, message=message, capacity=CAPACITY, target=TARGET,
                window_s=WINDOW_S, covered_s=covered, elapsed_s=elapsed,
                slot_seconds=slots, ratio=ratio, coverage=covered/WINDOW_S,
                active=len(last['active']) if age <= MAX_GAP_S and last['valid'] else None,
                excluded=last.get('excluded'), updated_at=last.get('stamp'))


def read_occupancy(root, *, now=None, boot_id=None):
    root = Path(root).resolve()
    history, issue = _json(root / HISTORY_PATH, root)
    if issue:
        return empty('MISSING' if issue == 'missing' else 'ERROR',
                     'No readable worker occupancy history; the 80% figure is a target, not a measurement.')
    if boot_id is None:
        try:
            boot_id = Path('/proc/sys/kernel/random/boot_id').read_text().strip()
        except OSError:
            return empty('UNKNOWN', 'Cannot validate system boot identity.')
    return calculate(history, time.monotonic() if now is None else now, boot_id)
