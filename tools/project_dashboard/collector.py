"""Local, bounded evidence collection for the three project workstreams.

data.json is an explicit inventory, not a crawler. Missing, malformed, changed
or oversized evidence becomes UNKNOWN. This module never connects to a board,
network, model provider or shell, and never returns process command lines.
"""
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path

MAX_BYTES = 262144  # Individual evidence reports remain limited to 256 KiB.
MAX_REGISTRY_BYTES = 1048576  # The inventory lists many independent reports.
ALLOWED_PREFIXES = ('TESTS/', 'games/luma3d/candidates/', 'tang/impl/', 'ARCHI/')
ALLOWED_DOCUMENTS = {
    'games/luma3d/README.md', 'games/luma3d/CONTENT_STATUS.md',
    'games/luma3d/DESIGN.md',
}
ALLOWED_SUFFIXES = {'.json', '.md', '.txt'}
BENCHMARK_REPORTS = {'benchmark_cm1_a.log','benchmark_candidate.log','benchmark_cm1_b.log'}


def _iso(value):
    if type(value) in (int, float):
        try:return datetime.fromtimestamp(value, timezone.utc).isoformat()
        except (ValueError, OverflowError, OSError):return None
    if isinstance(value, str):
        try:return datetime.fromisoformat(value.replace('Z', '+00:00')).astimezone(timezone.utc).isoformat()
        except ValueError:return None
    return None


def _field(value, dotted):
    for piece in dotted.split('.') if dotted else []:
        if isinstance(value, list) and piece.isdigit():value = value[int(piece)]
        elif isinstance(value, dict):value = value[piece]
        else:raise KeyError(piece)
    return value


def evidence(root, name):
    """Return only allowlisted small reports; never arbitrary paths or logs."""
    if (not isinstance(name, str) or
            (not name.startswith(ALLOWED_PREFIXES) and name not in ALLOWED_DOCUMENTS) or
            Path(name).is_absolute() or '..' in Path(name).parts or
            any(part.startswith('.') or any(s in part.lower() for s in ('secret','credential'))
                for part in Path(name).parts) or
            (Path(name).suffix.lower() not in ALLOWED_SUFFIXES and Path(name).name not in BENCHMARK_REPORTS)):
        return None, 'Chemin de preuve refusé'
    path = root/name
    try:
        if path.is_symlink() or not path.resolve().is_relative_to(root.resolve()):
            return None, 'Lien de preuve refusé'
        with path.open('rb') as stream:raw = stream.read(MAX_BYTES+1)
        if len(raw) > MAX_BYTES:return None, 'Preuve trop volumineuse'
        text = raw.decode('utf-8')
        value = json.loads(text) if path.suffix == '.json' else text
        return dict(value=value, text=text, sha256=hashlib.sha256(raw).hexdigest(),
                    time=_iso(path.stat().st_mtime)), None
    except (OSError, UnicodeError, ValueError):
        return None, 'Preuve absente ou illisible'


def _check(root, spec):
    """A successful read alone is not a PASS: declared assertions must match."""
    report, error = evidence(root, spec.get('evidence'))
    out = dict(level=spec.get('level','unknown'), status='UNKNOWN',
               detail=spec.get('detail',''), evidence=spec.get('evidence'))
    if error:
        out['detail'] += ' — '+error
        return out
    if spec.get('sha256') and report['sha256'] != spec['sha256']:
        out['detail'] += ' — Empreinte différente de la preuve revue'
        return out
    conditions = spec.get('conditions', [])
    if not conditions and not spec.get('contains') and not spec.get('sha256'):
        out['detail'] += ' — Aucune assertion de résultat déclarée'
        return out
    try:
        for condition in conditions:
            actual = _field(report['value'], condition['field'])
            expected = condition['equals']
            if type(actual) is not type(expected) or actual != expected:
                out['status'] = spec.get('on_mismatch','UNKNOWN')
                out['detail'] += ' — Résultat différent de l’attente enregistrée'
                return out
        if spec.get('contains') and spec['contains'] not in report['text']:
            out['detail'] += ' — Marqueur attendu absent'
            return out
    except (KeyError, IndexError, TypeError):
        out['detail'] += ' — Champ de preuve manquant'
        return out
    out['status'] = spec.get('status','UNKNOWN')
    return out


