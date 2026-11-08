"""Agent-owned extra behavioral tests for metrics_summary.summarize.

These encode contract details not covered by the protected suite: mode bucket
normalization, nearest-rank p90, bool/negative/inf rejection for durations,
review_pending rules, failed-status variants with trusted failure_kind,
integer-vs-float counter validation, truncation-by-status, sorting by
(model, mode), deep non-mutation, and inclusive score bounds.
"""
import copy
import unittest

from metrics_summary import summarize


def row(**kw):
    """Build one sanitized attempt row with contract-default fields."""
    base = dict(run_id='r1', task_id='t1', model='glm-5.3-flash',
                mode='execution', status='FAILED', truncated=False,
                failure_kind='unknown', requests=4, tool_calls=2, tests=3,
                test_failures=1, elapsed_s=10, queue_s=None, review=None)
    base.update(kw)
    return base


def one(**kw):
    """Summarize a single row and return its only group."""
    return summarize([row(**kw)])[0]


class BucketTests(unittest.TestCase):
    def test_legacy_mode_bucket(self):
        rows = summarize([row(mode=None), row(mode='legacy_unspecified'),
                          row(mode='')])
        self.assertEqual([(r['model'], r['mode']) for r in rows],
                         [('glm-5.3-flash', 'legacy_unspecified')])
        self.assertEqual(rows[0]['attempts'], 3)
        unknown = summarize([row(mode='execution'), row(mode=None)])
        self.assertEqual([(r['model'], r['mode']) for r in unknown],
                         [('glm-5.3-flash', 'execution'),
                          ('glm-5.3-flash', 'legacy_unspecified')])

    def test_bare_row_all_unknown(self):
        r = summarize([{}])[0]
        self.assertEqual(r['mode'], 'legacy_unspecified')
        self.assertEqual((r['attempts'], r['missions']), (1, 0))
        self.assertEqual(r['requests'],
                         {'value': None, 'known': 0, 'total': 1})
        self.assertEqual(r['duration'],
                         {'median_s': None, 'p90_s': None, 'known': 0,
                          'total': 1})
        self.assertEqual(r['quality'], {'mean': None, 'known': 0, 'total': 1})

    def test_sort_by_model_then_mode(self):
        rows = summarize([row(model='b', mode='review', run_id='1'),
                          row(model='a', mode='review', run_id='2'),
                          row(model='b', mode='execution', run_id='3')])
        self.assertEqual([(r['model'], r['mode']) for r in rows],
                         [('a', 'review'), ('b', 'execution'),
                          ('b', 'review')])


class CounterTests(unittest.TestCase):
    def test_queue_seconds_floats_and_bool(self):
        r = summarize([row(queue_s=1.5, run_id='a'),
                       row(queue_s=2.5, run_id='b'),
                       row(queue_s=True, run_id='c')])[0]
        self.assertEqual(r['queue_seconds'],
                         {'value': 4.0, 'known': 2, 'total': 3})

    def test_int_counter_rejects_float(self):
        """Floats are not integer counts; unknown stays null; 0 is real data."""
        r = summarize([row(requests=4.0, tool_calls=1.5, run_id='a'),
                       row(requests=None, tool_calls=None, run_id='b'),
                       row(requests=6, tool_calls=0, run_id='c')])[0]
        self.assertEqual(r['requests'], {'value': 6, 'known': 1, 'total': 3})
        self.assertEqual(r['tool_calls'], {'value': 0, 'known': 1, 'total': 3})

    def test_duration_bool_negative_inf_rejected(self):
        r = one(elapsed_s=True, queue_s=-2,
                review={'state': 'ACCEPTED', 'score': 50, 'review_s': -1,
                        'rework_s': float('inf')})
        for name in ('queue_seconds', 'review_seconds', 'rework_seconds'):
            self.assertEqual(r[name], {'value': None, 'known': 0, 'total': 1})
        self.assertEqual(r['duration']['known'], 0)
        self.assertIsNone(r['duration']['median_s'])
        self.assertIsNone(r['duration']['p90_s'])

    def test_review_minutes_fields(self):
        r = one(review={'state': 'ACCEPTED', 'score': 60, 'review_s': 2,
                        'rework_s': 3.5})
        self.assertEqual(r['review_seconds'],
                         {'value': 2, 'known': 1, 'total': 1})
        self.assertEqual(r['rework_seconds'],
                         {'value': 3.5, 'known': 1, 'total': 1})

    def test_test_failures_not_quality(self):
        r = one(test_failures=5, tests=5)
        self.assertEqual(r['test_failures'],
                         {'value': 5, 'known': 1, 'total': 1})
        self.assertEqual(r['quality'], {'mean': None, 'known': 0, 'total': 1})


