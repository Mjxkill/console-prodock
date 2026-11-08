"""Problem/diagnostic/test-plan semantics, independently from historical badges."""
import copy
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

try:
    from . import collector as c
except ImportError:
    import collector as c


class InvestigationTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory();self.addCleanup(self.tmp.cleanup)
        self.root=Path(self.tmp.name)
        (self.root/'tools/project_dashboard').mkdir(parents=True)
        (self.root/'TESTS').mkdir()
        (self.root/'TESTS/registers.json').write_text('{"read":true}')

    def check(self,status='PASS'):
        return {'level':'hardware','status':status,'evidence':'TESTS/registers.json',
                'detail':'Register read only','conditions':[{'field':'read','equals':True}]}

    def collect(self,investigation=None,include=True):
        topic={'id':'spi','title':'SPI','features':[{'name':'Legacy test',
               'state':'HOST_VALIDATED','tests':[self.check()]}]}
        if include:topic['investigation']=investigation
        (self.root/'tools/project_dashboard/data.json').write_text(json.dumps({'topics':[topic]}))
        with patch.object(c,'_workers',return_value=[]):return c.collect(self.root)

    def test_old_topics_remain_usable_with_explicit_missing_investigation(self):
        result=self.collect(include=False)
        self.assertEqual(result['registry_status'],'OK')
        topic=result['topics'][0]
        self.assertEqual(topic['features'][0]['state'],'HOST_VALIDATED')
        investigation=topic['investigation']
        self.assertEqual(investigation['status'],'MISSING')
        self.assertTrue(investigation['error'])
        self.assertEqual(investigation['problem']['cause_status'],'UNKNOWN')
        self.assertTrue(investigation['problem']['summary'])

    def test_register_observation_does_not_complete_dma_test(self):
        spec={'problem':{'summary':'Slow SD reads','cause_status':'UNKNOWN','cause':'Not isolated'},
              'observations':[{'id':'reg-read','action':'Read SPI registers',
                               'result':'Registers are accessible; no DMA transfer tested.',
                               'check':self.check()}],
              'next_tests':[{'id':'dma-transfer','action':'Transfer 512 bytes using DMA',
                             'expected':'Exact bytes, completion and measured duration',
                             'state':'TODO','dependency':None}]}
        original=copy.deepcopy(spec)
        out=self.collect(spec)['topics'][0]['investigation']
        self.assertEqual(out['status'],'OK')
        self.assertEqual(out['observations'][0]['check']['status'],'PASS')
        self.assertEqual(out['next_tests'][0]['state'],'TODO')
        self.assertEqual(out['next_tests'][0]['check']['status'],'UNKNOWN')
        self.assertEqual(spec,original)

    def test_established_cause_requires_its_own_verified_evidence(self):
        problem={'summary':'Readback failure','cause_status':'ESTABLISHED','cause':'Candidate cause'}
        out=self.collect({'problem':problem})['topics'][0]['investigation']
        self.assertEqual(out['problem']['cause_status'],'UNKNOWN')
        problem['check']=self.check()
        out=self.collect({'problem':problem})['topics'][0]['investigation']
        self.assertEqual(out['problem']['cause_status'],'ESTABLISHED')
        problem['check']['sha256']='0'*64
        out=self.collect({'problem':problem})['topics'][0]['investigation']
        self.assertEqual(out['problem']['cause_status'],'UNKNOWN')

    def test_done_requires_its_own_result_and_can_finish_with_failure(self):
        test={'id':'dma','action':'Run DMA','expected':'No corruption','state':'DONE'}
        out=self.collect({'next_tests':[test]})['topics'][0]['investigation']
        self.assertEqual(out['next_tests'][0]['state'],'UNKNOWN')
        test['check']=self.check('FAIL')
        out=self.collect({'next_tests':[test]})['topics'][0]['investigation']
        self.assertEqual(out['next_tests'][0]['state'],'DONE')
        self.assertEqual(out['next_tests'][0]['check']['status'],'FAIL')

    def test_blocked_and_reported_running_are_not_inferred_from_workers(self):
        spec={'next_tests':[{'id':'blocked','action':'Run on board','expected':'Readback',
                           'state':'BLOCKED','dependency':'Await working kernel'},
                          {'id':'running','action':'Timed transfer','expected':'Capture',
                           'state':'RUNNING','dependency':None}]}
        out=self.collect(spec)['topics'][0]['investigation']
        self.assertEqual(out['next_tests'][0]['state'],'BLOCKED')
        self.assertEqual(out['next_tests'][0]['dependency'],'Await working kernel')
        self.assertEqual(out['next_tests'][1]['state'],'RUNNING')

    def test_absent_fields_are_explicitly_unknown(self):
        out=self.collect({'observations':[{}],'next_tests':[{}]})['topics'][0]['investigation']
        self.assertEqual(out['problem']['cause_status'],'UNKNOWN')
        self.assertTrue(out['observations'][0]['action'])
        self.assertTrue(out['observations'][0]['result'])
        self.assertEqual(out['observations'][0]['check']['status'],'UNKNOWN')
        self.assertEqual(out['next_tests'][0]['state'],'UNKNOWN')
        self.assertTrue(out['next_tests'][0]['expected'])

    def test_malformed_investigation_does_not_erase_the_topic(self):
        for bad in ([],{'problem':[]},{'observations':{}},{'observations':[None]},
                    {'next_tests':[{'state':'MAGIC'}]},
                    {'next_tests':[{'dependency':{}}]},
                    {'problem':{'cause_status':'PROBABLY'}},
                    {'observations':[{'check':42}]}):
            with self.subTest(bad=bad):
                result=self.collect(bad)
                self.assertEqual(result['registry_status'],'OK')
                out=result['topics'][0]['investigation']
                self.assertEqual(out['status'],'ERROR')
                self.assertTrue(out['error'])
                self.assertEqual(result['topics'][0]['features'][0]['state'],'HOST_VALIDATED')

    def test_all_text_is_data_and_evidence_still_has_the_old_bounds(self):
        text='<img src=x onerror=alert(1)>'
        out=self.collect({'problem':{'summary':text},'observations':[
            {'id':text,'action':text,'result':text,'check':self.check()}]})['topics'][0]['investigation']
        self.assertEqual(out['problem']['summary'],text)
        self.assertEqual(out['observations'][0]['result'],text)
        (self.root/'TESTS/registers.json').write_bytes(b' '*(262144+1))
        out=self.collect({'observations':[{'check':self.check()}]})['topics'][0]['investigation']
        self.assertEqual(out['observations'][0]['check']['status'],'UNKNOWN')

    def test_malformed_check_fields_are_not_published_as_statuses(self):
        for field,value in [('status',True),('level',[]),('detail',{}),
                            ('conditions',{}),('contains',5),('evidence',42)]:
            with self.subTest(field=field):
                check=self.check();check[field]=value
                out=self.collect({'observations':[{'check':check}]})['topics'][0]['investigation']
                self.assertEqual(out['status'],'ERROR')


if __name__=='__main__':unittest.main(verbosity=2)