def _workers(root):
    try:
        if __package__:
            from .workers import collect_workers
        else:
            from workers import collect_workers
        return collect_workers(root)
    except (ImportError, OSError, ValueError, TypeError):
        return []


def _label_workers(rows, labels):
    """Decorate observed tasks with maintained titles; keep identity/state intact.

    Labels are descriptions, never process-liveness evidence. No task prompts
    or command lines are read to infer a title.
    """
    if not isinstance(labels, dict):return rows
    result=[]
    for row in rows:
        out=dict(row)
        label=labels.get(row.get('task'))
        if isinstance(label, dict):
            for field in ('title','detail'):
                value=label.get(field)
                if isinstance(value,str) and len(value)<=300:out[field]=value
        result.append(out)
    return result


def _build(root, spec):
    """Never use a stale 'running' file as a process-liveness proof."""
    out = dict(name=spec['name'], state='UNKNOWN', detail=spec.get('detail',''),
               evidence=spec.get('result') or spec.get('started'))
    final, _ = evidence(root, spec.get('qualification',''))
    if final is not None:
        passed = final['value'].get('passed') if isinstance(final['value'],dict) else None
        if type(passed) is bool:
            out.update(state='TIMING_PASS' if passed else 'FAIL', evidence=spec['qualification'])
            out['detail'] += ' — Rapport final local ; qualification carte distincte'
            return out
    result, _ = evidence(root, spec.get('result',''))
    if result is not None and isinstance(result['value'],dict) and type(result['value'].get('returncode')) is int:
        out['state'] = 'ROUTED' if result['value']['returncode'] == 0 else 'FAIL'
        out['detail'] += ' — Routage terminé ; timing/carte à qualifier séparément'
        return out
    started, error = evidence(root, spec.get('started',''))
    out['evidence'] = spec.get('started')
    if error:
        out['detail'] += ' — Démarrage non documenté';return out
    state = started['value']
    if not isinstance(state, dict):return out
    pid = state.get('pid')
    tick = state.get('start_ticks', state.get('process_start_ticks', spec.get('start_ticks')))
    try:
        if __package__:
            from .workers import process_state
        else:
            from workers import process_state
        current = process_state(pid, tick)
        if current['state'] == 'RUNNING':out['state'] = 'RUNNING'
        elif current['state'] in ('ABSENT','REUSED'):
            out['state'] = 'STOPPED_NO_RESULT'
        else:out['state'] = 'UNKNOWN'
    except (ImportError, OSError, ValueError, TypeError, KeyError):pass
    out['detail'] += ' — Aucune qualification finale ; PID seul ne prouve pas une tâche active'
    return out


# --- Topic investigations ------------------------------------------------------
# topic.investigation is an optional, self-declared context displayed beside
# the legacy status. Nothing here is invented or inferred: declared text is
# data and is copied literally (never HTML-parsed), a result is only what the
# entry's own declared check proves through the existing _check evidence
# contract, and one malformed investigation marks only its own topic as ERROR
# — never the topic's legacy fields, the other topics or the whole registry.

INVESTIGATION_STATES = ('TODO', 'BLOCKED', 'RUNNING', 'DONE', 'UNKNOWN')
INVESTIGATION_CAUSES = ('ESTABLISHED', 'UNKNOWN')
_CAUSE_EVIDENCE = ('PASS', 'OBSERVED')  # Only these keep ESTABLISHED for a cause.
_COMPLETION_EVIDENCE = ('PASS', 'FAIL', 'OBSERVED')  # Only these keep DONE; a FAIL stays DONE.

_INVESTIGATION_MISSING = ('Investigation is missing for this topic; no problem, '
                          'observations or planned tests were recorded.')
_INVESTIGATION_NOT_OBJECT = 'Investigation must be an object.'
_INVESTIGATION_PROBLEM = 'Investigation problem must be an object.'
_INVESTIGATION_PROBLEM_TEXT = 'Investigation problem summary and cause must be strings.'
_INVESTIGATION_CAUSE_STATUS = ('Investigation problem cause_status must be '
                               'ESTABLISHED or UNKNOWN.')
_INVESTIGATION_LISTS = 'Investigation observations and next_tests must be lists.'
_INVESTIGATION_ENTRY = 'Investigation observation and next_test entries must be objects.'
_INVESTIGATION_ENTRY_TEXT = ('Investigation entry id, action, result and expected '
                             'must be strings.')
