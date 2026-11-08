"""Read existing attempt registries; publish only bounded, selected measurements.

A completed runner is not an accepted result. Ratings are published only after
workers._review validates independent evaluator and proof/output hashes. Missing
counters remain None. Neither prompts, answers, errors nor command lines leave
this module. This is a reader, never a metrics producer or scheduler.
"""
from __future__ import annotations

from pathlib import Path
import hashlib
import json
import sqlite3

if __package__:
    from .workers import _count, _epoch, _identifier, _inside, _json, _number, _read, _review
    from .metrics_summary import summarize
else:
    from workers import _count, _epoch, _identifier, _inside, _json, _number, _read, _review
    from metrics_summary import summarize

MAX_REGISTRIES = 32
MAX_REGISTRY_SIZE = 8 * 1024 * 1024
MAX_ATTEMPTS = 1024
MAX_METADATA = 131072
REGISTRY_GLOBS = ('TESTS/*/metrics.sqlite', 'games/luma3d/build/*/metrics.sqlite')
KNOWN_STATUSES = {
    'COMPLETED', 'COMPLETED_REVIEW_PENDING_VALIDATION', 'FAILED', 'POLICY_FAILED',
    'TEST_INFRASTRUCTURE_FAILED', 'MODEL_INCOMPLETE', 'INCOMPLETE_LENGTH',
    'INTERRUPTED', 'RUNNING', 'PREPARING', 'BASELINE_TESTED', 'VALIDATING',
}
INFRASTRUCTURE = {'TEST_INFRASTRUCTURE_FAILED', 'ISOLATION_UNAVAILABLE',
                  'GATEWAY_FAILED', 'PROVIDER_UNAVAILABLE'}


def _registries(root, paths):
    """Two shallow explicit scopes; limits are visible, not a whole-repo crawl."""
    candidates = (list(paths) if paths is not None else
                  [path for pattern in REGISTRY_GLOBS for path in root.glob(pattern)])
    safe = sorted({path for candidate in candidates
                   if (path := _inside(candidate, root)) is not None})
    return safe[:MAX_REGISTRIES], len(safe) > MAX_REGISTRIES


def _attempt(root, raw, registry):
    """Accept registered bytes only; stale/import-conflicting rows are reported."""
    source = _inside(raw['source_path'], root)
    if source is None or source.name != 'metrics.json':
        return None, 'metadata_path_refused'
    payload, issue = _read(source, root, MAX_METADATA)
    if issue:
        return None, 'metadata_' + issue
    if hashlib.sha256(payload).hexdigest() != raw['source_sha256']:
        return None, 'metadata_changed_since_registration'
    try:
        meta = json.loads(payload)
    except (ValueError, UnicodeError, RecursionError):
        return None, 'metadata_invalid_json'
    if not isinstance(meta, dict):
        return None, 'metadata_invalid_schema'
    run = _identifier(meta.get('run_id'))
    model = _identifier(meta.get('model'))
    if not run or not model or run != raw['run_id'] or model != raw['model']:
        return None, 'metadata_identity_conflict'
    mode = meta.get('execution_mode')
    if mode not in ('execution', 'review'):
        mode = 'legacy_unspecified'
    label = meta.get('status')
    status = label if isinstance(label, str) and label in KNOWN_STATUSES else 'UNKNOWN'
    lifecycle = meta.get('lifecycle_status')
    # Test failures alone do not identify a model error: initial red tests and
    # infrastructure outages are included in those counters by the runner.
    failure = 'infrastructure' if status in INFRASTRUCTURE or (
        isinstance(lifecycle, str) and lifecycle in INFRASTRUCTURE) else 'unknown'
    row = dict(run_id=run, task_id=_identifier(meta.get('task_id')), model=model,
               mode=mode, status=status, failure_kind=failure,
               domain=_identifier(meta.get('domain')),
               task_type=_identifier(meta.get('task_type')),
               difficulty=_identifier(meta.get('difficulty')),
               started_at=meta.get('started_at') if _epoch(meta.get('started_at')) is not None else None,
               finished_at=meta.get('finished_at') if _epoch(meta.get('finished_at')) is not None else None,
               truncated=meta.get('truncated') if type(meta.get('truncated')) is bool else None,
               requests=_count(meta.get('model_requests')), tool_calls=_count(meta.get('tool_calls')),
               tests=_count(meta.get('test_runs')), test_failures=_count(meta.get('test_failures')),
               elapsed_s=_number(meta.get('elapsed_seconds')),
               queue_s=_number(meta.get('queue_delay_seconds')),
               evidence={'out': str(source.parent.relative_to(root)),
                         'registry': str(registry.relative_to(root))})
    row['review'] = _review(root, registry, row)
    return row, None


