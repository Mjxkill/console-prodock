"""Registry, unknown-value and disclosure boundaries; no provider/hardware."""
import hashlib
import json
from pathlib import Path
import sqlite3
import tempfile
import unittest
from unittest.mock import patch

import worker_metrics as m


class MetricsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.db = self.root/'TESTS/run/metrics.sqlite'
        self.db.parent.mkdir(parents=True)
        with sqlite3.connect(self.db) as db:
            db.execute('CREATE TABLE runs(run_id,model,source_path,source_sha256,started_at)')
    def attempt(self, name='r1', **values):
        doc = dict(run_id=name,task_id='same-task',model='glm-5.3-flash',execution_mode='execution',
                   started_at='2026-11-04T12:00:00Z',status='FAILED',elapsed_seconds=20,
                   truncated=False,model_requests=5,tool_calls=2,test_runs=2,test_failures=1)
        doc.update(values)
        path=self.root/'TESTS'/name/'metrics.json';path.parent.mkdir(exist_ok=True)
        payload=json.dumps(doc).encode();path.write_bytes(payload)
        with sqlite3.connect(self.db) as db:
            db.execute('INSERT INTO runs VALUES (?,?,?,?,?)',(name,doc['model'],str(path),hashlib.sha256(payload).hexdigest(),doc['started_at']))
        return path
    def collect(self, **kw):return m.collect_performance(self.root,**kw)
    def test_missing_distinct_from_empty(self):
        self.assertEqual(self.collect(registries=[])['status'],'MISSING')
        self.assertEqual(self.collect()['status'],'OK')
    def test_absent_quality_not_zero(self):
        self.attempt();r=self.collect();self.assertEqual(r['models'][0]['quality']['mean'],None)
        self.assertIsNone(r['missions'][0]['review']);self.assertEqual(r['models'][0]['failed'],1)
    def test_legacy_mode_not_guessed(self):
        self.attempt(execution_mode=None)
        self.assertEqual(self.collect()['missions'][0]['mode'],'legacy_unspecified')
    def test_unknown_counter_not_zero(self):
        self.attempt(model_requests=None,tool_calls=None)
        self.assertIsNone(self.collect()['models'][0]['requests']['value'])
    def test_duplicates_count_once(self):
        self.attempt();other=self.root/'TESTS/other/metrics.sqlite';other.parent.mkdir()
        other.write_bytes(self.db.read_bytes())
        self.assertEqual(self.collect()['coverage']['attempts'],1)
    def test_modified_metadata_is_not_trusted(self):
        path=self.attempt();path.write_text('{}')
        r=self.collect();self.assertEqual(r['coverage']['attempts'],0)
        self.assertEqual(r['coverage']['issues'],{'metadata_changed_since_registration':1})
    def test_no_freeform_metadata_exposed(self):
        self.attempt(prompt='SECRET_PROMPT',error='SECRET_ERROR',command='SECRET_COMMAND')
        text=json.dumps(self.collect());self.assertNotIn('SECRET',text)
        self.assertNotIn(str(self.root),text)
    def test_symlink_escape_excluded(self):
        with tempfile.TemporaryDirectory() as other:
            outside=Path(other)/'metrics.json';outside.write_text('{}')
            path=self.root/'TESTS/evil';path.mkdir();(path/'metrics.json').symlink_to(outside)
            with sqlite3.connect(self.db) as db:
                db.execute('INSERT INTO runs VALUES (?,?,?,?,?)',('r','glm-5.3-flash',str(path/'metrics.json'),'hash',''))
            self.assertEqual(self.collect()['coverage']['issues'],{'metadata_path_refused':1})
    def test_malformed_enums_do_not_crash(self):
        self.attempt(status=[],lifecycle_status={},execution_mode=[])
        self.assertEqual(self.collect()['missions'][0]['status'],'UNKNOWN')
    def test_explicit_infrastructure_only(self):
        self.attempt(lifecycle_status='TEST_INFRASTRUCTURE_FAILED')
        r=self.collect()['models'][0];self.assertEqual(r['infrastructure_failures'],1)
        self.assertIsNone(r['quality']['mean'])
    def test_oversized_registry_explicit(self):
        with patch.object(m,'MAX_REGISTRY_SIZE',1):r=self.collect()
        self.assertEqual(r['status'],'PARTIAL');self.assertEqual(r['coverage']['attempts'],0)
    def test_bounded_attempt_count(self):
        for i in range(4):self.attempt(name='r'+str(i))
        with patch.object(m,'MAX_ATTEMPTS',2):r=self.collect()
        self.assertEqual(r['coverage']['attempts'],2);self.assertTrue(r['coverage']['limited'])
    def test_unknown_outcomes_have_explicit_coverage(self):
        self.attempt(status=None,truncated=None)
        group=self.collect()['models'][0]
        self.assertEqual(group['status_known'],0);self.assertEqual(group['truncation_known'],0)
    def test_deep_json_is_rejected_without_collector_failure(self):
        path=self.root/'TESTS/project_coordination_20261104/lead_metrics.json';path.parent.mkdir()
        path.write_text('['*10000+'0'+']'*10000)
        self.assertEqual(self.collect()['coordination']['status'],'UNKNOWN')
    def test_malformed_db_visible(self):
        self.db.write_text('not sqlite')
        self.assertEqual(self.collect()['coverage']['issues'],{'registry_unreadable':1})
    def test_lead_unknown_not_autoscored(self):
        r=self.collect()['coordination'];self.assertEqual(r['status'],'UNKNOWN')
        self.assertIsNone(r['active_review_s']);self.assertNotIn('score',r)
    def test_lead_only_measured_allowlist(self):
        path=self.root/'TESTS/project_coordination_20261104/lead_metrics.json';path.parent.mkdir()
        path.write_text(json.dumps(dict(started_utc='2026-11-04T12:00:00Z',active_review_seconds=3.5,active_integration_seconds=None,note='SECRET',score=100,hardware_dma_test_passed=False)))
        r=self.collect()['coordination'];self.assertEqual(r['active_review_s'],3.5)
        self.assertIsNone(r['active_integration_s']);self.assertNotIn('SECRET',json.dumps(r))
        self.assertFalse(r['hardware_dma_test_passed']);self.assertNotIn('score',r)

if __name__=='__main__':unittest.main()