_INVESTIGATION_CHECK = 'Investigation check must be an object or null.'
_INVESTIGATION_STATE = ('Investigation next_test state must be TODO, BLOCKED, '
                        'RUNNING, DONE or UNKNOWN.')
_INVESTIGATION_DEPENDENCY = 'Investigation next_test dependency must be a string or null.'
_INVESTIGATION_FAILED = 'Investigation could not be evaluated for this topic.'

# Explicit English placeholders for absent text; results are never invented.
_NO_SUMMARY = 'No problem summary is recorded for this topic.'
_NO_CAUSE = 'No cause is recorded for this topic.'
_NO_ID = 'unrecorded'
_NO_ACTION = 'No action is recorded for this entry.'
_NO_TEST_ACTION = 'No test action is recorded for this entry.'
_NO_RESULT = 'No result is recorded for this entry.'
_NO_EXPECTED = 'No expected result is recorded for this entry.'
_NO_PROBLEM_CHECK = 'No problem check was declared; the cause is not verified.'
_NO_ENTRY_CHECK = 'No check was declared for this entry; its result is not verified.'


class _InvestigationMalformed(Exception):
    """Marker carrying one fixed English message for a per-topic ERROR."""


def _investigation_unknown_check(detail):
    """Evaluated placeholder for an absent/null check: explicitly unverified."""
    return dict(level='unknown', status='UNKNOWN', evidence=None, detail=detail)


def _investigation_default(status, message):
    """Full explicit default structure for a MISSING or per-topic ERROR result."""
    return dict(status=status, error=message,
                problem=dict(summary=_NO_SUMMARY, cause_status='UNKNOWN',
                             cause=_NO_CAUSE,
                             check=_investigation_unknown_check(_NO_PROBLEM_CHECK)),
                observations=[], next_tests=[])


def _investigation_string(container, field, default, message):
    """Copy declared text literally; absent text becomes an explicit note.

    Trust boundary: written strings are never reinterpreted or cleaned here;
    an absent or null text is not a result and gets the English default, while
    a declared but non-string text is a bad type for the whole topic.
    """
    value = container.get(field)
    if value is None:
        return default
    if not isinstance(value, str):
        raise _InvestigationMalformed(message)
    return value


def _investigation_check(root, value):
    """Evaluate one check with the existing evidence contract; null is absent.

    The declared spec goes through _check unchanged, so the allowlist, the
    256 KiB evidence bound and the declared-assertion rule all apply. An
    absent check yields an explicit unverified placeholder; any other
    non-object value is malformed for the topic.
    """
    if value is None:
        return _investigation_unknown_check(_NO_ENTRY_CHECK)
    if not isinstance(value, dict):
        raise _InvestigationMalformed(_INVESTIGATION_CHECK)
    # A malformed declaration is an investigation error, not a status value
    # (e.g. True) or an apparently valid check with unreadable evidence.
    for field in ('level', 'status', 'detail', 'evidence', 'sha256', 'contains', 'on_mismatch'):
        if field in value and not isinstance(value[field], str):
            raise _InvestigationMalformed('Investigation check text fields must be strings.')
    conditions = value.get('conditions', [])
    if (not isinstance(conditions, list) or
            any(not isinstance(item, dict) or not isinstance(item.get('field'), str)
                or 'equals' not in item for item in conditions)):
        raise _InvestigationMalformed('Investigation check conditions are malformed.')
    return _check(root, value)


def _investigation_problem(root, problem):
    """Evaluate problem fields; ESTABLISHED only survives its own check.

    The cause status is downgraded, never upgraded: an ESTABLISHED cause whose
    own check is not PASS/OBSERVED is reported UNKNOWN, and observations or
    other entries are never used to establish it.
    """
    if problem is None:
        problem = {}
    if not isinstance(problem, dict):
        raise _InvestigationMalformed(_INVESTIGATION_PROBLEM)
    cause_status = problem.get('cause_status')
    if cause_status is None:
        cause_status = 'UNKNOWN'
    if cause_status not in INVESTIGATION_CAUSES:
        raise _InvestigationMalformed(_INVESTIGATION_CAUSE_STATUS)
    check = _investigation_check(root, problem.get('check'))
    if cause_status == 'ESTABLISHED' and check['status'] not in _CAUSE_EVIDENCE:
        cause_status = 'UNKNOWN'  # Downgrade only; its own evidence was missing.
    return dict(summary=_investigation_string(problem, 'summary', _NO_SUMMARY,
                                              _INVESTIGATION_PROBLEM_TEXT),
                cause_status=cause_status,
                cause=_investigation_string(problem, 'cause', _NO_CAUSE,
                                            _INVESTIGATION_PROBLEM_TEXT),
                check=check)


