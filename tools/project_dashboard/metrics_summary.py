"""Pure summaries of sanitized, measured worker attempts (owned implementation).

Contract (CONTRACT.md):
- ``summarize(missions)`` is a pure function over already-sanitized,
  already-de-duplicated attempt rows (dedup and sanitization are the caller's
  responsibility). No disk/network/process access; the input list and its row
  dicts are never mutated; a fresh list of fresh dicts is returned.
- Groups are keyed by exact ``(model, mode)`` and the result is sorted by that
  pair. Model names are preserved verbatim (history may contain old models);
  mode buckets are only execution / review / legacy_unspecified, with missing
  or unrecognized modes mapped to legacy_unspecified.
- ``failure_kind`` is a trusted sanitized label (infrastructure/unknown); it is
  never inferred from status or test results. Scores are independently
  validated by the collector and are the only quality input; failed test
  counts are never reinterpreted as quality.
- Units: counters are unitless integer counts (booleans rejected); time fields
  (elapsed_s, queue_s, review.review_s, review.rework_s) are finite
  nonnegative seconds as int or float; scores are 0..100 points on validated
  review states. Unknown (NULL) sums stay null, never coerced to 0.
"""

import math

# Exact sanitized status vocabulary (uppercase, compared exactly).
_COMPLETED_STATUSES = frozenset(
    {'COMPLETED', 'COMPLETED_REVIEW_PENDING_VALIDATION'})
_FAILED_STATUSES = frozenset(
    {'FAILED', 'POLICY_FAILED', 'TEST_INFRASTRUCTURE_FAILED'})
_TRUNCATED_STATUSES = frozenset({'MODEL_INCOMPLETE', 'INCOMPLETE_LENGTH'})

# Trusted sanitized categories for failure_kind; anything else is unscored.
_FAILURE_KIND_INFRA = 'infrastructure'
_FAILURE_KIND_UNKNOWN = 'unknown'

# Validated review states; quality/scores only count within this set.
_REVIEW_STATES = frozenset(
    {'ACCEPTED', 'ACCEPTED_AFTER_CHANGES', 'REJECTED', 'REVIEW_INCONCLUSIVE'})
_ACCEPTED_STATES = frozenset({'ACCEPTED', 'ACCEPTED_AFTER_CHANGES'})
_STATE_REJECTED = 'REJECTED'
_STATE_ACCEPTED_AFTER_CHANGES = 'ACCEPTED_AFTER_CHANGES'

# The three contract mode buckets; anything else -> legacy_unspecified.
_KNOWN_MODES = frozenset({'execution', 'review', 'legacy_unspecified'})

# Counter buckets that must be exact integer counts (bool/float rejected);
# the remaining buckets hold durations in seconds (int/float allowed).
_INT_BUCKETS = frozenset({'requests', 'tool_calls', 'tests', 'test_failures'})


def _is_int_count(value):
    """Contract: exact integer counts only; bool and float are rejected.

    Returns True iff value is a nonnegative ``int`` that is not a ``bool``.
    """
    return isinstance(value, int) and not isinstance(value, bool) and value >= 0


def _is_duration(value):
    """Contract: finite nonnegative seconds; bool rejected, int/float allowed.

    Returns True for 0, ints, and finite floats >= 0; rejects True, negatives,
    NaN and +/-inf. Units: seconds.
    """
    return (isinstance(value, (int, float)) and not isinstance(value, bool)
            and math.isfinite(value) and value >= 0)


def _is_score(value):
    """Contract: finite number in 0..100 inclusive; bool rejected.

    Scores are collector-validated; this only checks the recorded bounds.
    """
    return (isinstance(value, (int, float)) and not isinstance(value, bool)
            and math.isfinite(value) and 0 <= value <= 100)


def _review_state(review):
    """Return the sanitized review state string, or None when review is not a
    dict-shaped object or its state is not a string."""
    if not isinstance(review, dict):
        return None
    state = review.get('state')
    return state if isinstance(state, str) else None


def _group_mode(row):
    """Normalize the sanitized mode into one of the three contract buckets.

    execution/review/legacy_unspecified pass through; missing, None, empty or
    unrecognized values all fall into legacy_unspecified.
    """
    mode = row.get('mode')
    if isinstance(mode, str) and mode in _KNOWN_MODES:
        return mode
    return 'legacy_unspecified'


def _group_rows(missions):
    """Bucket attempt rows by exact (model, normalized mode); no mutation.

    Non-dict entries are ignored (out-of-contract input, not sanitized rows).
    Returns {} for empty input.
    """
    groups = {}
    if missions is None:
        return groups
    for row in missions:
        if not isinstance(row, dict):
            continue
        key = (row.get('model'), _group_mode(row))
        groups.setdefault(key, []).append(row)
    return groups


def _group_sort_key(group_key):
    """Total order over (model, mode) group keys: exact string models first,
    non-string models after them (deterministic, never raises on None)."""
    model, mode = group_key
    if isinstance(model, str):
        return (0, model, mode)
    return (1, repr(model), mode)


def _counter_summary(known_values, total):
    """Contract: {value: sum of known values or null, known, total}.

    Units: whatever the collected field carries (counts or seconds). Unknown
    stays null, never 0. ``total`` is the group's attempt count.
    """
    known = len(known_values)
    value = sum(known_values) if known else None
    return {'value': value, 'known': known, 'total': total}


