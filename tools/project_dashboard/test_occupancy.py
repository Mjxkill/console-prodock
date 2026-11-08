"""Measured intervals, not planned work; monotonic and process reuse cases."""
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import occupancy as o
import sample_workers as s

class OccupancyTest(unittest.TestCase):
    def history(self,samples):return dict(schema=1,boot_id='boot',samples=samples)
    def sample(self,t=0,ids=('a','b'),valid=True):
        return dict(t=t,active=list(ids),valid=valid,stamp='2026-11-04T00:00:00Z',excluded={})
    def test_zero_history_unknown(self):
        r=o.calculate(self.history([self.sample()]),0,'boot')
        self.assertIsNone(r['ratio']);self.assertEqual(r['status'],'PARTIAL')
    def test_ratio_capacity_and_coverage(self):
        r=o.calculate(self.history([self.sample(0),self.sample(5)]),5,'boot')
        self.assertEqual(r['ratio'],.5);self.assertEqual(r['covered_s'],5)
        self.assertEqual(r['coverage'],5/900);self.assertEqual(r['target'],.8)
    def test_fifteen_minute_complete(self):
        r=o.calculate(self.history([self.sample(t,('a','b','c','d')) for t in range(0,901,5)]),900,'boot')
        self.assertEqual(r['ratio'],1);self.assertEqual(r['status'],'COMPLETE')
    def test_rolling_window_clips(self):
        r=o.calculate(self.history([self.sample(t) for t in range(0,916,5)]),915,'boot')
        self.assertEqual(r['covered_s'],900);self.assertEqual(r['slot_seconds'],1800)
    def test_gap_not_counted(self):
        r=o.calculate(self.history([self.sample(0),self.sample(30)]),30,'boot')
        self.assertIsNone(r['ratio']);self.assertEqual(r['covered_s'],0)
    def test_monotonic_not_wall_clock(self):
        a,b=self.sample(0),self.sample(5);a['stamp']='2099-01-01';b['stamp']='1970-01-01'
        self.assertEqual(o.calculate(self.history([a,b]),5,'boot')['covered_s'],5)
    def test_reversed_or_future_time_error(self):
        for rows,now in (([self.sample(5),self.sample(0)],5),([self.sample(10)],5)):
            self.assertEqual(o.calculate(self.history(rows),now,'boot')['status'],'ERROR')
    def test_pid_reuse_not_same_execution(self):
        r=o.calculate(self.history([self.sample(0,('pid1start1',)),self.sample(5,('pid1start2',))]),5,'boot')
        self.assertEqual(r['slot_seconds'],0)
    def test_end_failure_stops_counting(self):
        r=o.calculate(self.history([self.sample(0,('a',)),self.sample(5,()),self.sample(10,())]),10,'boot')
        self.assertEqual(r['slot_seconds'],0)
    def test_stale_no_extrapolation(self):
        r=o.calculate(self.history([self.sample(0),self.sample(5)]),30,'boot')
        self.assertEqual(r['status'],'STALE');self.assertEqual(r['covered_s'],5);self.assertIsNone(r['active'])
    def test_cap_error(self):
        self.assertEqual(o.calculate(self.history([self.sample(0,tuple('abcde'))]),0,'boot')['status'],'ERROR')
    def test_unknown_scan_no_coverage(self):
        r=o.calculate(self.history([self.sample(0,valid=False),self.sample(5)]),5,'boot')
        self.assertEqual(r['covered_s'],0)
    def test_reboot_no_old_window(self):
        r=o.calculate(self.history([self.sample()]),0,'newboot');self.assertEqual(r['status'],'STALE')
    def test_append_bounded(self):
        h={}
        for t in range(0,10000,5):h=s.append_sample(h,self.sample(t),'boot')
        self.assertLessEqual(len(h['samples']),o.MAX_SAMPLES)
        self.assertEqual(len(s.append_sample(h,self.sample(10001),'newboot')['samples']),1)
    def row(self,pid=1,ticks=2,state='RUNNING',label='RUNNING'):
        return dict(state=state,runner_status=label,evidence=dict(pid=pid,start_ticks=ticks,opencode_pids=[3],out='TESTS/x'))
    def test_only_running_execution_with_event(self):
        with patch.object(s,'activity_time',return_value=99):
            sample=s.observe(Path('/tmp'),[self.row(),self.row(2,state='REVIEW_PENDING'),self.row(3,label='PREPARING')],100)
        self.assertEqual(len(sample['active']),1)
    def test_event_old_or_future_excluded(self):
        for stamp in (None,0,1001):
            with patch.object(s,'activity_time',return_value=stamp):sample=s.observe(Path('/tmp'),[self.row()],1000)
            self.assertEqual(sample['active'],[]);self.assertEqual(sample['excluded']['unproven_or_stale'],1)
    def test_new_start_ticks_new_key(self):
        with patch.object(s,'activity_time',return_value=99):
            a=s.observe(Path('/tmp'),[self.row(ticks=2)],100);b=s.observe(Path('/tmp'),[self.row(ticks=4)],100)
        self.assertNotEqual(a['active'],b['active'])
    def test_sampler_cap_not_claim_extra_capacity(self):
        with patch.object(s,'activity_time',return_value=99):
            a=s.observe(Path('/tmp'),[self.row(pid=i) for i in range(5)],100)
        self.assertFalse(a['valid']);self.assertTrue(a['capacity_exceeded']);self.assertEqual(len(a['active']),4)
    def test_event_tail_no_text_exposure(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);(p/'isolation').mkdir();(p/'isolation/audit.jsonl').write_text(json.dumps(dict(event='tool_start',monotonic=123,args='SECRET'))+'\n{"partial":')
            self.assertEqual(s.activity_time(p),123)

if __name__=='__main__':unittest.main()
