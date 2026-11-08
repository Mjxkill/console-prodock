"""Evidence/identity boundaries of the local project dashboard; no hardware."""
import importlib.util
import io
import json
from pathlib import Path
import sys
import tempfile
import types
import unittest
import shutil
import subprocess
from unittest.mock import patch

try:
    from . import collector as c
except ImportError:
    import collector as c


class CollectorTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)
        (self.root/'tools/project_dashboard').mkdir(parents=True)
        (self.root/'TESTS').mkdir()

    def write(self,name,value):
        path=self.root/name;path.parent.mkdir(parents=True,exist_ok=True)
        path.write_text(json.dumps(value));return path

    def spec(self,**extra):
        return dict(level='simulation',status='PASS',detail='Exemple local',evidence='TESTS/proof.json',
                    conditions=[dict(field='passed',equals=True)],**extra)

    def registry(self,tests=None,state='HOST_VALIDATED'):
        test=self.spec()
        data=dict(topics=[dict(id='example',title='Exemple',status='PARTIAL',summary='Contexte',
            loaded='Une référence historique',loaded_check=test,done=[test],next=['Mesurer carte'],
            features=[dict(name='Simulation',state=state,tests=[test] if tests is None else tests)])],builds=[],events=[])
        self.write('tools/project_dashboard/data.json',data)
        return data

    def test_registry_larger_than_evidence_limit_is_read(self):
        """The real inventory reached 277045 bytes; it is not a proof file."""
        data=self.registry()
        data['padding']=''
        data['padding']='x'*(277045-len(json.dumps(data).encode()))
        path=self.write('tools/project_dashboard/data.json',data)
        self.assertEqual(path.stat().st_size,277045)
        with patch.object(c,'_workers',return_value=[]):out=c.collect(self.root)
        self.assertEqual(out['registry_status'],'OK')
        self.assertIsNone(out['registry_error'])
        self.assertEqual(out['topics'][0]['id'],'example')

    def test_empty_registry_is_valid_and_distinct_from_failure(self):
        self.write('tools/project_dashboard/data.json',{'topics':[]})
        with patch.object(c,'_workers',return_value=[]):out=c.collect(self.root)
        self.assertEqual(out['topics'],[])
        self.assertEqual(out['registry_status'],'OK')
        self.assertIsNone(out['registry_error'])

    def test_registry_failures_are_explicit(self):
        path=self.root/'tools/project_dashboard/data.json'
        for raw in (None,b'{broken',b'\xff',b'null',b'[]',b'{"topics":{}}',
                    b'{"topics":[null]}',b'{"topics":[{"id":"x"}]}',
                    b' '*(1048576+1)):
            with self.subTest(raw=repr(raw[:40]) if raw else None):
                if raw is None:
                    if path.exists():path.unlink()
                else:path.write_bytes(raw)
                with patch.object(c,'_workers',return_value=[]):out=c.collect(self.root)
                self.assertEqual(out['registry_status'],'ERROR')
                self.assertIsInstance(out['registry_error'],str)
                self.assertTrue(out['registry_error'])
                self.assertEqual(out['topics'],[])

    def test_registry_permission_error_is_explicit(self):
        self.registry()
        with patch.object(Path,'open',side_effect=PermissionError), \
             patch.object(c,'_workers',return_value=[]):
            out=c.collect(self.root)
        self.assertEqual(out['registry_status'],'ERROR')
        self.assertIn('read',out['registry_error'].lower())

    def test_registry_read_remains_bounded_and_path_confined(self):
        self.registry()
        path=self.root/'tools/project_dashboard/data.json'
        path.unlink();path.symlink_to('/etc/passwd')
        with patch.object(c,'_workers',return_value=[]):out=c.collect(self.root)
        self.assertEqual(out['registry_status'],'ERROR')
        self.assertNotIn('root:',out['registry_error'])

    def test_large_evidence_still_cannot_validate_a_feature(self):
        self.registry()
        self.write('TESTS/proof.json',{'passed':True,'padding':'x'*262144})
        with patch.object(c,'_workers',return_value=[]):out=c.collect(self.root)
        self.assertEqual(out['registry_status'],'OK')
        self.assertEqual(out['topics'][0]['features'][0]['tests'][0]['status'],'UNKNOWN')

    def test_registry_limit_is_inclusive_and_stream_read_is_bounded(self):
        data={'topics':[],'padding':''}
        data['padding']='x'*(1048576-len(json.dumps(data).encode()))
        self.write('tools/project_dashboard/data.json',data)
        with patch.object(c,'_workers',return_value=[]):out=c.collect(self.root)
        self.assertEqual(out['registry_status'],'OK')
        stream=io.BytesIO(b' '*(1048576+50))
        original_open=Path.open
        registry_path=self.root/'tools/project_dashboard/data.json'
        def bounded_registry_open(path,*args,**kwargs):
            return stream if path == registry_path else original_open(path,*args,**kwargs)
        with patch.object(stream,'read',wraps=stream.read) as read, \
             patch.object(Path,'open',bounded_registry_open), \
             patch.object(c,'_workers',return_value=[]):
            out=c.collect(self.root)
        self.assertEqual(out['registry_status'],'ERROR')
        read.assert_called_once_with(1048577)

    def test_nested_malformed_registry_never_becomes_a_successful_snapshot(self):
        for change in ({'features':[None]}, {'features':[{'name':'x','tests':None}]},
                       {'done':[None]}, {'loaded_check':None}):
            with self.subTest(change=change):
                self.write('tools/project_dashboard/data.json',
                           {'topics':[{'id':'x','title':'X',**change}]})
                with patch.object(c,'_workers',return_value=[]):out=c.collect(self.root)
                self.assertEqual(out['registry_status'],'ERROR')
                self.assertTrue(out['registry_error'])

    def test_registry_failure_does_not_hide_independent_workers(self):
        row={'task':'observed-task','state':'RUNNING','model':'glm-5.3-flash'}
        with patch.object(c,'_workers',return_value=[row]):out=c.collect(self.root)
        self.assertEqual(out['registry_status'],'ERROR')
        self.assertEqual(out['workers'],[row])

    def test_missing_evidence_never_passes(self):
        self.registry()
        with patch.object(c,'_workers',return_value=[]):out=c.collect(self.root)
        topic=out['topics'][0]
        self.assertEqual(topic['status'],'UNKNOWN')
        self.assertEqual(topic['features'][0]['state'],'UNKNOWN')
        self.assertEqual(topic['done'],[])
        self.assertTrue(topic['loaded'].startswith('INCONNU'))

    def test_matching_evidence_keeps_validation_level(self):
        self.registry();self.write('TESTS/proof.json',{'passed':True})
        with patch.object(c,'_workers',return_value=[]):out=c.collect(self.root)
        feature=out['topics'][0]['features'][0]
        self.assertEqual(feature['state'],'HOST_VALIDATED')
        self.assertEqual(feature['tests'][0]['level'],'simulation')
        self.assertEqual(feature['tests'][0]['status'],'PASS')
        json.dumps(out)

    def test_malformed_or_wrong_type_is_unknown(self):
        for value in ({'passed':1},{'passed':False},{'another':True},[],None):
            self.write('TESTS/proof.json',value)
            self.assertEqual(c._check(self.root,self.spec())['status'],'UNKNOWN')
        (self.root/'TESTS/proof.json').write_text('{broken')
        self.assertEqual(c._check(self.root,self.spec())['status'],'UNKNOWN')

    def test_file_presence_alone_cannot_be_pass(self):
        self.write('TESTS/proof.json',{'passed':True})
        spec=self.spec();spec['conditions']=[]
        self.assertEqual(c._check(self.root,spec)['status'],'UNKNOWN')

    def test_size_symlink_escape_secrets_refused(self):
        (self.root/'TESTS/big.json').write_bytes(b' '*(c.MAX_BYTES+1))
        (self.root/'TESTS/link.json').symlink_to('/etc/passwd')
        for name in ('/etc/passwd','TESTS/../../etc/passwd','TESTS/secrets.json',
                     'TESTS/.private/proof.json','TESTS/big.json','TESTS/link.json','TESTS/raw.log'):
            with self.subTest(name=name):self.assertIsNotNone(c.evidence(self.root,name)[1])

    def test_explicit_benchmark_reports_only(self):
        path=self.root/'TESTS/benchmark_candidate.log';path.write_text('LUMA fps=6.73')
        self.assertIsNone(c.evidence(self.root,'TESTS/benchmark_candidate.log')[1])
        self.assertIsNotNone(c.evidence(self.root,'TESTS/another.log')[1])

    def test_architecture_and_exact_game_docs_only(self):
        for name in ('ARCHI/GPU.md','games/luma3d/README.md',
                     'games/luma3d/CONTENT_STATUS.md','games/luma3d/DESIGN.md'):
            path=self.root/name;path.parent.mkdir(parents=True,exist_ok=True)
            path.write_text('Document public')
            self.assertIsNone(c.evidence(self.root,name)[1])
        for name in ('games/luma3d/PRIVATE.md','games/luma3d/src/main.c',
                     'ARCHI/secret.md','ARCHI/.private.json','ARCHI/other.log'):
            self.assertIsNotNone(c.evidence(self.root,name)[1])

    def test_worker_label_does_not_change_identity_or_liveness(self):
        row=dict(model='beam',task='village_01',state='STOPPED',elapsed_s=4)
        labels={'village_01':dict(title='Décor 3D',detail='Végétation',state='RUNNING',task='other')}
        labelled=c._label_workers([row],labels)[0]
        self.assertEqual(labelled['title'],'Décor 3D')
        for field in row:self.assertEqual(labelled[field],row[field])
        self.assertNotIn('title',row)
        self.assertEqual(c._label_workers([row],{'village_01':'bad'}),[row])
        self.assertEqual(c._label_workers([row],{'village_01':{'title':'x'*301}}),[row])

    def test_collect_worker_labels_from_explicit_registry(self):
        data=self.registry()
        data['worker_labels']={'task_01':{'title':'Lisible','detail':'Sans prompt'}}
        self.write('tools/project_dashboard/data.json',data)
        row=dict(task='task_01',model='beam',state='FAILED')
        with patch.object(c,'_workers',return_value=[row]):out=c.collect(self.root)
        self.assertEqual(out['workers'][0]['title'],'Lisible')
        self.assertEqual(out['workers'][0]['state'],'FAILED')

    def test_planned_without_tests_remains_planned(self):
        for state in ('TODO','PLANNED','PENDING'):
            self.registry(tests=[],state=state)
            with patch.object(c,'_workers',return_value=[]):out=c.collect(self.root)
            feature=out['topics'][0]['features'][0]
            self.assertEqual(feature['state'],state)
            self.assertEqual(feature['tests'][0]['status'],'NOT_TESTED')
        self.registry(tests=[],state='PASS')
        with patch.object(c,'_workers',return_value=[]):out=c.collect(self.root)
        self.assertEqual(out['topics'][0]['features'][0]['state'],'UNKNOWN')

    def test_process_disappeared_and_pid_identity_unknown(self):
        self.write('TESTS/started.json',{'pid':123,'start_ticks':42})
        spec=dict(name='Router',started='TESTS/started.json',result='TESTS/final.json')
        module=types.ModuleType('workers')
        key=(c.__package__+'.workers') if c.__package__ else 'workers'
        for live,expected in (('ABSENT','STOPPED_NO_RESULT'),('REUSED','STOPPED_NO_RESULT'),
                              ('UNKNOWN','UNKNOWN'),('RUNNING','RUNNING')):
            module.process_state=lambda pid,tick,state=live:dict(state=state)
            with patch.dict(sys.modules,{key:module}):out=c._build(self.root,spec)
            self.assertEqual(out['state'],expected)

    def test_route_success_is_not_timing_or_hardware_pass(self):
        self.write('TESTS/final.json',{'returncode':0})
        spec=dict(name='Router',result='TESTS/final.json',qualification='TESTS/timing.json')
        self.assertEqual(c._build(self.root,spec)['state'],'ROUTED')
        self.write('TESTS/timing.json',{'passed':False,'rom_passed':True})
        self.assertEqual(c._build(self.root,spec)['state'],'FAIL')

    def test_hash_change_and_false_status_are_not_relabelled(self):
        self.write('TESTS/proof.json',{'passed':False})
        spec=self.spec();spec['conditions'][0]['equals']=False;spec['status']='FAIL'
        self.assertEqual(c._check(self.root,spec)['status'],'FAIL')
        spec['sha256']='0'*64
        self.assertEqual(c._check(self.root,spec)['status'],'UNKNOWN')


class RegistryUiTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('node'), 'Node.js is required for UI state tests')
    def test_registry_error_preserves_last_valid_snapshot_and_survives_heartbeat(self):
        """Execute the real snapshot/error functions with a minimal DOM adapter."""
        script = r'''
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const source = fs.readFileSync(process.argv[1], 'utf8');
const start = source.indexOf('function acceptSnapshot(');
const end = source.indexOf('async function refresh(');
assert(start >= 0 && end > start);
const nodes = new Map();
function element(id) {
  if (!nodes.has(id)) nodes.set(id, {
    hidden: true, value: 'all', options: [], textContent: '', className: '',
    replaceChildren(...children) { this.options = children; },
    append(child) { this.options.push(child); }
  });
  return nodes.get(id);
}
let renders = 0;
const state = {
  data: null, signature: null, collectionHealthy: false, lastHeartbeat: 0,
  $: element, date: value => value, Date,
  Option: function(text, value) { this.text = text; this.value = value; },
  rememberDisclosures: () => [], restoreDisclosures: () => {},
  overview: () => renders++, renderPerformance: () => renders++, renderFeatures: () => renders++,
  renderWorkers: () => renders++, renderActivity: () => renders++
};
vm.createContext(state);
vm.runInContext(source.slice(start, end), state);
const failed = {topics: [], registry_status: 'ERROR', registry_error: 'Registry exceeds the 1048576-byte limit.'};
state.acceptSnapshot(failed);
assert.equal(state.data, null);
assert.equal(state.collectionHealthy, false);
assert.equal(element('error').hidden, false);
assert.match(element('error').textContent, /Project registry unavailable.*1048576/);
assert.match(element('error').textContent, /No valid project snapshot/);
state.heartbeat('later');
assert.equal(element('error').hidden, false);
const valid = {topics: [], workers: [], registry_status: 'OK', registry_error: null, generated_at: 'now'};
state.acceptSnapshot(valid);
assert.equal(state.data, valid);
assert.equal(state.collectionHealthy, true);
assert.equal(element('error').hidden, true);
assert.equal(renders, 5);
state.acceptSnapshot(failed);
assert.equal(state.data, valid);
assert.equal(element('error').hidden, false);
assert.match(element('error').textContent, /last valid snapshot remains visible/);
state.heartbeat('later');
assert.equal(state.collectionHealthy, false);
assert.equal(element('error').hidden, false);
state.acceptSnapshot({topics: []});
assert.match(element('error').textContent, /missing or invalid/);
state.acceptSnapshot(valid);
assert.equal(state.collectionHealthy, true);
assert.equal(element('error').hidden, true);
assert.equal(renders, 5); // Same valid content need not render again to recover.
'''
        app=Path(__file__).with_name('app.js')
        # No JIT is needed for this state-machine test; V8's executable-code
        # reservation otherwise exceeds the isolated test worker's VM limit.
        result=subprocess.run([shutil.which('node'),'--jitless','-e',script,str(app)],
                              text=True,capture_output=True,timeout=10)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)


if __name__=='__main__':unittest.main(verbosity=2)
