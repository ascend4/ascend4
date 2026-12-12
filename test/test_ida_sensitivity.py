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
