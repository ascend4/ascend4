"""Keep measured step failures and historical CUTEst results distinguishable."""
import sys
import unittest
from argparse import Namespace
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from run_a4sqp_cutest import classify_result


class StepFailureTest(unittest.TestCase):
    def test_final_operation_takes_priority_over_counters(self):
        result = {"status": -3, "line_search_failures": 5, "qp_failures": 1}
        for reason, expected in [
            ("qp_solve", "qp_failure"),
            ("line_search", "line_search_error"),
            ("qp_construction", "step_computation_error"),
            (None, "line_search_error"),  # Archived JSON has no reason.
        ]:
            with self.subTest(reason=reason):
                run = result if reason is None else dict(result, termination_reason=reason)
                self.assertEqual(classify_result(run, Namespace()), expected)


if __name__ == "__main__":
    unittest.main()
