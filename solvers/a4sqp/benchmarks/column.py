"""Optimise reflux on the native column demos and check against a QRSlv design."""
import argparse
import csv
import math
import sys
import time

import ascpy


def initialise(model, name):
    sim = model.getSimulation(name, False)
    sim.run(model.getMethod("on_load"))
    sim.run(model.getMethod("self_test"))
    # The inherited method targets the column. Build the whole study next.
    sim.invalidateSystem()
    return sim, sim.getModel().study


def configure(sim, solver, **options):
    sim.setSolver(solver)
    params = sim.getParameters()
    for name, value in options.items():
        p = next(p for p in params if p.getName() == name)
        if p.isStr():
            p.setStrValue(value)
        else:
            p.setValue(value)
    sim.setParameters(params)


def solve(sim, solver):
    start = time.monotonic()
    cpu_start = time.process_time()
    sim.solve(solver, ascpy.SolverReporter())
    cpu = time.process_time() - cpu_start
    elapsed = time.monotonic() - start
    status = sim.getStatus()
    if not (status.isOK() and status.isConverged()):
        raise RuntimeError(f"{solver.getName()} failed after {status.getIterationNum()} iterations")
    return status.getIterationNum(), elapsed, cpu


def check_column(sim, model, tower):
    sim.run(model.getMethod("check_self"))
    for j in tower.VLE_set.getSetValue():
        for phase in ("liquid1", "vapor"):
            if not 0 < float(tower.Tray[j].state.phase_fraction[phase]) < 1:
                raise ValueError(f"Missing {phase} on stage {j}")
    feed, dist, bottoms = tower.feed, tower.distillate, tower.bottoms
    for component in tower.components.getSetValue():
        key = str(component)
        error = float(feed.f[key]) - float(dist.f[key]) - float(bottoms.f[key])
        if not abs(error) <= 1e-5:
            raise ValueError(f"{key} balance error of {error:g} mol/s")
    net_heat = float(tower.Qin_reboiler) + float(tower.Qin_condenser)
    error = float(feed.H_flow) + net_heat - float(dist.H_flow) - float(bottoms.H_flow)
    if not abs(error) <= 1:
        raise ValueError(f"Energy balance error of {error:g} W")


def reference(model, returned_ratio=None):
    """Solve at the purity limit and replay the design with the original phase equations."""
    sim, study = initialise(model, "reference")
    qr = ascpy.Solver("QRSlv")
    configure(sim, qr, feastol=1e-8)
    study.reflux.setFixed(False)
    study.purity.setFixedValue(float(study.target))
    solve(sim, qr)
    check_column(sim, model, study.tower)
    ratio, duty = float(study.reflux), float(study.tower.Qin_reboiler)
    # Verify the direction of both slopes independently of SQP.
    study.purity.setFixed(False)
    for sign in (-1, 1):
        study.reflux.setFixedValue(ratio + sign * 1e-3)
        solve(sim, qr)
        if not (sign * (float(study.purity) - float(study.target)) > 0
                and sign * (float(study.tower.Qin_reboiler) - duty) > 0):
            raise ValueError("The purity limit does not identify the expected local minimum")
    replay = None
    if returned_ratio is not None:
        study.reflux.setFixedValue(returned_ratio)
        solve(sim, qr)
        check_column(sim, model, study.tower)
        replay = float(study.purity), float(study.tower.Qin_reboiler)
    return ratio, duty, replay


def optimise(model, args):
    sim, study = initialise(model, "design")
    if not args.allow_disappearance:
        sim.run(study.getType().getMethod("both_phases"), study)
    sim.run(model.getMethod("scale_self"))
    solve(sim, ascpy.Solver("QRSlv"))
    sim.run(study.getType().getMethod("design"), study)
    solver = ascpy.Solver("A4SQP")
    # The linear duty objective has a zero Hessian. Keep the QP regularised
    # and permit feasibility corrections after the purity limit is restored.
    # The acetone case took much shorter steps with ordinary row scaling.
    configure(sim, solver, decomp=args.decomp, hessian="EXACT_OBJ", hess_reg=1e-6,
              hess_fallback_ratio=0., qp_iteration_limit=12000, max_iter=48,
              second_order_correction=True, soc_max_iter=8, feas_tol=5e-6,
              scaleopt="ROW_2NORM_T5" if args.case == "abc" else "ROW_2NORM",
              elastic_penalty_max=1000., safeeval=True, progress_log=True)
    if args.presolve:
        sim.presolve(solver)
        return
    iterations, elapsed, cpu = solve(sim, solver)
    ratio, purity = float(study.reflux), float(study.purity)
    duty = float(study.tower.Qin_reboiler)
    target = float(study.target)
    ref_ratio, ref_duty, (qr_purity, qr_duty) = reference(model, ratio)
    for name, actual, expected, tol in (
            ("reflux", ratio, ref_ratio, 1e-4),
            ("purity", purity, target, 1e-5),
            ("duty (W)", duty, ref_duty, 5.),
            ("replayed purity", qr_purity, target, 1e-5),
            ("replayed duty (W)", qr_duty, ref_duty, 5.)):
        if not math.isclose(actual, expected, rel_tol=0., abs_tol=tol):
            raise ValueError(f"Unexpected {name} of {actual:.9g}, QRSlv reference {expected:.9g}. "
                             f"A4SQP duty {duty / 1000:.6f} kW, reference {ref_duty / 1000:.6f} kW")
    if min(purity, qr_purity) < target - 1e-7:
        raise ValueError(f"Purity below {target:g} at reflux {ratio:.9g}")
    check_column(sim, model, study.tower)
    out = csv.writer(sys.stdout)
    out.writerow(["case", "decomp", "iterations", "seconds", "cpu_seconds", "reflux",
                  "purity", "duty_kW", "delta_W", "qr_purity", "qr_duty_kW"])
    out.writerow([args.case, args.decomp, iterations, round(elapsed, 4), round(cpu, 4),
                  ratio, purity, duty / 1000, duty - ref_duty, qr_purity, qr_duty / 1000])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--case", choices=["mw", "c567", "simple", "abc"], default="mw")
    parser.add_argument("--decomp", choices=["OFF", "PRE", "QUICK", "CHECK", "EXPAND"], default="EXPAND")
    parser.add_argument("--allow-disappearance", action="store_true",
                        help="Retain the original phase complementarity equations in SQP")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--presolve", action="store_true", help="Report the initial partition and stop")
    group.add_argument("--reference", action="store_true", help="Run only the independent QRSlv checks")
    args = parser.parse_args()
    lib = ascpy.Library()
    lib.load("test/a4sqp/column.a4c")
    model = lib.findType("a4sqp_column_" + args.case)
    if args.reference:
        ratio, duty, _ = reference(model)
        print(f"{args.case} QRSlv reflux={ratio:.9f} duty={duty / 1000:.6f} kW")
    else:
        optimise(model, args)


if __name__ == "__main__":
    main()