def _investigation_observation(root, entry):
    """One recorded observation: literal text plus its own evaluated check.

    Observations report what was done; their check result is used as-is and
    never converted to a PASS or to another entry's result.
    """
    if not isinstance(entry, dict):
        raise _InvestigationMalformed(_INVESTIGATION_ENTRY)
    return dict(id=_investigation_string(entry, 'id', _NO_ID, _INVESTIGATION_ENTRY_TEXT),
                action=_investigation_string(entry, 'action', _NO_ACTION,
                                             _INVESTIGATION_ENTRY_TEXT),
                result=_investigation_string(entry, 'result', _NO_RESULT,
                                             _INVESTIGATION_ENTRY_TEXT),
                check=_investigation_check(root, entry.get('check')))


def _investigation_next_test(root, entry):
    """One planned test; only its own check may keep a DONE result.

    TODO/BLOCKED/RUNNING are reported plan states and are kept as written;
    they are never derived from worker or process observations. DONE without
    its own PASS/FAIL/OBSERVED check is downgraded to UNKNOWN, and a verified
    FAIL keeps the test DONE with its FAIL status.
    """
    if not isinstance(entry, dict):
        raise _InvestigationMalformed(_INVESTIGATION_ENTRY)
    state = entry.get('state')
    if state is None:
        state = 'UNKNOWN'
    if state not in INVESTIGATION_STATES:
        raise _InvestigationMalformed(_INVESTIGATION_STATE)
    dependency = entry.get('dependency')
    if dependency is not None and not isinstance(dependency, str):
        raise _InvestigationMalformed(_INVESTIGATION_DEPENDENCY)
    check = _investigation_check(root, entry.get('check'))
    if state == 'DONE' and check['status'] not in _COMPLETION_EVIDENCE:
        state = 'UNKNOWN'  # No own verified result: the test is not completed.
    return dict(id=_investigation_string(entry, 'id', _NO_ID, _INVESTIGATION_ENTRY_TEXT),
                action=_investigation_string(entry, 'action', _NO_TEST_ACTION,
                                             _INVESTIGATION_ENTRY_TEXT),
                expected=_investigation_string(entry, 'expected', _NO_EXPECTED,
                                               _INVESTIGATION_ENTRY_TEXT),
                state=state, dependency=dependency, check=check)


def _extract_investigation(root, spec):
    """Validate one topic.investigation and attach the evaluated snapshot.

    An absent field or null is MISSING with this full default structure and a
    fixed English error. Bad types, invalid enums or malformed checks yield a
    per-topic ERROR with the same default structure, so the topic's legacy
    content and all other topics stay intact. Every check is evaluated
    independently; no retry, cache, fallback or cross-entry inference exists.
    """
    try:
        if spec is None:
            return _investigation_default('MISSING', _INVESTIGATION_MISSING)
        if not isinstance(spec, dict):
            return _investigation_default('ERROR', _INVESTIGATION_NOT_OBJECT)
        observations = spec.get('observations')
        if observations is None:observations = []
        elif not isinstance(observations, list):
            raise _InvestigationMalformed(_INVESTIGATION_LISTS)
        next_tests = spec.get('next_tests')
        if next_tests is None:next_tests = []
        elif not isinstance(next_tests, list):
            raise _InvestigationMalformed(_INVESTIGATION_LISTS)
        return dict(status='OK', error=None,
                    problem=_investigation_problem(root, spec.get('problem')),
                    observations=[_investigation_observation(root, entry)
                                  for entry in observations],
                    next_tests=[_investigation_next_test(root, entry)
                                for entry in next_tests])
    except _InvestigationMalformed as error:
        return _investigation_default('ERROR', str(error))
    except (KeyError, TypeError, AttributeError, IndexError, ValueError):
        # Invalid nested declarations are contained to their own topic.
        return _investigation_default('ERROR', _INVESTIGATION_FAILED)