def _duration_summary(known_values, total):
    """Contract: {median_s, p90_s, known, total} over elapsed seconds.

    median_s is the conventional median (mean of the two middle values for
    even n). p90_s uses the nearest-rank method: ceil(0.9*n)-th smallest,
    computed with exact integer arithmetic (no float rounding surprises).
    Units: seconds. Unknown stays null.
    """
    ordered = sorted(known_values)
    n = len(ordered)
    if n == 0:
        return {'median_s': None, 'p90_s': None, 'known': 0, 'total': total}
    mid = n // 2
    if n % 2:
        median = ordered[mid]
    else:
        median = (ordered[mid - 1] + ordered[mid]) / 2
    rank = (9 * n + 9) // 10  # == ceil(0.9 * n) for integer n >= 1
    return {'median_s': median, 'p90_s': ordered[rank - 1],
            'known': n, 'total': total}


def _quality_summary(known_scores, total):
    """Contract: {mean, known, total} over validated 0..100 scores only.

    Units: points. mean is None when no known scores; never coerced to 0.
    """
    known = len(known_scores)
    mean = (sum(known_scores) / known) if known else None
    return {'mean': mean, 'known': known, 'total': total}


def _group_summary(group_key, rows):
    """Aggregate one (model, mode) group of sanitized rows into its summary.

    Counts are rows; durations are seconds; scores are points. All output
    fields below are present for every group.
    """
    model, mode = group_key
    total = len(rows)
    completed = failed = truncated = 0
    infra_failures = unknown_failures = 0
    accepted = accepted_after_changes = rejected = review_pending = 0
    counters = {name: [] for name in
                ('requests', 'tool_calls', 'tests', 'test_failures',
                 'queue_seconds', 'review_seconds', 'rework_seconds')}
    elapsed_values = []
    score_values = []
    distinct_tasks = set()
    # Row-level fields -> counter buckets, with the validator each kind needs.
    row_fields = (('requests', 'requests'), ('tool_calls', 'tool_calls'),
                  ('tests', 'tests'), ('test_failures', 'test_failures'),
                  ('queue_s', 'queue_seconds'))

    for row in rows:
        status = row.get('status')
        is_completed = status in _COMPLETED_STATUSES
        task_id = row.get('task_id')
        if isinstance(task_id, str) and task_id:
            distinct_tasks.add(task_id)
        if is_completed:
            completed += 1
        if status in _FAILED_STATUSES:
            failed += 1
            # Trusted sanitized label only; no inference from status/tests.
            kind = row.get('failure_kind')
            if kind == _FAILURE_KIND_INFRA:
                infra_failures += 1
            elif kind == _FAILURE_KIND_UNKNOWN:
                unknown_failures += 1
        # Explicit truncated flag or an explicit truncation status.
        if row.get('truncated') is True or status in _TRUNCATED_STATUSES:
            truncated += 1

        review = row.get('review')
        state = _review_state(review)
        if state == _STATE_ACCEPTED_AFTER_CHANGES:
            accepted += 1
            accepted_after_changes += 1
        elif state in _ACCEPTED_STATES:
            accepted += 1
        elif state == _STATE_REJECTED:
            rejected += 1
        # Completed rows without a validated review state are still pending.
        if is_completed and state not in _REVIEW_STATES:
            review_pending += 1

        for source, bucket in row_fields:
            value = row.get(source)
            checker = _is_int_count if bucket in _INT_BUCKETS else _is_duration
            if checker(value):
                counters[bucket].append(value)
        elapsed = row.get('elapsed_s')
        if _is_duration(elapsed):
            elapsed_values.append(elapsed)

        if state in _REVIEW_STATES:  # implies dict-shaped review
            for source, bucket in (('review_s', 'review_seconds'),
                                   ('rework_s', 'rework_seconds')):
                seconds = review.get(source)
                if _is_duration(seconds):
                    counters[bucket].append(seconds)
            # Quality uses only validated scores on known review states.
            score = review.get('score')
            if _is_score(score):
                score_values.append(score)

    return {
        'model': model,
        'mode': mode,
        'attempts': total,
        'missions': len(distinct_tasks),
        'completed': completed,
        'failed': failed,
        'truncated': truncated,
        'infrastructure_failures': infra_failures,
        'unknown_failures': unknown_failures,
        'accepted': accepted,
        'accepted_after_changes': accepted_after_changes,
        'rejected': rejected,
        'review_pending': review_pending,
        'requests': _counter_summary(counters['requests'], total),
        'tool_calls': _counter_summary(counters['tool_calls'], total),
        'tests': _counter_summary(counters['tests'], total),
        'test_failures': _counter_summary(counters['test_failures'], total),
        'queue_seconds': _counter_summary(counters['queue_seconds'], total),
        'review_seconds': _counter_summary(counters['review_seconds'], total),
        'rework_seconds': _counter_summary(counters['rework_seconds'], total),
        'duration': _duration_summary(elapsed_values, total),
        'quality': _quality_summary(score_values, total),
    }


def summarize(missions):
    """Pure entry point: sanitized de-duplicated attempt rows -> summaries.

    Returns one dict per exact (model, mode) group, sorted ascending by that
    pair; [] for empty input. Never mutates or reorders the input.
    """
    groups = _group_rows(missions)
    return [_group_summary(key, groups[key])
            for key in sorted(groups, key=_group_sort_key)]
