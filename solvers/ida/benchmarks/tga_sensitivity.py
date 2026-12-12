#!/usr/bin/env python3
"""Check IDA on two fboard2 iron models using the current ASCEND runtime.

Run via ./a4 script solvers/ida/benchmarks/tga_sensitivity.py -- --help.
The model directory may be extracted with git archive. No fitting data needed.
"""
import argparse
import json
import math
import multiprocessing
import os
from pathlib import Path
import sys

from tga import load_x49, x49_source


TRANSPORT = ('k_bed_multiplier', 'k_part_multiplier', 'k_fb_multiplier', 'd_int_multiplier')


def trajectory(ascpy, typ, times, solver, *, x49=False, forward=False, change=None):
    """Recreate and initialise the model for every ordinary or tangent run."""
    sim = typ.getSimulation('probe', False)
    try:
        # Match the fitting driver's order. FIX and FREE in the setup methods
        # must reach IDA even when QRSlv has already built the solver system.
        sim.setSolver(ascpy.Solver('QRSlv'))
        sim.run(typ.getMethod('on_load'))
        model = sim.getModel()
        if x49:
            sim.run(typ.getMethod('setup_X49'))
            model = model.core
        if change:
            name, factor = change
            var = getattr(model, name)
            var.setRealValue(var.getRealValue() * factor)
        inputs = [getattr(model, name) for name in (TRANSPORT if x49 else ('k_ref',))]
        values = [v.getRealValue() for v in inputs]
        output = model.reduction_degree
        integ = ascpy.Integrator(sim)
        integ.setEngine('IDA')
        integ.setTimesteps(ascpy.Units('s'), times)
        integ.setMaxSubSteps(100000)
        params = integ.getParameters()
        by_name = {p.getName(): p for p in params}
        by_name['linsolver'].setStrValue(solver)
        by_name['rtol'].setRealValue(1e-8)
        by_name['atolvect'].setBoolValue(False)
        by_name['atol'].setRealValue(1e-10)
        integ.setParameters(params)
        integ.analyse()
        rows = []

        class Reporter(ascpy.IntegratorReporterCxx):
            def initOutput(self): return 1
            def updateStatus(self): return 1
            def closeOutput(self): return 1
            def recordObservedValues(self):
                rows.append((integ.getCurrentTime(), output.getRealValue()))
                return 1

        reporter = Reporter(integ)
        integ.setReporter(reporter)
        if forward:
            result = integ.solveWithSensitivities(inputs, [output])
            if list(result.getTimes()) != times:
                raise ValueError('Sensitivity times differ from the requested grid')
            rows = [row + tuple(result.getMatrix(i)[0]) for i, row in enumerate(rows)]
        else:
            integ.solve()
        if [row[0] for row in rows] != times or not all(math.isfinite(v) for r in rows for v in r):
            raise ValueError('Invalid report times or non-finite trajectory')
        return values, {r[0]: r[1:] for r in rows}, integ.getNumVars()
    finally:
        sim.invalidateSystem()


def check_firstorder(ascpy, lib, models, forward):
    lib.load(str(models / 'johnpye/iron/firstorder.a4c'))
    typ = lib.findType('firstorder_shrinking_core')
    times = [0., 1e-9, 3., 4., 72., 72.00000001, 139., 300.]
    (k,), rows, _ = trajectory(ascpy, typ, times, 'DENSE', forward=forward)
    # The fixture fixes T = T_ref, so the front speed is k_ref.
    state_error = max(abs(row[0] - (1 - (1 - k*t)**3)) for t, row in rows.items())
    if state_error > 1e-7:
        raise ValueError(f'Shrinking-core state error {state_error:g}')
    metrics = {'max_state_error': state_error}
    if forward:
        error = max(abs(row[1] - 3*t*(1 - k*t)**2) for t, row in rows.items())
        if error > 1e-4:
            raise ValueError(f'Shrinking-core derivative error {error:g}')
        metrics['max_derivative_error'] = error
    return metrics


def x49_run(args, grid, forward=False, change=None):
    sys.setdlopenflags(os.RTLD_GLOBAL | os.RTLD_NOW)
    import ascpy

    lib = ascpy.Library()
    typ = load_x49(lib, x49_source(args.cells, args.radial))
    return trajectory(ascpy, typ, grid, args.solver, x49=True, forward=forward, change=change)