def _read_registry(root):
    """Read the fixed inventory with its own bound; return no file content on error."""
    registry_path = root/'tools/project_dashboard/data.json'
    try:
        if registry_path.is_symlink() or not registry_path.resolve().is_relative_to(root):
            return None, 'Project registry path is not allowed.'
        if not registry_path.is_file():
            return None, 'Cannot read the project registry.'
        with registry_path.open('rb') as stream:
            raw = stream.read(MAX_REGISTRY_BYTES+1)
    except OSError:
        return None, 'Cannot read the project registry.'
    if len(raw) > MAX_REGISTRY_BYTES:
        return None, 'Project registry exceeds the 1048576-byte limit.'
    try:
        registry = json.loads(raw)
    except (ValueError, UnicodeError, RecursionError):
        return None, 'Project registry contains invalid JSON or UTF-8.'
    if not isinstance(registry, dict):
        return None, 'Project registry must be a JSON object.'
    for field in ('topics', 'builds', 'events'):
        if not isinstance(registry.get(field, []), list):
            return None, 'Project registry has an invalid structure.'
    return registry, None


def _collect_registry(root, registry):
    """Evaluate registry entries; malformed entry fields are rejected by collect."""
    topics=[]
    for item in registry.get('topics',[]):
        features=[]
        for feature in item.get('features',[]):
            tests=[_check(root, x) for x in feature.get('tests',[])]
            state=feature.get('state','UNKNOWN')
            if not tests and state in ('TODO','PLANNED','PENDING'):
                tests=[dict(level='planned',status='NOT_TESTED',detail='Fonction prévue ; aucune preuve de validation.',evidence=None)]
            elif not tests or all(t['status']=='UNKNOWN' for t in tests):state='UNKNOWN'
            elif any(t['status']=='UNKNOWN' for t in tests):state='PARTIAL'
            features.append(dict(name=feature['name'],state=state,tests=tests))
        known=any(t['status']!='UNKNOWN' for f in features for t in f['tests'])
        loaded_check=_check(root,item.get('loaded_check',{}))
        loaded=item.get('loaded','INCONNU') if loaded_check['status']!='UNKNOWN' else 'INCONNU — dernière charge non prouvée'
        done=[]
        for entry in item.get('done',[]):
            if _check(root,entry)['status'] in ('PASS','OBSERVED'):done.append(entry['detail'])
        topics.append(dict(id=item['id'],title=item['title'],status=item.get('status','PARTIAL') if known else 'UNKNOWN',
            summary=item.get('summary',''),loaded=loaded,done=done,next=item.get('next',[]),features=features,
            investigation=_extract_investigation(root,item.get('investigation'))))
    events=[]
    for item in registry.get('events',[]):
        report, error=evidence(root,item.get('evidence'))
        if error:continue
        try:stamp=_iso(_field(report['value'],item.get('time_field',''))) if item.get('time_field') else None
        except (KeyError,TypeError,IndexError):stamp=None
        events.append(dict(time=stamp or report['time'],topic=item['topic'],title=item['title'],
                           detail=item['detail'],evidence=item['evidence']))
    events.sort(key=lambda x:x['time'] or '',reverse=True)
    return dict(topics=topics, builds=[_build(root,x) for x in registry.get('builds',[])],
                events=events[:30])


def collect(root: Path) -> dict:
    """A registry failure is explicit, distinct from a valid empty inventory."""
    root = Path(root).resolve()
    registry, error = _read_registry(root)
    result = dict(topics=[], builds=[], events=[])
    if error is None:
        try:
            result = _collect_registry(root, registry)
        except (KeyError, TypeError, AttributeError, IndexError):
            error = 'Project registry has an invalid structure.'
    # Worker observations do not depend on reading the project inventory.
    labels = registry.get('worker_labels', {}) if error is None else {}
    if __package__:
        from .worker_metrics import collect_performance
        from .occupancy import read_occupancy
    else:
        from worker_metrics import collect_performance
        from occupancy import read_occupancy
    result.update(generated_at=datetime.now(timezone.utc).isoformat(),
                  workers=_label_workers(_workers(root), labels),
                  performance=collect_performance(root), occupancy=read_occupancy(root),
                  registry_status='ERROR' if error else 'OK', registry_error=error)
    return result
