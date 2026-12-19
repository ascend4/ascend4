"""Check the settings passed to the compiled driver without requiring CUTEst."""
import os
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import run_a4sqp_cutest as runner


class RunnerOptionsTest(unittest.TestCase):
    def test_lsq_mode_validation(self):
        for env, argv in [({}, ["--try-lsq", "AUTOO"]), ({"A4SQP_TRY_LSQ": "AUTOO"}, [])]:
            with self.subTest(argv=argv), patch.dict(os.environ, env, clear=True):
                with patch.object(runner, "install_cutest_package", side_effect=StopIteration) as install:
                    with patch("sys.stderr"), self.assertRaises(SystemExit) as error:
                        runner.main(["EXP2B", *argv])
                    self.assertEqual(error.exception.code, 2)
                    install.assert_not_called()

        for mode, expected in [("off", "OFF"), ("0", "OFF"), ("auto", "AUTO")]:
            with self.subTest(mode=mode), patch.dict(os.environ, clear=True):
                with patch.object(runner, "install_cutest_package", side_effect=StopIteration) as install:
                    with self.assertRaises(StopIteration):
                        runner.main(["EXP2B", "--try-lsq", mode])
                    self.assertEqual(install.call_args.args[2]["A4SQP_TRY_LSQ"], expected)

    def test_lsq_options(self):
        for argv, expected in [
            ([], (None, None, "1")),
            (["--lsq-damping-update", "MINPACK", "--lsq-lambda-init", "0.25",
              "--no-lsq-scaled-stationarity"], ("MINPACK", "0.25", "0")),
        ]:
            with self.subTest(argv=argv), patch.dict(os.environ, A4SQP_LSQ_SCALED_STATIONARITY="1", clear=True):
                with patch.object(runner, "install_cutest_package", side_effect=StopIteration) as install:
                    with self.assertRaises(StopIteration):
                        runner.main(["EXP2B", *argv])
                    env = install.call_args.args[2]
                    self.assertEqual(tuple(env.get("A4SQP_LSQ_" + name) for name in
                                           ("DAMPING_UPDATE", "LAMBDA_INIT", "SCALED_STATIONARITY")), expected)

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
