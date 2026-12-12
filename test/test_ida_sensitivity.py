"""Public Python interface and independent numerical checks of IDA sensitivities."""
import importlib.util
import math
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(importlib.util.find_spec("ascpy"), "Run with ./a4 pytest and built ascpy")
class IdaSensitivities(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        import ascpy

        cls.lib = ascpy.Library()
        if "IDA" not in ascpy.Integrator.getEngines():
            raise unittest.SkipTest("IDA integrator is not built")
        cls.lib.load(str(ROOT / "models/test/ida/sensitivity.a4c"))
        cls.lib.load(str(ROOT / "models/test/ida/sensitivity_events.a4c"))

    def simulation(self, name):
        import ascpy

        sim = self.lib.findType(name).getSimulation(self._testMethodName, True)
        sim.setSolver(ascpy.Solver("QRSlv"))
        sim.setParameter("feastol", 1e-12)
        self.addCleanup(sim.invalidateSystem)
        return sim

    def integrator(self, sim):
        import ascpy

        integ = ascpy.Integrator(sim)
        integ.setEngine("IDA")
        integ.setLinearTimesteps(ascpy.Units("s"), 0, 1, 4)
        integ.setMaxSubSteps(5000)
        integ.setParameter("atolvect", False)
        integ.setParameter("rtol", 1e-11)
        integ.setParameter("atol", 1e-13)
        integ.analyse()
        return integ

    def recording_reporter(self, integ, sample):
        import ascpy

        class Recorder(ascpy.IntegratorReporterCxx):
            def initOutput(self):
                self.rows = []
                return 1

            def updateStatus(self):
                return 1

            def recordObservedValues(self):
                self.rows.append((integ.getCurrentStep(), integ.getCurrentTime(), *sample()))
                return 1

            def closeOutput(self):
                return 1

        reporter = Recorder(integ)
        integ.setReporter(reporter)
        return reporter

    def test_setup_after_solver_selection(self):
        import ascpy

        # The fboard2 fitting driver builds the solver system before its
        # setup methods fix time and parameters and free derivatives.
        typ = self.lib.findType("ida_sensitivity_forcing")
        sim = typ.getSimulation(self._testMethodName, False)
        self.addCleanup(sim.invalidateSystem)
        sim.setSolver(ascpy.Solver("QRSlv"))
        sim.run(typ.getMethod("on_load"))
        m = sim.getModel()
        integ = self.integrator(sim)
        reporter = self.recording_reporter(integ, lambda: (m.x.getRealValue(),))
        if integ.hasForwardSensitivities():
            result = integ.solveWithSensitivities([m.b], [m.x])
            self.assertAlmostEqual(result.getMatrix(4)[0][0], 0.5, delta=1e-8)
        else:
            integ.solve()
        self.assertEqual(len(reporter.rows), 5)
        self.assertAlmostEqual(m.x.getRealValue(), 1.25, delta=1e-8)

    def test_reporting_grids(self):
        import ascpy

        sim = self.simulation("ida_sensitivity")
        m = sim.getModel()
        integ = self.integrator(sim)
        units = ascpy.Units("s")
        reporter = self.recording_reporter(integ, lambda: (
            m.x.getRealValue(), m.x.der.getRealValue(), m.z.getRealValue()))
        sparse = [2, 2.25, 2.5, 2.75, 3]
        dense = [2 + i / 128 for i in range(129)]
        irregular = sorted(sparse + [2 + 1e-11, 2 + 1e-9, 2.37, 2.5 + 1e-8, 3 - 1e-9])

        def run(times, forward):
            m.t.setRealValue(2)
            m.x.setRealValue(1.5625)
            m.x.der.setRealValue(0)
            m.z.setRealValue(0)
            integ.setTimesteps(units, times)
            if forward:
                result = integ.solveWithSensitivities([m.k], [m.x, m.z])
                self.assertEqual(list(result.getTimes()), times)
            else:
                integ.solve()
            self.assertEqual([(i, t) for i, t, *_ in reporter.rows], list(enumerate(times)))
            self.assertEqual((integ.getCurrentTime(), integ.getCurrentStep()), (3, len(times) - 1))
            values = {}
            for i, t, x, xp, z in reporter.rows:
                exact = 1.5625 * math.exp(-2 * (t - 2))
                self.assertAlmostEqual(x, exact, delta=1e-8)
                self.assertAlmostEqual(xp, -2 * exact, delta=1e-7)
                self.assertAlmostEqual(z, 3 * exact, delta=1e-8)
                values[t] = (x, xp, z)
                if forward:
                    (sx,), (sz,) = result.getMatrix(i)
                    dx = -(t - 2) * exact / 1.5
                    self.assertAlmostEqual(sx, dx, delta=1e-8)
                    self.assertAlmostEqual(sz, exact + 3 * dx, delta=1e-8)
                    values[t] += (sx, sz)
            return values

        for forward in (False, True):
            if forward and not integ.hasForwardSensitivities():
                continue
            reference = run(sparse, forward)
            for times in (dense, irregular):
                with self.subTest(forward=forward, samples=len(times)):
                    actual = run(times, forward)
                    for t in sparse:
                        self.assertEqual(actual[t], reference[t])

    def test_invalid_grid_preserves_previous_samples(self):
        import ascpy

        sim = self.simulation("ida_sensitivity")
        integ = self.integrator(sim)
        units = ascpy.Units("s")
        reporter = self.recording_reporter(integ, lambda: ())
        integ.setLinearTimesteps(units, 0, 3, 30)
        for bad in ([], [0], [0, 1, 1], [0, 1, 0.5], [0, math.inf], [math.nan, 1]):
            with self.assertRaises(RuntimeError):
                integ.setTimesteps(units, bad)
        integ.solve()
        self.assertEqual(len(reporter.rows), 31)
        self.assertEqual(reporter.rows[-1], (30, 3.0))

    def test_ordinary_reports_near_and_at_boundary(self):
        import ascpy

        try:
            ascpy.Solver("LRSlv").getIndex()
        except RuntimeError:
            self.skipTest("LRSlv is required for boundary events")
        self.lib.load(str(ROOT / "models/test/ida/event_side.a4c"))
        boundary = 0.1 + 1e-7
        for end in (boundary, 0.3):
            sim = self.simulation("ida_event_rising_inclusive")
            m = sim.getModel()
            x = m.x[1]
            integ = self.integrator(sim)
            grid = [0, boundary - 1e-9, boundary]
            if end > boundary:
                grid.extend([boundary + 1e-9, end])
            integ.setTimesteps(ascpy.Units("s"), grid)
            reporter = self.recording_reporter(integ, lambda: (x.getRealValue(), x.der.getRealValue()))
            integ.solve()
            # Extra event microstates are expected at the boundary only.
            self.assertEqual([t for _, t, _, _ in reporter.rows if t != boundary],
                             [t for t in grid if t != boundary])
            for _, t, value, speed in reporter.rows:
                self.assertAlmostEqual(value, t + max(t - boundary, 0), delta=1e-10)
                if t != boundary:
                    self.assertAlmostEqual(speed, 1 if t < boundary else 2, delta=1e-9)
            self.assertEqual(integ.getCurrentTime(), end)
            self.assertTrue(m.on[1].getBoolValue())
            self.assertAlmostEqual(x.der.getRealValue(), 2, delta=1e-9)

    def event_simulation(self, suffix):
        import ascpy

        try:
            ascpy.Solver("LRSlv").getIndex()
        except RuntimeError:
            self.skipTest("LRSlv is required for boundary events")
        sim = self.simulation("ida_sensitivity_" + suffix)
        return sim, sim.getModel()

    def assertRow(self, actual, expected, tol=2e-8):
        self.assertEqual(len(actual), len(expected))
        for got, want in zip(actual, expected):
            self.assertAlmostEqual(got, want, delta=tol)

    def test_event_switch(self):
        import ascpy

        # A continuous state can have a discontinuous fixed-time derivative.
        sim, m = self.event_simulation("switch")
        integ = self.integrator(sim)
        if not integ.hasForwardSensitivities():
            self.skipTest("IDAS is not enabled")
        grid = [0, 0.5 - 1e-9, 0.5, 0.5 + 1e-9, 1]
        integ.setTimesteps(ascpy.Units("s"), grid)
        reporter = self.recording_reporter(integ, lambda: (m.x.getRealValue(),))
        result = integ.solveWithSensitivities([m.a, m.c], [m.x], [m.x])
        self.assertEqual(tuple(result.getTimes()), tuple(grid))
        self.assertEqual(result.getNumEvents(), 1)
        self.assertEqual(result.getEventName(0), "trip")
        self.assertEqual(result.getEventDirection(0), 1)
        self.assertAlmostEqual(result.getEventTime(0), 0.5, delta=1e-12)
        self.assertAlmostEqual(result.getEventRate(0), 2, delta=1e-10)
        self.assertRow(result.getEventTimeDerivatives(0), [-0.25, 0.5, -0.5])
        self.assertRow(result.getEventLimit(0, False)[0], [0.5, 0, 1])
        self.assertRow(result.getEventLimit(0, True)[0], [1, -1, 2])
        for side in (False, True):
            self.assertRow(result.getEventMatrix(0, side)[0], [0, 1, 0])
        self.assertEqual(result.getSampleEvent(2), 0)
        self.assertEqual(result.getSampleEvent(1), -1)
        with self.assertRaisesRegex(RuntimeError, "moving event"):
            result.getMatrix(2)
        for bad in (-1, 1):
            with self.assertRaises(IndexError):
                result.getEventLimit(bad, True)
        self.assertRow(result.getMatrix(1)[0], [grid[1], 0, 1])
        self.assertRow(result.getMatrix(3)[0], [2*grid[3], -1, 2])
        self.assertRow(result.getMatrix(4)[0], [2, -1, 2])
        self.assertTrue(m.high.getBoolValue())
        self.assertAlmostEqual(reporter.rows[-1][1], 1)
        self.assertAlmostEqual(reporter.rows[-1][2], 3)

    def test_strict_direct_guard(self):
        # At the reported root c - t == 0. The direction selects the
        # outgoing branch even for the strict comparison c - t < 0.
        for forward in (False, True):
            sim, m = self.event_simulation("strict")
            integ = self.integrator(sim)
            reporter = self.recording_reporter(integ, lambda: ())
            if forward:
                if not integ.hasForwardSensitivities():
                    continue
                result = integ.solveWithSensitivities([m.a, m.c], [m.x], [m.x])
                self.assertEqual(result.getNumEvents(), 1)
                self.assertEqual(result.getEventDirection(0), -1)
                self.assertAlmostEqual(result.getEventRate(0), -1)
                self.assertRow(result.getEventTimeDerivatives(0), [0, 1, 0])
                self.assertRow(result.getMatrix(4)[0], [1.5, -2, 1])
            else:
                integ.solve()
            self.assertAlmostEqual(m.x.getRealValue(), 3)

    def test_inactive_guard(self):
        sim, m = self.event_simulation("switch")
        m.c.setRealValue(3)
        integ = self.integrator(sim)
        if not integ.hasForwardSensitivities():
            self.skipTest("IDAS is not enabled")
        reporter = self.recording_reporter(integ, lambda: ())
        result = integ.solveWithSensitivities([m.a, m.c], [m.x])
        self.assertEqual(result.getNumEvents(), 0)
        self.assertRow(result.getMatrix(4)[0], [1, 0])

    def test_event_reset(self):
        for scheduled in (True, False):
            sim, m = self.event_simulation("reset")
            integ = self.integrator(sim)
            if not integ.hasForwardSensitivities():
                self.skipTest("IDAS is not enabled")
            reporter = self.recording_reporter(integ, lambda: (m.x.getRealValue(),))
            params = [m.a, m.r] if scheduled else [m.a, m.c, m.r]
            result = integ.solveWithSensitivities(params, [m.x], [m.x])
            self.assertEqual(result.getNumEvents(), 1)
            self.assertAlmostEqual(reporter.rows[-1][2], 2.671875)
            if scheduled:
                self.assertRow(result.getEventTimeDerivatives(0), [0, 0, 0])
                self.assertRow(result.getMatrix(2)[0], [0.5, 0, 1])
                self.assertRow(result.getMatrix(4)[0], [1.4375, 1.5625, 1.875])
            else:
                self.assertRow(result.getEventTimeDerivatives(0), [0, 1, 0, 0])
                self.assertRow(result.getEventMatrix(0, True)[0], [0.9375, 4.75, 1.5625, 1.875])
                self.assertRow(result.getMatrix(4)[0], [1.4375, 2.75, 1.5625, 1.875])

    def test_event_endpoint(self):
        import ascpy

        sim, m = self.event_simulation("reset")
        integ = self.integrator(sim)
        if not integ.hasForwardSensitivities():
            self.skipTest("IDAS is not enabled")
        integ.setTimesteps(ascpy.Units("s"), [0, 0.5])
        reporter = self.recording_reporter(integ, lambda: (m.x.getRealValue(),))
        result = integ.solveWithSensitivities([m.c], [m.x])
        self.assertEqual(result.getSampleEvent(1), 0)
        self.assertRow(result.getEventTimeDerivatives(0), [1])
        self.assertRow(result.getEventMatrix(0, False)[0], [2])
        self.assertRow(result.getEventMatrix(0, True)[0], [4.75])
        self.assertAlmostEqual(reporter.rows[-1][2], 1.671875)
        with self.assertRaisesRegex(RuntimeError, "moving event"):
            result.getMatrix(1)

    def test_event_identity(self):
        sim, m = self.event_simulation("identity")
        integ = self.integrator(sim)
        if not integ.hasForwardSensitivities():
            self.skipTest("IDAS is not enabled")
        reporter = self.recording_reporter(integ, lambda: ())
        result = integ.solveWithSensitivities([m.a, m.c], [m.x, m.z], [m.x])
        self.assertRow(result.getEventTimeDerivatives(0), [-0.125, 0.5, -0.25])
        self.assertAlmostEqual(result.getEventRate(0), 2, delta=1e-9)
        for side in (False, True):
            self.assertRow(result.getEventMatrix(0, side)[1], [0, 1, 0])
        for i, t in enumerate(result.getTimes()):
            self.assertRow(result.getMatrix(i)[0], [t, 0, 1])
            self.assertRow(result.getMatrix(i)[1], [t*t, 0, t])

    def test_event_probe(self):
        sim, m = self.event_simulation("probe")
        integ = self.integrator(sim)
        if not integ.hasForwardSensitivities():
            self.skipTest("IDAS is not enabled")
        reporter = self.recording_reporter(integ, lambda: (m.z.getRealValue(),))
        result = integ.solveWithSensitivities([m.u, m.k, m.c, m.r], [m.x, m.z])
        self.assertEqual(result.getNumEvents(), 1)
        self.assertIn("z >= c", result.getEventName(0))
        tau = math.log(2)
        self.assertAlmostEqual(result.getEventTime(0), tau, delta=1e-9)
        self.assertRow(result.getEventTimeDerivatives(0), [-1, -1-tau, 0.5, 0])
        self.assertRow(result.getEventMatrix(0, False)[1], [0, 0, 1, 0])
        self.assertRow(result.getEventMatrix(0, True)[1], [0, 0, 0.75, 2])
        self.assertRow(result.getEventLimit(0, False)[1], [2, 2*(1+tau), 0, 0])
        self.assertRow(result.getEventLimit(0, True)[1], [3, 3*(1+tau), -0.75, 2])
        exact = 0.375 * math.exp(2)
        self.assertAlmostEqual(reporter.rows[-1][2], exact, delta=1e-8)
        self.assertRow(result.getMatrix(4)[1], [2*exact, 4*exact, -exact/2, exact/0.75])
        del reporter, integ

        # Perturb the entire simulation, including INITIAL and the root search.
        def ordinary(name, delta):
            fresh, model = self.event_simulation("probe")
            var = getattr(model, name)
            var.setRealValue(var.getRealValue() + delta)
            solver = self.integrator(fresh)
            rec = self.recording_reporter(solver, lambda: (model.x.getRealValue(), model.z.getRealValue()))
            solver.solve()
            events = [row for row in rec.rows if row[1] not in result.getTimes()]
            self.assertTrue(events)
            self.assertTrue(all(row[1] == events[0][1] for row in events))
            return [events[0][1], *events[-1][2:], *rec.rows[-1][2:]]

        for col, name in enumerate(("u", "k", "c", "r")):
            for h in (1e-3, 2e-4):
                with self.subTest(name=name, step=h):
                    hi, lo = ordinary(name, h), ordinary(name, -h)
                    fd = [(v-w)/(2*h) for v, w in zip(hi, lo)]
                    rows = list(result.getEventMatrix(0, True)) + list(result.getMatrix(4))
                    actual = [result.getEventTimeDerivatives(0)[col], *(row[col] for row in rows)]
                    self.assertRow(actual, fd, tol=35*h*h + 1e-6)

    def test_event_rejections(self):
        for model in ("tie", "flat"):
            sim, m = self.event_simulation(model)
            integ = self.integrator(sim)
            if not integ.hasForwardSensitivities():
                self.skipTest("IDAS is not enabled")
            reporter = self.recording_reporter(integ, lambda: ())
            with self.assertRaises(RuntimeError):
                integ.solveWithSensitivities([], [m.x], [m.x])
            self.assertAlmostEqual(m.t.getRealValue(), 0.5, delta=1e-10)
        for model in ("switch", "strict"):
            sim, m = self.event_simulation(model)
            m.c.setRealValue(0)
            integ = self.integrator(sim)
            reporter = self.recording_reporter(integ, lambda: ())
            with self.assertRaises(RuntimeError):
                integ.solveWithSensitivities([m.c], [m.x])
            self.assertEqual(m.t.getRealValue(), 0)

    def test_prescribed_and_capability(self):
        import ascpy

        sim = self.simulation("ida_sensitivity")
        m = sim.getModel()
        integ = self.integrator(sim)
        reporter = ascpy.IntegratorReporterNull(integ)
        integ.setReporter(reporter)
        version = integ.getEngineVersion("IDA")
        self.assertEqual(integ.hasForwardSensitivities(), "backend IDAS;" in version)
        if not integ.hasForwardSensitivities():
            self.assertIn("backend IDA;", version)
            with self.assertRaisesRegex(RuntimeError, "IDAS"):
                integ.solveWithSensitivities([m.k], [m.x])
            self.assertEqual(m.t.getRealValue(), 0)
            integ.solve()
            self.assertAlmostEqual(m.x.getRealValue(), 1.5625 * math.exp(-2), delta=1e-8)
            return
        # Aliases cannot be separate directions. A rejected request must
        # leave the next run independent of it.
        with self.assertRaises(RuntimeError):
            integ.solveWithSensitivities([m.k, m.rate], [m.x])
        result = integ.solveWithSensitivities([m.rate], [m.z, m.x], [m.x])
        self.assertEqual(tuple(result.getTimes()), (0, 0.25, 0.5, 0.75, 1))
        for index in (-1, 5):
            with self.assertRaises(IndexError):
                result.getMatrix(index)
        self.assertAlmostEqual(result.getMatrix(0)[0][0], 1.5625, delta=1e-8)
        self.assertAlmostEqual(result.getMatrix(2)[0][0], 0, delta=1e-8)
        m.t.setRealValue(0)
        m.x.setRealValue(2)
        second = integ.solveWithSensitivities([], [m.x], [m.x])
        del reporter, integ
        self.assertAlmostEqual(second.getMatrix(4)[0][0], math.exp(-2), delta=1e-8)
        self.assertAlmostEqual(result.getMatrix(4)[0][1], 3 * math.exp(-2), delta=1e-8)

    def test_nonlinear_initial_and_mass(self):
        sim = self.simulation("ida_sensitivity_nonlinear")
        m = sim.getModel()
        inputs = [m.a, m.b, m.u, m.k]
        outputs = [m.x, m.z]
        def sample():
            return tuple(v.getRealValue() for v in outputs)

        integ = self.integrator(sim)
        if not integ.hasForwardSensitivities():
            self.skipTest("IDAS is not enabled")
        reporter = self.recording_reporter(integ, sample)
        result = integ.solveWithSensitivities(inputs, outputs)
        self.assertEqual(len(reporter.rows), 5)
        self.assertAlmostEqual(result.getMatrix(0)[0][0], -0.4, delta=1e-8)
        self.assertAlmostEqual(result.getMatrix(0)[1][1], 1, delta=1e-8)
        m.t.setRealValue(0)
        m.u.setRealValue(1.5 + 0.25)
        repeated = integ.solveWithSensitivities([m.u], [m.x])
        self.assertAlmostEqual(repeated.getMatrix(0)[0][0], 1 / math.sqrt(7.25), delta=1e-8)
        m.u.setRealValue(1.5)
        del reporter, integ

        # Use fresh ordinary integrators so INITIAL runs on each side.
        def trajectory(var, value):
            m.t.setRealValue(0)
            m.x.setRealValue(1)
            var.setRealValue(value)
            plain = self.integrator(sim)
            recorder = self.recording_reporter(plain, sample)
            plain.solve()
            self.assertEqual(len(recorder.rows), 5)
            return [row[2:] for row in recorder.rows]

        for col, var in enumerate(inputs):
            original = var.getRealValue()
            for h in (1e-3, 2e-4):
                plus = trajectory(var, original + h)
                minus = trajectory(var, original - h)
                var.setRealValue(original)
                for i, (hi, lo) in enumerate(zip(plus, minus)):
                    jac = result.getMatrix(i)
                    for row in range(2):
                        fd = (hi[row] - lo[row]) / (2 * h)
                        with self.subTest(h=h, sample=i, row=row, col=col):
                            self.assertAlmostEqual(jac[row][col], fd, delta=1e-6)


if __name__ == "__main__":
    unittest.main()
