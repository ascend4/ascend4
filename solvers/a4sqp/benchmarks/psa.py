#!/usr/bin/env python3
"""Compare A4SQP partitions on the physical PSA cycle and replay each design with QRSlv."""
import argparse
import csv
import math
import sys
import time

import ascpy


MODES = ("OFF", "PRE", "QUICK", "CHECK", "EXPAND")
CASES = ("recovery", "pressure")


class Cycle:
    """Use the original square model, with no objective or recovery bound."""

    def __init__(self, model):
        self.sim = model.getSimulation("cycle", True)
        self.model = model
        self.m = self.sim.getModel()
        self.psi = float(self.m.carbon.p_ref)
        self.target = float(self.m.data.recovery["pe0"])
        self.solver = ascpy.Solver("QRSlv")
        self.sim.setSolver(self.solver)
        self.sim.setParameter("feastol", 1e-9)
        self.solve()

    def solve(self):
        self.sim.solve(self.solver, ascpy.SolverReporter())
        status = self.sim.getStatus()
        if not (status.isConverged() and status.isOK()):
            raise RuntimeError("QRSlv failed to close the PSA cycle")

    def at(self, pressure):
        # Warm-start large pressure changes along the same physical branch.
        start = float(self.m.PH) / self.psi
        steps = max(1, math.ceil(abs(pressure - start) / 50))
        for i in range(1, steps + 1):
            self.m.PH.setFixedValue((start + (pressure - start) * i / steps) * self.psi)
            self.solve()
        self.sim.run(self.model.getMethod("self_test"))
        return float(self.m.recovery), float(self.m.Fproduct)

    def reference(self):
        # Locate the first target crossing and an interior maximum before
        # refining either. This checks the shape over the whole design range.
        grid = list(range(150, 626, 25))
        values = [self.at(p)[0] for p in grid]
        peak = values.index(max(values))
        if not (0 < peak < len(grid) - 1 and values[0] < self.target < values[-1]
                and all(a < b if i < peak else a > b
                        for i, (a, b) in enumerate(zip(values, values[1:])))):
            raise ValueError("Unexpected recovery curve on the pressure grid")
        lo, hi = grid[peak - 1], grid[peak + 1]
        while hi - lo > 0.002:
            a, b = (2 * lo + hi) / 3, (lo + 2 * hi) / 3
            if self.at(a)[0] < self.at(b)[0]:
                lo = a
            else:
                hi = b
        maximum = (lo + hi) / 2
        recovery = self.at(maximum)[0]

        # Invert the square system at the first crossing.
        first = next(i for i, r in enumerate(values) if r >= self.target)
        self.at(grid[first - 1])
        self.m.PH.setFixed(False)
        self.m.recovery.setFixedValue(self.target)
        self.solve()
        minimum = float(self.m.PH) / self.psi
        self.m.recovery.setFixed(False)
        if not (grid[first - 1] < minimum <= grid[first]
                and self.at(minimum - 1)[0] < self.target < self.at(minimum + 1)[0]):
            raise ValueError("QRSlv did not find the first recovery crossing")
        return {"recovery": (maximum, recovery), "pressure": (minimum, self.target)}


class Diagnostics:
    """Collect the partition and the reason for any CHECK rejection."""

    def __init__(self, progress):
        self.progress = progress
        self.reset()

    def reset(self):
        self.partition = {}
        self.rejected = None

    def __call__(self, severity, filename, line, message):
        if message.startswith("(A4SQP progress) "):
            if "decomp " in message or "view: " in message:
                for field in message.replace(",", " ").split():
                    name, _, value = field.partition("=")
                    if name and value.isdecimal():
                        self.partition[name] = value
            if self.progress:
                print(message, file=sys.stderr)
        elif message.startswith("A4SQP POST variable 'recovery' has value "):
            self.rejected = float(message.partition("has value ")[2].split()[0])
            if self.progress:
                print(message, file=sys.stderr)
        elif self.rejected is not None and message.startswith("A4SQP CHECK failed the POST check"):
            if self.progress:
                print(message, file=sys.stderr)
        elif severity not in (0, 1, 8):
            print(message, file=sys.stderr)
        return 0


