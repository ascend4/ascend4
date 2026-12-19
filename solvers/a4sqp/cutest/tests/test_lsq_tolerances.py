"""Check least-squares stopping rules with a predecoded GAUSS1LS driver."""

import argparse
import json
import os
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("driver", type=Path, help="A4SQP executable linked for GAUSS1LS")
    parser.add_argument("case_dir", type=Path, help="directory containing OUTSDIF.d")
    args = parser.parse_args()
    env = {k: v for k, v in os.environ.items() if not k.startswith("A4SQP_")}
    env.update(A4SQP_TRY_LSQ="AUTO", A4SQP_DUMP_X="1", A4SQP_ACCEPTABLE_TOL="1e-5",
               OPENBLAS_NUM_THREADS="1", OMP_NUM_THREADS="1")

    def solve(tolerance, acceptable=5, **overrides):
        settings = dict(env, A4SQP_TOL=tolerance, A4SQP_ACCEPTABLE_ITER=str(acceptable), **overrides)
        proc = subprocess.run([args.driver.resolve()], cwd=args.case_dir, env=settings,
                              capture_output=True, text=True, timeout=30)
        result = json.loads(proc.stdout.splitlines()[-1])
        assert result["problem"].strip() == "GAUSS1LS"
        return result

    # The ordinary fit stalls between the strict and relaxed thresholds.
    relaxed = solve("1e-7")
    assert relaxed["used_lsq"] and not relaxed["lsq_affine_variables"]
    assert 1e-7 < relaxed["lsq_grad_inf"] <= 1e-5
    assert relaxed["status"] == 1, relaxed
    explicit = solve("1e-5", A4SQP_FEAS_TOL="1e-7")
    assert explicit["status"] == 1 and explicit["final_x"] == relaxed["final_x"]
    strict = solve("1e-7", A4SQP_FEAS_TOL="1e-5")
    assert strict["status"] == 0 and strict["lsq_grad_inf"] <= 1e-5

    # With relaxation disabled the strict threshold forces a handoff to SQP.
    fallback = solve("1e-5", acceptable=0, A4SQP_FEAS_TOL="1e-7", A4SQP_STEP_TOL="1e-7")
    assert not fallback["used_lsq"] and fallback["lsq_iterations"] > 0
    assert fallback["sqp_attempts"]

    # Scaling the stationarity test must leave the first trial step intact.
    one_step = dict(A4SQP_MAX_ITER="1", A4SQP_LSQ_MAX_ITER="1", A4SQP_LSQ_LAMBDA_INIT="0.5")
    raw = solve("1e-7", **one_step)
    scaled = solve("1e-7", A4SQP_LSQ_SCALED_STATIONARITY="1", **one_step)
    assert raw["lsq_objective"] == scaled["lsq_objective"]
    assert 0 < scaled["lsq_grad_inf"] < raw["lsq_grad_inf"]

    # Column normalisation crosses the tolerance early. Keep fitting until
    # the original objective passes and share the check with the reporter.
    checked = solve("1e-5", acceptable=0, A4SQP_LSQ_SCALED_STATIONARITY="1")
    assert checked["used_lsq"] and checked["status"] == 0
    assert checked["lsq_grad_inf"] == checked["objective_gradient_inf"] <= 1e-5
    assert checked["cutest_calls_objgrad"] == 1

    # Report the full objective gradient that certified the projected fit.
    projected = solve("1e-7", A4SQP_TRY_LSQ="PROJECTED_NEWTON", A4SQP_LSQ_AFFINE_VARS="B1,B3,B6")
    assert projected["used_lsq"] and projected["lsq_affine_variables"] == 3
    assert projected["lsq_grad_inf"] == projected["objective_gradient_inf"] <= 1e-5


if __name__ == "__main__":
    main()