class DurationTests(unittest.TestCase):
    def test_p90_nearest_rank_odd(self):
        r = summarize([row(elapsed_s=v, run_id=str(v))
                       for v in (1, 2, 3)])[0]
        self.assertEqual(r['duration']['median_s'], 2)
        self.assertEqual(r['duration']['p90_s'], 3)

    def test_p90_ten_values(self):
        r = summarize([row(elapsed_s=v, run_id=str(v))
                       for v in range(10)])[0]
        self.assertEqual(r['duration']['median_s'], 4.5)
        self.assertEqual(r['duration']['p90_s'], 8)

    def test_partial_duration_known(self):
        r = summarize([row(elapsed_s=30, run_id='a'),
                       row(elapsed_s=None, run_id='b')])[0]
        self.assertEqual(r['duration'],
                         {'median_s': 30, 'p90_s': 30, 'known': 1, 'total': 2})


class StatusTests(unittest.TestCase):
    def test_failed_status_variants_trusted_kind(self):
        r = summarize([row(status='POLICY_FAILED', failure_kind=None,
                           run_id='a'),
                       row(status='TEST_INFRASTRUCTURE_FAILED',
                           failure_kind='other', run_id='b')])[0]
        self.assertEqual(r['failed'], 2)
        self.assertEqual(r['infrastructure_failures'], 0)
        self.assertEqual(r['unknown_failures'], 0)

    def test_infrastructure_on_policy_failure(self):
        r = one(status='POLICY_FAILED', failure_kind='infrastructure')
        self.assertEqual(r['failed'], 1)
        self.assertEqual(r['infrastructure_failures'], 1)
        self.assertEqual(r['unknown_failures'], 0)

    def test_truncation_by_status_only(self):
        r = one(status='INCOMPLETE_LENGTH', truncated=False)
        self.assertEqual(r['truncated'], 1)
        self.assertEqual(r['completed'], 0)
        truthy = one(truncated='yes')
        self.assertEqual(truthy['truncated'], 0)

    def test_review_pending_rules(self):
        self.assertEqual(one(status='COMPLETED')['review_pending'], 1)
        self.assertEqual(one(status='COMPLETED',
                             review={'state': 'REJECTED',
                                     'score': 10})['review_pending'], 0)
        self.assertEqual(one(status='COMPLETED',
                             review={'state': 'REVIEW_UNKNOWN',
                                     'score': 90})['review_pending'], 1)
        self.assertEqual(one(status='FAILED')['review_pending'], 0)
        self.assertEqual(one(
            status='COMPLETED',
            review={'state': 'REVIEW_INCONCLUSIVE',
                    'score': 55})['review_pending'], 0)

    def test_accepted_includes_after_changes(self):
        r = summarize([row(review={'state': 'ACCEPTED', 'score': 80},
                           run_id='a'),
                       row(review={'state': 'ACCEPTED_AFTER_CHANGES',
                                   'score': 60}, run_id='b')])[0]
        self.assertEqual((r['accepted'], r['accepted_after_changes'],
                          r['rejected']), (2, 1, 0))

    def test_review_inconclusive_scores(self):
        r = one(review={'state': 'REVIEW_INCONCLUSIVE', 'score': 55})
        self.assertEqual(r['quality'], {'mean': 55, 'known': 1, 'total': 1})

    def test_score_bounds_inclusive(self):
        self.assertEqual(one(review={'state': 'REJECTED',
                                     'score': 0})['quality']['mean'], 0)
        self.assertEqual(one(review={'state': 'ACCEPTED',
                                     'score': 100})['quality']['mean'], 100)

    def test_missions_ignores_unknown_ids(self):
        r = summarize([row(task_id=None, run_id='a'),
                       row(task_id='', run_id='b'),
                       row(task_id='t1', run_id='c'),
                       row(task_id='t1', run_id='d')])[0]
        self.assertEqual((r['attempts'], r['missions']), (4, 1))


class PurityTests(unittest.TestCase):
    def test_deep_non_mutation(self):
        x = [row(review={'state': 'ACCEPTED', 'score': 5, 'review_s': 1,
                         'rework_s': None}), row()]
        snapshot = copy.deepcopy(x)
        summarize(x)
        self.assertEqual(x, snapshot)

    def test_empty_input(self):
        self.assertEqual(summarize([]), [])
        self.assertEqual(summarize(None), [])


if __name__ == '__main__':
    unittest.main()
