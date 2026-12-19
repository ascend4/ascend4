"""Exercise the in-process discovery/reset handoff on predecoded DIAMON2DLS."""

import argparse
import json
import os
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("driver", type=Path, help="A4SQP executable linked for DIAMON2DLS")
    parser.add_argument("case_dir", type=Path, help="directory containing OUTSDIF.d")
    args = parser.parse_args()
    driver = args.driver.resolve()
    env = {k: v for k, v in os.environ.items() if not k.startswith("A4SQP_")}
    env.update(A4SQP_HESSIAN="EXACT_LAGRANGIAN", A4SQP_TOL="1e-7",
               A4SQP_ACCEPTABLE_ITER="5", A4SQP_ACCEPTABLE_TOL="1e-5",
               OPENBLAS_NUM_THREADS="1", OMP_NUM_THREADS="1")

    def solve(mode, budget, iterations, **extra):
        settings = dict(env, A4SQP_TRY_LSQ=mode, A4SQP_LSQ_DISCOVERY_MIB=str(budget),
                        A4SQP_MAX_ITER=str(iterations), **extra)
        run = subprocess.run([driver], cwd=args.case_dir, env=settings,
                             stdout=subprocess.PIPE, text=True, timeout=120)
        result = json.loads(run.stdout.splitlines()[-1])
        assert result["problem"].strip() == "DIAMON2DLS"
        assert "driver_error" not in result, result
        return result

    # A preflight rejection preserves all the ordinary LM handoff metrics.
    control = solve("LM", 1, 22, A4SQP_LSQ_MAX_ITER="20")
    skipped = solve("AUTO", 1, 22)
    assert skipped["discovery_element_hessians"] == skipped["discovery_workspace_reset"] == 0
    for key in ("lsq_handoff_improved", "lsq_iterations", "lsq_objective", "lsq_grad_inf"):
        assert skipped[key] == control[key], key

    # After an actual retry, only the remaining budget is available per SQP attempt.
    exhausted = solve("AUTO", 512, 21, A4SQP_LSQ_MAX_ITER="21")
    assert exhausted["auto_lm_iterations"] == 20 and exhausted["auto_cont_iterations"] == 1
    assert exhausted["termination_reason"] == "lsq_iteration_limit" and not exhausted["sqp_attempts"]
    handoff = solve("AUTO", 512, 22, A4SQP_LSQ_MAX_ITER="21")
    assert handoff["lsq_iterations"] == 21 and handoff["sqp_attempts"]
    assert all(attempt["iterations"] == 1 for attempt in handoff["sqp_attempts"])

    # Continuation repeatedly requests dense Hessians from the fresh workspace.
    solved = solve("AUTO", 512, 200, A4SQP_HESSIAN="AUTO")
    assert solved["discovery_element_hessians"] == solved["discovery_workspace_reset"] == 1
    assert solved["lsq_affine_variables"] == 33 and solved["auto_cont_iterations"] > 1
    assert solved["status"] in (0, 1) and solved["objective_gradient_inf"] <= 1e-5
    print("DIAMON2DLS workspace reset and low-memory handoff passed.")


if __name__ == "__main__":
    main()
