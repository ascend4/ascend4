"""Exercise the AUTO constrained least-squares retry on predecoded ANTWERP."""
import argparse
import json
import math
import os
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("driver", type=Path, help="A4SQP executable linked for ANTWERP")
    parser.add_argument("case_dir", type=Path, help="directory containing OUTSDIF.d")
    args = parser.parse_args()
    driver = args.driver.resolve()
    env = {k: v for k, v in os.environ.items() if not k.startswith("A4SQP_")}
    env.update(A4SQP_SCALEOPT="AUTO", A4SQP_KKT_CONVERGENCE="1", A4SQP_RESTORATION="1",
               A4SQP_TOL="1e-7", A4SQP_ACCEPTABLE_TOL="1e-5", A4SQP_ACCEPTABLE_ITER="5",
               A4SQP_QP_ITERATION_LIMIT="2000", A4SQP_REDUCED_GRADIENT_POLISH_MODE="FALLBACK",
               A4SQP_DUMP_X="1", OPENBLAS_NUM_THREADS="1", OMP_NUM_THREADS="1")

    def solve(mode="AUTO", hessian="EXACT_LAGRANGIAN", **options):
        settings = dict(env, A4SQP_TRY_LSQ=mode, A4SQP_HESSIAN=hessian, **options)
        run = subprocess.run([driver], cwd=args.case_dir, env=settings, capture_output=True,
                             text=True, timeout=30)
        result = json.loads(run.stdout.splitlines()[-1])
        assert result["problem"].strip() == "ANTWERP"
        return result

    for hessian in ("BFGS_LAGRANGIAN", "EXACT_OBJ", "EXACT_LAGRANGIAN", "AUTO"):
        options = {"A4SQP_FEASIBILITY_START": "FIRST"} if hessian == "AUTO" else {}
        result = solve(hessian=hessian, **options)
        assert result["ordinary_sqp"]["termination_reason"] == "iteration_limit"
        ordinary = result["ordinary_sqp"]
        assert 1 <= ordinary["returned_attempt"] <= len(ordinary["sqp_attempts"])
        assert result["constrained_lsq_accepted"] == 1 and result["status"] in (0, 1)
        assert 0 < result["constrained_lsq_jacobians"] <= 64
        assert len(result["sqp_attempts"]) == 1
        assert result["returned_attempt"] == 1
        assert result["sqp_attempts"][0]["hessian"] == "GAUSS_NEWTON"
        assert result["sqp_attempts"][0]["iterations"] <= 64
        assert math.isclose(result["final_objective_check"], 3245.24064234, rel_tol=0, abs_tol=1e-5)
        assert max(result["max_constraint_violation"], result["kkt_error"]) <= 1e-5

    # Exhaust the retry budget. The caller must receive the ordinary SQP result.
    control = solve(mode="OFF", A4SQP_MAX_ITER="2")
    rejected = solve(A4SQP_MAX_ITER="2")
    assert control["constrained_lsq_screened"] == 0
    assert rejected["constrained_lsq_jacobians"] > 0 and rejected["constrained_lsq_accepted"] == 0
    for field in ("status", "returned_attempt", "sqp_attempts", "objective", "kkt_error", "final_x"):
        assert rejected[field] == control[field], field
    assert solve(A4SQP_VARIABLE_SCALE_PRIORITY="MODEL")["constrained_lsq_screened"] == 0


if __name__ == "__main__":
    main()
