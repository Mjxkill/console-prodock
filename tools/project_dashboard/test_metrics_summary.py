import math
import unittest
from metrics_summary import summarize

class SummaryTests(unittest.TestCase):
    def row(self, **kw):
        row = dict(run_id='r1', task_id='t1', model='glm-5.3-flash', mode='execution',
                   status='FAILED', truncated=False, failure_kind='unknown',
                   requests=4, tool_calls=2, tests=3, test_failures=1,
                   elapsed_s=10, queue_s=None, review=None)
        row.update(kw)
        return row
    def one(self, **kw):
        return summarize([self.row(**kw)])[0]
    def test_empty(self): self.assertEqual(summarize([]), [])
    def test_group_identity(self):
        rows=summarize([self.row(),self.row(run_id='r2',mode='review'),self.row(run_id='r3',model='deepseek-v4.1-flash')])
        self.assertEqual({(r['model'],r['mode']) for r in rows},{('glm-5.3-flash','execution'),('glm-5.3-flash','review'),('deepseek-v4.1-flash','execution')})
    def test_tasks_attempts(self):
        r=summarize([self.row(),self.row(run_id='r2'),self.row(run_id='r3',task_id='t2')])[0]
        self.assertEqual((r['attempts'],r['missions']),(3,2))
    def test_partial_counter(self):
        r=summarize([self.row(),self.row(run_id='r2',requests=None)])[0]
        self.assertEqual(r['requests'],{'value':4,'known':1,'total':2})
    def test_unknown_not_zero(self):
        r=self.one(requests=None,elapsed_s=None,review=None)
        self.assertEqual(r['requests'],{'value':None,'known':0,'total':1})
        self.assertEqual(r['duration']['median_s'],None)
        self.assertEqual(r['quality']['mean'],None)
    def test_real_zero_known(self):
        self.assertEqual(self.one(requests=0)['requests'],{'value':0,'known':1,'total':1})
    def test_numbers_reject_bool_negative_nan(self):
        for bad in (True,-1,float('inf'),float('nan'),'5'):
            r=self.one(requests=bad,elapsed_s=bad)
            self.assertIsNone(r['requests']['value']);self.assertIsNone(r['duration']['median_s'])
    def test_duration_even_median(self):
        r=summarize([self.row(elapsed_s=n,run_id=str(n)) for n in (10,20,30,40)])[0]
        self.assertEqual(r['duration'],{'median_s':25,'p90_s':40,'known':4,'total':4})
    def test_status_not_quality(self):
        r=self.one(status='FAILED',failure_kind='infrastructure')
        self.assertEqual(r['failed'],1);self.assertEqual(r['infrastructure_failures'],1)
        self.assertEqual(r['quality']['known'],0);self.assertIsNone(r['quality']['mean'])
    def test_unknown_failure_attribution(self):
        r=self.one();self.assertEqual(r['unknown_failures'],1)
        self.assertEqual(r['infrastructure_failures'],0)
    def test_truncation_not_technical_score(self):
        r=self.one(status='MODEL_INCOMPLETE',truncated=True)
        self.assertEqual(r['truncated'],1);self.assertEqual(r['quality']['known'],0)
    def test_validated_scores_only(self):
        r=self.one(review={'state':'ACCEPTED','score':87,'review_s':3,'rework_s':None})
        self.assertEqual(r['quality'],{'mean':87,'known':1,'total':1})
        self.assertEqual(r['review_seconds']['value'],3)
        self.assertIsNone(r['rework_seconds']['value'])
    def test_unverified_score_rejected(self):
        for state in ('REVIEW_UNKNOWN',None):
            self.assertIsNone(self.one(review={'state':state,'score':99})['quality']['mean'])
    def test_score_bounds(self):
        for score in (-1,101,True,float('nan')):
            self.assertIsNone(self.one(review={'state':'ACCEPTED','score':score})['quality']['mean'])
    def test_completed_not_accepted(self):
        r=self.one(status='COMPLETED_REVIEW_PENDING_VALIDATION')
        self.assertEqual(r['completed'],1);self.assertEqual(r['review_pending'],1)
        self.assertEqual(r['accepted'],0)
    def test_review_counters(self):
        r=summarize([self.row(run_id='a',review={'state':'ACCEPTED_AFTER_CHANGES','score':70}),self.row(run_id='b',review={'state':'REJECTED','score':20})])[0]
        self.assertEqual((r['accepted'],r['accepted_after_changes'],r['rejected']),(1,1,1))
    def test_nonmutating_stable_order(self):
        x=[self.row(model='z'),self.row(model='a')];before=repr(x)
        self.assertEqual([r['model'] for r in summarize(x)],['a','z']);self.assertEqual(repr(x),before)

if __name__=='__main__':unittest.main()
