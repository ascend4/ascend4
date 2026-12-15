"""Check the settings passed to the compiled driver without requiring CUTEst."""
import os
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import run_a4sqp_cutest as runner


class RunnerOptionsTest(unittest.TestCase):
    def test_qp_limit_inheritance(self):
        key = "A4SQP_QP_ITERATION_LIMIT"
        for env, argv, expected in [
            ({}, [], None),
            ({key: "345"}, [], "345"),
            ({key: "345"}, ["--a4sqp-qp-iteration-limit", "0"], "0"),
        ]:
            with self.subTest(expected=expected), patch.dict(os.environ, env, clear=True):
                with patch.object(runner, "install_cutest_package", side_effect=StopIteration) as install:
                    with self.assertRaises(StopIteration):
                        runner.main(["BT2", *argv])
                    self.assertEqual(install.call_args.args[2].get(key), expected)