def _lead(root):
    path = root / 'TESTS/project_coordination_20261104/lead_metrics.json'
    meta, issue = _json(path, root)
    out = dict(status='UNKNOWN', started_at=None, finished_at=None,
               active_review_s=None, active_integration_s=None, model_tokens=None,
               hardware_dma_test_passed=None,
               evidence=str(path.relative_to(root)))
    if issue or not isinstance(meta, dict):
        out['issue'] = 'No readable coordination measurements.'
        return out
    out['status'] = 'OBSERVED'
    for source, target in (('started_utc', 'started_at'), ('finished_utc', 'finished_at')):
        value = meta.get(source)
        out[target] = value if _epoch(value) is not None else None
    out.update(active_review_s=_number(meta.get('active_review_seconds')),
               active_integration_s=_number(meta.get('active_integration_seconds')),
               model_tokens=_count(meta.get('model_tokens')))
    if type(meta.get('hardware_dma_test_passed')) is bool:
        out['hardware_dma_test_passed'] = meta['hardware_dma_test_passed']
    return out


def collect_performance(root, *, registries=None):
    """Return attempted work in these local registries, not global provider usage.

    The inventory is capped at 32 databases and 1,024 distinct registered
    attempts. SQL has no writes and metadata reads are bounded to 128 KiB each.
    A rejected or unreadable entry is counted as a coverage issue, never a
    fabricated zero-valued attempt. Reimported identical attempts count once.
    """
    root = Path(root).resolve()
    paths, limited = _registries(root, registries)
    rows, seen, issues, opened = [], {}, {}, 0
    def issue(name):
        issues[name] = issues.get(name, 0) + 1
    for path in paths:
        try:
            if not path.is_file() or path.stat().st_size > MAX_REGISTRY_SIZE:
                issue('registry_missing_or_oversized')
                continue
            with sqlite3.connect(path.as_uri() + '?mode=ro', uri=True, timeout=.1) as db:
                db.row_factory = sqlite3.Row
                found = db.execute('SELECT run_id,model,source_path,source_sha256 FROM runs '
                                   'ORDER BY started_at DESC LIMIT ?', (MAX_ATTEMPTS + 1,)).fetchall()
            opened += 1
        except (sqlite3.Error, OSError, ValueError):
            issue('registry_unreadable')
            continue
        if len(found) > MAX_ATTEMPTS:
            limited = True
        for record in found[:MAX_ATTEMPTS]:
            key = record['run_id']
            identity = (record['source_sha256'], record['model'])
            if key in seen:
                if seen[key] != identity:
                    issue('duplicate_run_identity_conflict')
                continue
            seen[key] = identity
            row, problem = _attempt(root, record, path)
            if problem:
                issue(problem)
                continue
            if len(rows) == MAX_ATTEMPTS:
                limited = True
                break
            rows.append(row)
    rows.sort(key=lambda row: (_epoch(row['started_at']) or 0, row['run_id']), reverse=True)
    groups = summarize(rows)
    for group in groups:
        cohort = [row for row in rows if (row['model'], row['mode']) == (group['model'], group['mode'])]
        group['status_known'] = sum(row['status'] != 'UNKNOWN' for row in cohort)
        group['truncation_known'] = sum(type(row['truncated']) is bool or row['status'] in
                                        ('MODEL_INCOMPLETE', 'INCOMPLETE_LENGTH') for row in cohort)
    return dict(status='PARTIAL' if issues or limited else 'OK' if paths else 'MISSING',
                coverage=dict(registries_opened=opened, registries_found=len(paths),
                              attempts=len(rows), limited=limited, issues=issues,
                              scope=list(REGISTRY_GLOBS)),
                models=groups, missions=rows, coordination=_lead(root))
