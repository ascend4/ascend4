"""Compare the native bounded fit with a predecoded CUTEst EXP2B executable."""

import argparse
import json
import math
import os
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("driver", type=Path, help="A4SQP executable linked for EXP2B")
    parser.add_argument("case_dir", type=Path, help="directory containing OUTSDIF.d")
    args = parser.parse_args()
    import ascpy

    root = Path(__file__).resolve().parents[4]
    library = ascpy.Library()
    library.load(str(root / "models/test/a4sqp/lsq_basic.a4c"))
    model = library.findType("lsq_exp2b")
    solver = ascpy.Solver("A4SQP")
    env = {k: v for k, v in os.environ.items() if not k.startswith("A4SQP_")}
    env.update(A4SQP_DUMP_X="1", OPENBLAS_NUM_THREADS="1", OMP_NUM_THREADS="1")

    def compare(nominal=1.0, **options):
        sim = model.getSimulation("exp2b", False)
        sim.run(model.getMethod("on_load_test"))
        sim.getModel().x1.setNominal(nominal)
        sim.getModel().x2.setNominal(nominal)
        sim.setSolver(solver)
        for key, value in options.items():
            sim.setParameter(key, value)
        sim.presolve(solver)
        while sim.getStatus().isReadyToSolve():
            if sim.iterate():
                break
        status = sim.getStatus()
        point = [float(sim.getModel().x1), float(sim.getModel().x2)]
        settings = env | {"A4SQP_" + k.upper(): str(v) for k, v in options.items()}
        settings["A4SQP_X_SCALE"] = str(nominal)
        proc = subprocess.run([args.driver.resolve()], cwd=args.case_dir, env=settings,
                              text=True, capture_output=True, timeout=30)
        result = json.loads(proc.stdout.splitlines()[-1])
        assert result["problem"].strip() == "EXP2B"
        assert result["status"] in (0, -1), result
        assert status.isConverged() == (result["status"] == 0), options
        assert status.hasExceededIterationLimit() == (result["status"] == -1), options
        assert status.getIterationNum() == result["iterations"], options
        # SIFDecode rounds the observations in the data file.
        assert all(math.isclose(x, y, abs_tol=1e-9) for x, y in zip(point, result["final_x"])), options
        sim.invalidateSystem()
        return result

    ordinary = compare(try_lsq="OFF")
    default = compare()
    assert not ordinary["used_lsq"] and not default["used_lsq"]
    assert default["lsq_iterations"] == 0 and default["final_x"] == ordinary["final_x"]
    # EXP2B bounds are [0, 20]. At the configured thresholds both
    # adapters should see an unbounded problem and allow default LM.
    unbounded = compare(nlp_lower_bound_inf=0.0, nlp_upper_bound_inf=20.0)
    assert unbounded["finite_var_lower"] == unbounded["finite_var_upper"] == 0
    assert unbounded["used_lsq"] and unbounded["iterations"] == 5
    # An upper infinity threshold of zero must leave zero lower bounds
    # in force. Default LM should therefore hand this problem to SQP.
    lower_only = compare(nlp_upper_bound_inf=0.0)
    assert lower_only["finite_var_lower"] == 2 and lower_only["finite_var_upper"] == 0
    assert lower_only["lsq_iterations"] == 0 and lower_only["status"] == 0
    # A fit reaching tolerance on its last permitted step must not restart.
    last = compare(try_lsq="AUTO", max_iter=1, lsq_max_iter=5, lsq_fallback_start="ORIGINAL")
    assert last["used_lsq"] and last["iterations"] == 5 < ordinary["iterations"]
    assert last["cutest_calls_objgrad"] == 1
    for options in ({"try_lsq": "GAUSS"}, {"lsq_linear_solver": "NORMAL"},
                    {"lsq_lambda_init": 1.0}, {"lsq_damping_update": "TRUST"},
                    {"variable_scale_priority": "START"}):
        options.setdefault("try_lsq", "AUTO")
        fit = compare(max_iter=1, lsq_max_iter=20, **options)
        assert fit["used_lsq"] and fit["status"] == 0, options
        assert max(abs(fit["final_x"][0] - 1), abs(fit["final_x"][1] - 10)) < 1e-6

    scaled = compare(try_lsq="AUTO", nominal=1000.0, max_iter=1, lsq_max_iter=10)
    assert scaled["used_lsq"] and scaled["iterations"] > last["iterations"]
    assert math.isclose(scaled["lsq_grad_inf"], 1000 * scaled["objective_gradient_inf"])
    assert scaled["cutest_calls_objgrad"] == 1

    # A tiny nominal would incorrectly certify the starting point if
    # either adapter retained it when scaling is disabled.
    for mode, reference in (("AUTO", last), ("OFF", ordinary)):
        for priority in ("MODEL", "START"):
            unscaled = compare(try_lsq=mode, scaleopt="NONE", nominal=1e-9,
                               variable_scale_priority=priority)
            assert unscaled["iterations"] == reference["iterations"]
            assert unscaled["final_x"] == reference["final_x"]

    # Use the unbounded variant here so a mistaken fallback to LM would
    # actually run a fit instead of skipping it on account of the bounds.
    unbounded_off = compare(try_lsq="OFF", nlp_lower_bound_inf=0.0, nlp_upper_bound_inf=20.0)
    for mode in ("off", "0"):
        proc = subprocess.run([args.driver.resolve()], cwd=args.case_dir,
                              env=env | {"A4SQP_TRY_LSQ": mode, "A4SQP_NLP_LOWER_BOUND_INF": "0",
                                         "A4SQP_NLP_UPPER_BOUND_INF": "20"},
                              text=True, capture_output=True, timeout=30, check=True)
        result = json.loads(proc.stdout.splitlines()[-1])
        assert result["status"] == result["lsq_iterations"] == 0
        assert result["final_x"] == unbounded_off["final_x"]

    for key in ("TRY_LSQ", "LSQ_LINEAR_SOLVER", "LSQ_DAMPING_UPDATE", "LSQ_FALLBACK_START"):
        proc = subprocess.run([args.driver.resolve()], cwd=args.case_dir,
                              env=env | {"A4SQP_" + key: "MISTYPED"},
                              text=True, capture_output=True, timeout=30)
        assert proc.returncode and key.lower() in proc.stderr.lower() and "MISTYPED" in proc.stderr

    # Stop both stages early so that the start of SQP is observable.
    direct = compare(max_iter=1, try_lsq="OFF")
    original = compare(try_lsq="AUTO", max_iter=1, lsq_max_iter=1, lsq_fallback_start="ORIGINAL")
    improved = compare(try_lsq="AUTO", max_iter=1, lsq_max_iter=1)
    assert not original["lsq_handoff_improved"] and improved["lsq_handoff_improved"]
    assert original["final_x"] == direct["final_x"] != improved["final_x"]


if __name__ == "__main__":
    main()