def optimise(model, case, mode, cycle, reference, log):
    log.reset()
    sim = model.getSimulation("design", False)
    sim.run(model.getMethod("initialise"))
    sim.run(model.getMethod("design"))
    sim.setParameter("decomp", mode)
    sim.setParameter("progress_log", True)
    m = sim.getModel()
    initial = float(m.recovery)
    expect_rejection = case == "pressure" and mode == "CHECK"
    start = time.process_time()
    try:
        sim.solve(ascpy.Solver("A4SQP"), ascpy.SolverReporter())
    except RuntimeError:
        if not (expect_rejection and log.rejected is not None):
            raise
    cpu = time.process_time() - start
    status = sim.getStatus()
    pressure = float(m.PH) / cycle.psi
    qr_recovery, qr_product = cycle.at(pressure)
    if expect_rejection:
        # A failed POST restores the original outputs. Never report them as
        # calculated at the rejected pressure.
        if (status.isConverged() or status.isOK() or float(m.recovery) != initial
                or not math.isclose(pressure, 150) or not qr_recovery < cycle.target
                or log.rejected is None or not math.isclose(qr_recovery, log.rejected)):
            raise ValueError("Expected CHECK to reject the low-pressure recovery")
        result, recovery, product = "post_rejected", "", ""
    else:
        if not (status.isOK() and status.isConverged()):
            raise RuntimeError(f"{case} {mode} failed")
        sim.run(model.getMethod("self_test"))
        result, recovery, product = "solved", float(m.recovery), float(m.Fproduct)
        ref_pressure, ref_recovery = reference[case]
        if not (abs(pressure - ref_pressure) < (0.2 if case == "recovery" else 0.001)
                and abs(qr_recovery - ref_recovery) < 1e-8
                and abs(recovery - qr_recovery) < 1e-8 and abs(product - qr_product) < 1e-5):
            raise ValueError(f"{case} {mode} disagrees with the QRSlv reference")
    p = log.partition
    return [case, mode, result, p.get("pre", 0), p["vars"], p["rels"], p.get("post", 0),
            p.get("added_vars", 0), status.getIterationNum(), round(cpu, 4), pressure,
            recovery, product, qr_recovery]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--case", choices=CASES, help="Run one design (default both)")
    parser.add_argument("--decomp", choices=MODES, help="Run one partition policy (default all)")
    parser.add_argument("--progress", action="store_true", help="Print A4SQP progress to stderr")
    parser.add_argument("--reference", action="store_true", help="Only run the QRSlv reference")
    args = parser.parse_args()
    lib = ascpy.Library()
    lib.load("psa/psa_part1_physical.a4c" if args.reference else "test/a4sqp/psa.a4c")
    reporter = ascpy.getReporter()
    log = Diagnostics(args.progress)
    reporter.setPythonErrorCallback(log)
    try:
        cycle = Cycle(lib.findType("psa_part1_physical"))
        reference = cycle.reference()
        out = csv.writer(sys.stdout)
        if args.reference:
            out.writerow(["case", "psia", "recovery"])
        else:
            out.writerow(["case", "decomp", "status", "pre", "opt_vars", "opt_rels", "post",
                          "added_vars", "iterations", "cpu_s", "psia", "recovery", "H2_mol_s", "qr_recovery"])
        for case in (args.case,) if args.case else CASES:
            if args.reference:
                out.writerow([case, *reference[case]])
                continue
            model = lib.findType("a4sqp_psa_" + case)
            for mode in (args.decomp,) if args.decomp else MODES:
                out.writerow(optimise(model, case, mode, cycle, reference, log))
    finally:
        reporter.clearPythonErrorCallback()


if __name__ == "__main__":
    main()
