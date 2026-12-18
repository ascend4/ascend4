"""Native sCO2 efficiency checks with QRSlv initialisation and A4SQP."""
import argparse
import csv
import math
import sys
import time

import ascpy


def solve_cycle(sim, solver, **options):
    sim.setSolver(solver)
    params = sim.getParameters()
    for key, value in options.items():
        parameter = next(p for p in params if p.getName() == key)
        if parameter.isStr():
            parameter.setStrValue(value)
        else:
            parameter.setValue(value)
    sim.setParameters(params)
    start = time.monotonic()
    sim.solve(solver, ascpy.SolverReporter())
    elapsed = time.monotonic() - start
    status = sim.getStatus()
    if not (status.isConverged() and status.isOK()):
        raise RuntimeError(f"{solver.getName()} failed after {status.getIterationNum()} iterations")
    return status.getIterationNum(), elapsed


def check_cycle(actual, expected, tolerance):
    if not math.isclose(float(actual), expected, abs_tol=tolerance):
        raise ValueError(f"Expected {expected} +/- {tolerance}, got {float(actual)}")


def run(model, case, decomp):
    sim = model.getSimulation("cycle_" + case, True)
    z = sim.getModel()
    solve_cycle(sim, ascpy.Solver("QRSlv"))
    check_cycle(z.eta, 0.48777911, 1e-6)
    sim.run(model.getMethod(case))
    options = dict(decomp=decomp, hessian="AUTO", safeeval=True)
    if case in ("pressure", "pressure_limit"):
        options.update(variable_scale_priority="START", second_order_correction=True,
                       soc_max_iter=8, elastic_penalty=10., elastic_penalty_max=100.,
                       acceptable_tol=1e-6, acceptable_iter=2)
    iterations, elapsed = solve_cycle(sim, ascpy.Solver("A4SQP"), **options)
    pressure = float(z.PU.outlet.p) / 1e6
    expected_pressure, expected_eta = {
        "pinch": (50., 0.49391913),
        "pressure": (29.895, 0.49792212),
        "pressure_limit": (27.4, 0.49759554),
    }[case]
    if case == "pressure_limit":
        check_cycle(float(z.PU.dp) / 1e6, 20., 1e-5)
    check_cycle(pressure, expected_pressure, 0.05)
    check_cycle(z.DT_RE, 5. if case == "pinch" else 10., 1e-4)
    check_cycle(z.eta, expected_eta, 1e-6)
    check_cycle(z.Edot, 0., 0.1)
    return [case, decomp, iterations, round(elapsed, 4), pressure,
            float(z.DT_RE), float(z.eta), float(z.Edot)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--case", choices=["pinch", "pressure", "pressure_limit"],
                        help="Run one case (default runs pinch and pressure)")
    parser.add_argument("--decomp", choices=["OFF", "PRE", "QUICK", "CHECK", "EXPAND"], default="PRE",
                        help="ASCEND decomposition mode (benchmark default PRE)")
    args = parser.parse_args()
    lib = ascpy.Library()
    lib.load("test/a4sqp/brayton.a4c")
    model = lib.findType("a4sqp_brayton")
    out = csv.writer(sys.stdout)
    out.writerow(["case", "decomp", "iterations", "seconds", "p_MPa", "pinch_K", "eta", "error_W"])
    for case in [args.case] if args.case else ["pinch", "pressure"]:
        out.writerow(run(model, case, args.decomp))


if __name__ == "__main__":
    main()