def check_x49(args, workers):
    uniform = [args.end * i / args.samples for i in range(args.samples)] + [args.end]
    sparse = [uniform[i * args.samples // 3] for i in range(4)]
    extra = [args.end / 3 * t for t in (1e-9, 0.125, 1.00000001, 2.99999999)]
    times = sorted(set(uniform + extra))

    def run(grid, forward=False, change=None):
        label = 'forward' if forward else 'ordinary'
        if change:
            label = f'{change[0]} multiplied by {change[1]:g}'
        print(f'X49 {label} with {len(grid)} reports', file=sys.stderr, flush=True)
        return workers.apply(x49_run, (args, grid, forward, change))

    metrics = {}
    for forward in ((False,) if args.ordinary else (False, True)):
        _, few, _ = run(sparse, forward=forward)
        inputs, rows, n = run(times, forward=forward)
        mode = 'forward' if forward else 'ordinary'
        diff = max(abs(a-b) for t in sparse for a, b in zip(rows[t], few[t]))
        metrics[mode + '_grid_difference'] = diff
        if diff > 1e-12:
            raise ValueError(f'{mode} reporting grids disagree by {diff:g}')
        if not forward:
            ordinary = rows
    metrics.update(unknowns=n, end=args.end, samples=len(times), reduction_degree=rows[times[-1]][0])
    if args.ordinary:
        return metrics
    state_error = max(abs(rows[t][0] - ordinary[t][0]) for t in times)
    if state_error > 1e-7:
        raise ValueError(f'Ordinary and forward trajectories disagree by {state_error:g}')
    metrics['max_state_difference'] = state_error
    for j, (name, value) in enumerate(zip(TRANSPORT, inputs), start=1):
        column = [rows[t][j] for t in times]
        peak = max(map(abs, column))
        if not peak:
            raise ValueError(f'Unexpected zero derivative for {name}')
        metrics[name] = {'final_derivative': column[-1]}
        for h in (0.01, 0.005):
            _, plus, _ = run(times, change=(name, 1 + h))
            _, minus, _ = run(times, change=(name, 1 - h))
            fd = [(plus[t][0] - minus[t][0]) / (2*h*value) for t in times]
            error = max(abs(a-b) for a, b in zip(column, fd)) / peak
            if not math.isfinite(error) or error > 1e-3:
                raise ValueError(f'{name} at relative step {h:g} has scaled error {error:g}')
            metrics[name][f'scaled_error_{h:g}'] = error
    return metrics


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--models', type=Path, required=True, help='fboard2 models directory')
    ap.add_argument('--cells', type=int, default=3)
    ap.add_argument('--radial', type=int, default=3)
    ap.add_argument('--end', type=float, default=3, help='X49 integration horizon in seconds')
    ap.add_argument('--samples', type=int, default=30, help='Uniform intervals before inserting extra times')
    ap.add_argument('--solver', choices=['AUTO', 'DENSE', 'KLU'], default='AUTO')
    ap.add_argument('--ordinary', action='store_true', help='Check only states and grids, also on plain IDA')
    args = ap.parse_args()
    if args.cells < 1 or args.radial < 1 or not math.isfinite(args.end) or args.end <= 0 or args.samples < 3:
        ap.error('cells, radial and end must be positive, with at least three intervals')
    models = args.models.resolve()
    os.environ['ASCENDLIBRARY'] = str(models) + os.pathsep + os.environ.get('ASCENDLIBRARY', '')
    sys.setdlopenflags(os.RTLD_GLOBAL | os.RTLD_NOW)
    import ascpy

    lib = ascpy.Library()
    if 'IDA' not in ascpy.Integrator.getEngines():
        ap.error('The IDA integrator is unavailable')
    result = dict(engine=ascpy.Integrator.getEngineVersion('IDA'), cells=args.cells,
                  radial=args.radial, solver=args.solver)
    result['firstorder'] = check_firstorder(ascpy, lib, models, not args.ordinary)
    # Each side of a finite difference starts with a clean compiler, including
    # the per-type declarative LINK table. Run serially for modest memory use.
    with multiprocessing.get_context('spawn').Pool(1, maxtasksperchild=1) as workers:
        result['X49'] = check_x49(args, workers)
    print(json.dumps(result, indent=2, allow_nan=False))


if __name__ == '__main__':
    main()
