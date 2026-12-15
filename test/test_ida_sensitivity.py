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
        cls.lib.load(str(ROOT / "models/johnpye/dyn/ideal_rebound.a4c"))
        cls.lib.load(str(ROOT / "models/johnpye/dyn/resting_rebound.a4c"))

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
                    self.assertEqual(tuple(result.getOutputValues(i)), (x, z))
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

    def test_logarithmic_reporting_grid(self):
        import ascpy

        sim = self.simulation("ida_sensitivity")
        m = sim.getModel()
        integ = self.integrator(sim)
        reporter = self.recording_reporter(integ, lambda: ())
        m.t.setRealValue(0.1)
        integ.setLogTimesteps(ascpy.Units("s"), 0.1, 1.6, 4)
        if integ.hasForwardSensitivities():
            result = integ.solveWithSensitivities([m.k], [m.x])
            self.assertEqual(list(result.getTimes()), [t for _, t in reporter.rows])
        else:
            integ.solve()
        self.assertEqual([i for i, _ in reporter.rows], list(range(5)))
        self.assertEqual(reporter.rows[0][1], 0.1)
        self.assertEqual(reporter.rows[-1][1], 1.6)
        for i, t in reporter.rows:
            self.assertAlmostEqual(t, 0.1 * 2**i)

    def test_invalid_grid_preserves_previous_samples(self):
        import ascpy

        sim = self.simulation("ida_sensitivity")
        integ = self.integrator(sim)
        units = ascpy.Units("s")
        reporter = self.recording_reporter(integ, lambda: ())
        integ.setLinearTimesteps(units, 0, 3, 30)
        with self.assertRaises(RuntimeError):
            integ.setLinearTimesteps(units, 0, 3, 0)
        for start, end, intervals in ((0, 1, 4), (1, 1, 4), (1, 2, 0)):
            with self.assertRaises(RuntimeError):
                integ.setLogTimesteps(units, start, end, intervals)
        for bad in ([], [0], [0, 1, 1], [0, 1, 0.5], [0, math.inf], [math.nan, 1]):
            with self.assertRaises(RuntimeError):
                integ.setTimesteps(units, bad)
        integ.solve()
        self.assertEqual(len(reporter.rows), 31)
        self.assertEqual(reporter.rows[-1], (30, 3.0))

    def test_ordinary_reports_near_and_at_boundary(self):
        import ascpy

        self.require_lrslv()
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

    def require_lrslv(self):
        import ascpy

        try:
            ascpy.Solver("LRSlv").getIndex()
        except RuntimeError:
            self.skipTest("LRSlv is required for boundary events")

    def event_simulation(self, suffix):
        self.require_lrslv()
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
        self.assertTrue(result.isSampleAmbiguous(2))
        self.assertFalse(result.isSampleAmbiguous(1))
        self.assertRow(result.getOutputValues(2), [1])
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

    def test_coincident_samples(self):
        import ascpy

        sim, m = self.event_simulation("strict")
        integ = self.integrator(sim)
        if not integ.hasForwardSensitivities():
            self.skipTest("IDAS is not enabled")
        grid = [0, 0.5-1e-15, 0.5, 0.5+1e-15, 1]
        integ.setTimesteps(ascpy.Units("s"), grid)
        reporter = self.recording_reporter(integ, lambda: ())
        result = integ.solveWithSensitivities([m.c], [m.x])
        for i in (1, 2, 3):
            self.assertEqual(result.getSampleEvent(i), 0)
            with self.assertRaisesRegex(RuntimeError, "moving event"):
                result.getMatrix(i)
        self.assertRow(result.getMatrix(4)[0], [-2])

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
            self.assertRow(result.getEventOutputValues(0, False), [1.25])
            self.assertRow(result.getEventOutputValues(0, True), [1.671875])
            self.assertEqual(result.isSampleAmbiguous(2), not scheduled)
            self.assertRow(result.getOutputValues(2), [1.25])
            self.assertRow(result.getOutputValues(4), [2.671875])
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

    def test_fixed_threshold(self):
        # At z = c, the two terms in U_z = S_z + zdot*dt cancel for
        # every selected direction. Roundoff here must not create a tie.
        for k in (0.92, 1.38, 1.73):
            sim, m = self.event_simulation("probe")
            m.k.setRealValue(k)
            integ = self.integrator(sim)
            if not integ.hasForwardSensitivities():
                self.skipTest("IDAS is not enabled")
            reporter = self.recording_reporter(integ, lambda: ())
            result = integ.solveWithSensitivities([m.u, m.k], [m.z])
            self.assertRow(result.getEventMatrix(0, False)[0], [0, 0])
            terminal = 0.375*(k*math.exp(k))**2
            self.assertRow(result.getMatrix(4)[0], [2*terminal, 2*terminal*(1+1/k)], 2e-7)

    def test_event_rejections(self):
        for model, root in (("tie", 0.5), ("flat", 0.5), ("flat_direct", 0.5167)):
            sim, m = self.event_simulation(model)
            integ = self.integrator(sim)
            if not integ.hasForwardSensitivities():
                self.skipTest("IDAS is not enabled")
            reporter = self.recording_reporter(integ, lambda: ())
            with self.assertRaises(RuntimeError):
                integ.solveWithSensitivities([], [m.x], [m.x])
            self.assertAlmostEqual(m.t.getRealValue(), root, delta=1e-10)
        for model in ("switch", "strict"):
            sim, m = self.event_simulation(model)
            m.c.setRealValue(0)
            integ = self.integrator(sim)
            reporter = self.recording_reporter(integ, lambda: ())
            with self.assertRaises(RuntimeError):
                integ.solveWithSensitivities([m.c], [m.x])
            self.assertEqual(m.t.getRealValue(), 0)

    def test_event_held_input(self):
        sim, m = self.event_simulation("hold")
        integ = self.integrator(sim)
        if not integ.hasForwardSensitivities():
            self.skipTest("IDAS is not enabled")
        reporter = self.recording_reporter(integ, lambda: ())
        result = integ.solveWithSensitivities([m.a, m.c], [m.x, m.rate], [m.x, m.rate])
        self.assertRow(result.getEventMatrix(0, True)[1], [0.75, 2, 2, 1])
        self.assertRow(result.getMatrix(4)[1], [0.75, 2, 2, 1])
        self.assertRow(result.getMatrix(4)[0], [0.375, 0.5, 2, 1])

    def test_event_cascade(self):
        # The first assignment to held must not change pre(held) in the
        # same batch. The second batch needs the newly projected z.
        for forward in (False, True):
            sim, m = self.event_simulation("cascade")
            integ = self.integrator(sim)
            outputs = [m.x, m.z, m.held, m.old, m.seen]
            reporter = self.recording_reporter(integ, lambda: ())
            if forward:
                if not integ.hasForwardSensitivities():
                    continue
                result = integ.solveWithSensitivities([m.a, m.c, m.r], outputs, [m.x])
                self.assertRow(result.getOutputValues(4), [10.5, 32.5, 0.9375, 1.5, 7.0625])
                self.assertRow(result.getEventOutputValues(0, True)[2:], [0.9375, 1.5, 7.0625])
                self.assertEqual(list(result.getEventActions(0)), ["held", "old", "x", "latched", "seen", "x"])
                self.assertEqual(list(result.getEventActionIterations(0)), [0, 0, 0, 0, 1, 1])
                self.assertRow(result.getEventMatrix(0, True)[0], [3, 13, 7, 6])
                self.assertRow(result.getEventLimit(0, True)[0], [3, 11, 7, 6])
                self.assertRow(result.getMatrix(4)[0], [3.5, 11, 7, 6])
                self.assertRow(result.getMatrix(4)[1], [10.5, 33, 21, 18])
                self.assertRow(result.getMatrix(4)[2], [0.375, 1.5, 1.25, 0.75])
                self.assertRow(result.getMatrix(4)[3], [0, 0, 2, 0])
                self.assertRow(result.getMatrix(4)[4], [2.625, 11.5, 3.75, 5.25])
            else:
                integ.solve()
            self.assertRow([v.getRealValue() for v in outputs], [10.5, 32.5, 0.9375, 1.5, 7.0625])

    def test_event_incidence(self):
        sim, m = self.event_simulation("incidence")
        integ = self.integrator(sim)
        if not integ.hasForwardSensitivities():
            self.skipTest("IDAS is not enabled")
        reporter = self.recording_reporter(integ, lambda: ())
        result = integ.solveWithSensitivities([m.a, m.c], [m.sample, m.x], [m.x])
        self.assertRow(result.getEventMatrix(0, False)[0], [3, 4, 2])
        self.assertRow(result.getEventMatrix(0, True)[0], [1.25, 6, 2.5])
        for i in (0, 1, 3, 4):
            t = result.getTimes()[i]
            x = 0.25 + 2*t
            expected = [2*(1+t), 0, 2] if t < 0.5 else [2*x*t, 0, 2*x]
            self.assertRow(result.getMatrix(i)[0], expected)
            self.assertRow(result.getMatrix(i)[1], [t, 0, 1])

    def test_newly_enabled_guard(self):
        # The tie persists if the only selected input is x(0).
        sim, m = self.event_simulation("delayed_tie")
        integ = self.integrator(sim)
        if not integ.hasForwardSensitivities():
            self.skipTest("IDAS is not enabled")
        reporter = self.recording_reporter(integ, lambda: ())
        result = integ.solveWithSensitivities([], [m.x], [m.x])
        self.assertRow(result.getMatrix(4)[0], [1])

        # At d = c the first transition enables a guard on its surface.
        # The terminal gradients from d < c and d > c disagree. Changing
        # the units of the guard residual must preserve the tie test.
        for factor in (1e-15, 1, 1e14):
            for d, expected in ((0.4, [-2, 0]), (0.5, None), (0.6, [-1, -1])):
                with self.subTest(factor=factor, d=d):
                    sim, m = self.event_simulation("delayed_tie")
                    m.d.setRealValue(d)
                    m.factor.setRealValue(factor)
                    integ = self.integrator(sim)
                    reporter = self.recording_reporter(integ, lambda: ())
                    if expected is None:
                        with self.assertRaises(RuntimeError):
                            integ.solveWithSensitivities([m.c, m.d], [m.x])
                    else:
                        result = integ.solveWithSensitivities([m.c, m.d], [m.x])
                        self.assertRow(result.getMatrix(4)[0], expected)

    def test_guard_after_reset_in_same_batch(self):
        for d, speed in ((1-1e-6, -1), (1, None), (1+1e-6, 3)):
            sim, m = self.event_simulation("reset_tie")
            m.d.setRealValue(d)
            integ = self.integrator(sim)
            if not integ.hasForwardSensitivities():
                self.skipTest("IDAS is not enabled")
            reporter = self.recording_reporter(integ, lambda: ())
            if speed is None:
                with self.assertRaises(RuntimeError):
                    integ.solveWithSensitivities([m.c, m.d], [m.x])
            else:
                result = integ.solveWithSensitivities([m.c, m.d], [m.x])
                self.assertAlmostEqual(m.x.getRealValue(), d + speed*0.5)
                self.assertRow(result.getMatrix(4)[0], [-speed, 1])

    def test_event_memory_guard(self):
        import ascpy

        self.require_lrslv()
        self.lib.load(str(ROOT / "models/test/ida/reinit_discrete.a4c"))
        sim = self.simulation("ida_reinit_discrete_sawtooth")
        m = sim.getModel()
        integ = self.integrator(sim)
        if not integ.hasForwardSensitivities():
            self.skipTest("IDAS is not enabled")
        integ.setTimesteps(ascpy.Units("s"), [0, 1.5, 3, 6])
        reporter = self.recording_reporter(integ, lambda: ())
        with self.assertRaises(RuntimeError):
            integ.solveWithSensitivities([m.period], [m.y])
        result = integ.solveWithSensitivities([m.dperiod], [m.y, m.period, m.t_last_event], [m.y])
        self.assertEqual(result.getNumEvents(), 3)
        for j, t in enumerate((1, 2.5, 4.5)):
            # The j-th period carries j previous increments. Their sum
            # gives the time derivative of this crossing.
            dt = [j*(j+1)/2, -1]
            self.assertAlmostEqual(result.getEventTime(j), t, delta=1e-9)
            self.assertRow(result.getEventTimeDerivatives(j), dt)
            self.assertRow(result.getEventMatrix(j, True)[0], [0, 0])
            self.assertRow(result.getMatrix(j+1)[0], [-dt[0], 1])
            self.assertRow(result.getMatrix(j+1)[1], [j+1, 0])
            self.assertRow(result.getMatrix(j+1)[2], dt)

    def hybrid_example(self, name, grid):
        import ascpy

        self.require_lrslv()
        # These examples run an ordinary integration in on_load. Run only
        # the two setup methods so the initial data are still available.
        typ = self.lib.findType(name)
        sim = typ.getSimulation(self._testMethodName, False)
        self.addCleanup(sim.invalidateSystem)
        sim.run(typ.getMethod("ode_init"))
        sim.run(typ.getMethod("values"))
        sim.setSolver(ascpy.Solver("QRSlv"))
        m = sim.getModel()
        integ = self.integrator(sim)
        integ.setTimesteps(ascpy.Units("s"), grid)
        return sim, m, integ

    def test_overflowing_weir(self):
        # The reverse comparison in the second mode is on the same
        # surface. It stays there at the perturbed switching time.
        self.lib.load(str(ROOT / "models/johnpye/dyn/overflowing_weir.a4c"))
        sim, m, integ = self.hybrid_example("overflowing_weir", [0, 0.5, 0.75, 1.5, 3])
        if not integ.hasForwardSensitivities():
            self.skipTest("IDAS is not enabled")
        reporter = self.recording_reporter(integ, lambda: ())
        result = integ.solveWithSensitivities([m.Fin, m.Fdrain, m.A, m.h_weir, m.alpha],
                                             [m.V, m.Foverflow, m.h], [m.V])
        self.assertEqual(result.getNumEvents(), 1)
        tau = (1-0.3)/1.2
        self.assertAlmostEqual(result.getEventTime(0), tau, delta=1e-9)
        self.assertRow(result.getEventTimeDerivatives(0), [v/1.2 for v in (-tau, tau, 1, 1, 0, -1)])
        for side in (False, True):
            self.assertRow(result.getEventMatrix(0, side)[0], [0, 0, 1, 1, 0, 0])
            self.assertRow(result.getEventMatrix(0, side)[1], [0]*6)
            self.assertRow(result.getEventMatrix(0, side)[2], [0, 0, 0, 1, 0, 0])
        self.assertRow(result.getEventLimit(0, False)[1], [0]*6)
        self.assertRow(result.getEventLimit(0, True)[1], [2.5*tau, -2.5*tau, -2.5, -2.5, 0, 2.5])
        # Above the weir the initial-volume perturbation decays at alpha/A.
        for i, t in enumerate(result.getTimes()):
            decay = math.exp(-2.5*max(0, t-tau))
            self.assertRow([row[-1] for row in result.getMatrix(i)],
                           [decay, 2.5*decay if t > tau else 0, decay])

    def rebound(self, name, grid):
        sim, m, integ = self.hybrid_example(name, grid)
        reporter = self.recording_reporter(integ, lambda: (
            m.y.getRealValue(), m.v.getRealValue(), m.t_last_event.getRealValue()))
        return sim, m, integ, reporter

    def test_ideal_rebound(self):
        grid = [0, 0.2, 0.75, 1.2, 1.5, 2, 2.25, 2.8, 3]
        sim, m, integ, reporter = self.rebound("ideal_rebound", grid)
        if not integ.hasForwardSensitivities():
            self.skipTest("IDAS is not enabled")
        result = integ.solveWithSensitivities([m.e, m.r, m.g], [m.y, m.v, m.t_last_event], [m.y])
        self.assertEqual(result.getNumEvents(), 8)
        e, g = 0.8, 9.81
        first = math.sqrt(3/g)
        impacts = []
        for n in range(1, 5):
            hit, top = 2*n-2, 2*n-1
            t = first * (1 + 2*sum(e**j for j in range(1, n)))
            v = g*first*e**n
            dt = [first*2*sum(j*e**(j-1) for j in range(1, n)), -t/3, -t/(2*g), t/3]
            dv = [n*v/e, -v/3, v/(2*g), v/3]
            impacts.append((t, v, dt, dv))
            self.assertEqual(result.getEventName(hit), "floor_contact")
            self.assertEqual(result.getEventDirection(hit), -1)
            self.assertEqual(list(result.getEventActions(hit)), ["mode", "v", "t_last_event", "mode"])
            self.assertEqual(list(result.getEventActionIterations(hit)), [0, 1, 1, 1])
            self.assertAlmostEqual(result.getEventTime(hit), t, delta=1e-8)
            self.assertRow(result.getEventTimeDerivatives(hit), dt, 1e-7)
            self.assertRow(result.getEventMatrix(hit, True)[0], [0, 1, 0, 0], 1e-7)
            self.assertRow(result.getEventMatrix(hit, True)[1], dv, 1e-7)
            self.assertRow(result.getEventMatrix(hit, True)[2], dt, 1e-7)
            self.assertEqual(result.getEventName(top), "falling")
            self.assertEqual(list(result.getEventActions(top)), [])
            self.assertAlmostEqual(result.getEventTime(top), t+v/g, delta=1e-8)
            self.assertRow(result.getEventMatrix(top, True)[1], [0]*4, 1e-7)
            self.assertRow(result.getEventMatrix(top, True)[2], dt, 1e-7)
        # Between impacts y = r + v*s - g*s^2/2, where s is the elapsed
        # time since impact. At a fixed sample ds = -dt.
        for i, time in enumerate(grid):
            jac = result.getMatrix(i)
            if time < first:
                self.assertRow(jac[0], [0, 0, -time*time/2, 1])
                self.assertRow(jac[1], [0, 0, -time, 0])
                self.assertRow(jac[2], [0]*4)
                continue
            t, v, dt, dv = next(hit for hit in reversed(impacts) if hit[0] < time)
            s = time - t
            dy = [(k == 1) + s*dv[k] - (k == 2)*s*s/2 - (v-g*s)*dt[k] for k in range(4)]
            speed = [dv[k] - (k == 2)*s + g*dt[k] for k in range(4)]
            self.assertRow(jac[0], dy, 1e-7)
            self.assertRow(jac[1], speed, 1e-7)
            self.assertRow(jac[2], dt, 1e-7)
        del integ, reporter

        def ordinary(name, delta):
            fresh, model, solver, rec = self.rebound("ideal_rebound", grid)
            var = getattr(model, name)
            var.setRealValue(var.getRealValue() + delta)
            # The division by 2h amplifies small differences between the
            # ordinary trajectories. Tighten the reference runs separately.
            solver.setParameter("rtol", 1e-12)
            solver.setParameter("atol", 1e-14)
            solver.solve()
            hits = sorted({row[4] for row in rec.rows if row[4] > 0})
            self.assertEqual(len(hits), 4)
            samples = {row[1]: row[2:] for row in rec.rows if row[1] in grid}
            return hits + [x for t in grid for x in samples[t]]

        # Rebuild from scratch on both sides. Let every impact move.
        for col, name in enumerate(("e", "r", "g", "y")):
            actual = [result.getEventTimeDerivatives(2*j)[col] for j in range(4)]
            actual += [row[col] for i in range(len(grid)) for row in result.getMatrix(i)]
            for h in (2e-4, 2e-5):
                with self.subTest(name=name, step=h):
                    hi, lo = ordinary(name, h), ordinary(name, -h)
                    fd = [(v-w)/(2*h) for v, w in zip(hi, lo)]
                    self.assertRow(actual, fd, tol=400*h*h + 1e-6)

    def test_resting_rebound(self):
        sim, m, integ, reporter = self.rebound("resting_rebound", [0, 1, 2, 3, 4, 5])
        if not integ.hasForwardSensitivities():
            self.skipTest("IDAS is not enabled")
        result = integ.solveWithSensitivities([m.e, m.r, m.g, m.v_stop], [m.y, m.v, m.t_last_event], [m.y])
        last = result.getNumEvents()-1
        self.assertEqual(result.getEventName(last), "floor_contact")
        self.assertEqual(list(result.getEventActions(last))[-3:], ["y", "v", "t_last_event"])
        self.assertRow(result.getMatrix(5)[0], [0, 1, 0, 0, 0])
        self.assertRow(result.getMatrix(5)[1], [0]*5)
        self.assertRow(result.getMatrix(5)[2], result.getEventTimeDerivatives(last))
        self.assertAlmostEqual(reporter.rows[-1][4], result.getEventTime(last), delta=1e-10)

    def test_event_accumulation(self):
        sim, m, integ, reporter = self.rebound("ideal_rebound", [i/20 for i in range(101)])
        if not integ.hasForwardSensitivities():
            self.skipTest("IDAS is not enabled")
        integ.setParameter("zeno_ncycles", 5)
        integ.setParameter("zeno_duration", 0.1)
        with self.assertRaises(RuntimeError):
            integ.solveWithSensitivities([m.e], [m.y, m.v])
        self.assertGreater(m.t.getRealValue(), 3)
        self.assertLess(m.t.getRealValue(), 5)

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
        with self.assertRaises(RuntimeError):
            integ.solveWithSensitivities([], [m.x], [m.x, m.x])
        result = integ.solveWithSensitivities([m.rate], [m.z, m.x], [m.x])
        self.assertEqual(tuple(result.getTimes()), (0, 0.25, 0.5, 0.75, 1))
        for index in (-1, 5):
            with self.assertRaises(IndexError):
                result.getMatrix(index)
            with self.assertRaises(IndexError):
                result.getOutputValues(index)
            with self.assertRaises(IndexError):
                result.isSampleAmbiguous(index)
        with self.assertRaises(IndexError):
            result.getEventOutputValues(0, False)
        self.assertAlmostEqual(result.getMatrix(0)[0][0], 1.5625, delta=1e-8)
        self.assertAlmostEqual(result.getMatrix(2)[0][0], 0, delta=1e-8)
        m.t.setRealValue(0)
        m.x.setRealValue(2)
        second = integ.solveWithSensitivities([], [m.x], [m.x])
        del reporter, integ
        self.assertEqual(list(result.getInputValues()), [3, 1.5625])
        self.assertEqual(list(second.getInputValues()), [2])
        self.assertRow(result.getOutputValues(0), [3 * 1.5625, 1.5625])
        self.assertRow(second.getOutputValues(4), [2 * math.exp(-2)])
        self.assertRow(result.getOutputValues(4), [3 * 1.5625 * math.exp(-2), 1.5625 * math.exp(-2)])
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
