"""End-to-end reporting through the generated launcher, with IDAS or plain IDA."""
import csv
import importlib.util
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock


ROOT = Path(__file__).resolve().parents[1]
SMOOTH = "models/test/ida/sensitivity.a4c"
EVENTS = "models/test/ida/sensitivity_events.a4c"
BALL = "models/johnpye/dyn/ideal_rebound.a4c"


@unittest.skipUnless(importlib.util.find_spec("ascpy"), "Run with ./a4 pytest and built ascpy")
class IdaCli(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        import ascpy

        cls.lib = ascpy.Library()
        if "IDA" not in ascpy.Integrator.getEngines():
            raise unittest.SkipTest("IDA integrator is not built")
        cls.forward = "backend IDAS;" in ascpy.Integrator.getEngineVersion("IDA")

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.folder = Path(tmp.name)
        self.units = self.folder / "units.ini"
        self.samples = self.folder / "samples.tsv"
        self.events = self.folder / "events.tsv"
        self.obs = self.folder / "observations.tsv"

    def a4(self, *args, error=None):
        env = dict(os.environ, ASCEND_UNITS_OVERRIDES_PATH=str(self.units), MPLBACKEND="Agg")
        proc = subprocess.run([sys.executable, str(ROOT / "a4")] + list(map(str, args)),
                              cwd=str(ROOT), env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                              universal_newlines=True, timeout=45)
        if error is None:
            self.assertEqual(proc.returncode, 0, proc.stderr)
        else:
            self.assertGreater(proc.returncode, 0, proc.stderr)
            self.assertIn(error, proc.stderr)
            self.assertNotIn("Traceback", proc.stderr)
        return proc

    def require_idas(self):
        if not self.forward:
            self.skipTest("Requires IDAS")

    @staticmethod
    def rows(path):
        with path.open(encoding="utf-8", newline="") as stream:
            return list(csv.DictReader(stream, delimiter="\t"))

    def test_ordinary_and_backend_selection(self):
        self.a4("int", BALL, "--steps", 2, "--duration", 500, "--units", "ms",
                "--rtol", "1e-8", "--atol", "1e-10", "--max-substeps", 5000, "-o", self.obs)
        rows = self.rows(self.obs)
        self.assertEqual([float(row["t [s]"]) for row in rows], [0, 0.25, 0.5])
        self.assertEqual(rows[-1]["mode"], "'free'")
        self.assertFalse(any("d(" in name for name in rows[0]))
        args = ["int", SMOOTH, "-m", "ida_sensitivity", "--steps", 2, "-d", 1,
                "--sens-of", "x", "--wrt", "k"]
        if self.forward:
            self.assertIn("d(x)/d(k)", self.a4(*args).stdout)
        else:
            self.a4(*args, "--sens-output", self.samples, error="IDA_BACKEND=IDAS")
            self.assertFalse(self.samples.exists())

    def test_invalid_options_and_file_aliases(self):
        self.a4("int", BALL, "--sens-of", "v", error="--wrt")
        self.a4("run", BALL, "--wrt", "e", error="--sens-of")
        args = ["int", BALL, "--sens-of", "v", "--wrt", "e"]
        self.a4(*args, "--sens-scale", "raw", error="--plot")
        self.a4(*args, "--sens-output", self.obs, "-o", self.obs, error="different files")
        self.a4(*args, "--sens-output", self.events, "--event-output", self.events, error="different files")
        model = self.folder / "ideal_rebound.a4c"
        model.write_bytes((ROOT / BALL).read_bytes())
        self.a4("run", model, "--sens-of", "y", "--wrt", "e", "--sens-output", model, error="different files")
        self.assertEqual(model.read_bytes(), (ROOT / BALL).read_bytes())
        self.assertFalse(self.obs.exists())
        self.assertFalse(self.events.exists())
        self.a4("int", BALL, "--rtol", "nan", error="--rtol")
        self.a4("int", BALL, "--atol", -1, error="--atol")
        self.a4("int", BALL, "--max-substeps", 0, error="--max-substeps")
        self.a4("int", BALL, "--units", "kg", error="independent variable")

    def test_smooth_without_observations(self):
        self.require_idas()
        proc = self.a4("run", SMOOTH, "-m", "ida_sensitivity", "--units", "s", "--duration", 1, "--steps", 4,
                       "--wrt-initial", "x", "--sens-of", "z", "--sens-of", "x", "--wrt", "k",
                       "--wrt", "m", "--sens-output", self.samples, "--event-output", self.events,
                       "--progress", "-p", "k")
        self.assertEqual(proc.stdout.count("INTEGRATOR_FINAL:"), 1)
        self.assertIn("k = 3", proc.stdout)
        self.assertEqual(self.rows(self.events), [])
        self.assertIn("d(t@event)/d(k)", self.events.read_text())
        rows = self.rows(self.samples)
        self.assertEqual(len(rows), 5)
        self.assertEqual(list(rows[0]), ["sample", "t", "event", "z", "d(z)/d(k)", "d(z)/d(m)",
                                         "d(z)/d(initial(x))", "x", "d(x)/d(k)", "d(x)/d(m)", "d(x)/d(initial(x))"])
        for i, row in enumerate(rows):
            t = i / 4
            x = 1.5625 * math.exp(-2 * t)
            self.assertEqual(float(row["t"]), t)
            self.assertEqual(int(row["sample"]), i)
            self.assertEqual(row["event"], "")
            for key, expected in (("x", x), ("z", 3 * x), ("d(x)/d(k)", -t * x / 1.5),
                                  ("d(z)/d(k)", (1 - 2 * t) * x), ("d(x)/d(m)", 3 * t * x / 1.5**2),
                                  ("d(z)/d(initial(x))", 3 * math.exp(-2 * t))):
                self.assertAlmostEqual(float(row[key]), expected, delta=2e-7)

    def test_initial_parameter_and_indexed_output(self):
        self.require_idas()
        self.a4("int", SMOOTH, "-m", "ida_sensitivity_initial", "--duration", 1, "--steps", 4,
                "--sens-of", "x", "--wrt", "u", "--sens-output", self.samples)
        initial = self.rows(self.samples)[0]
        self.assertAlmostEqual(float(initial["x"]), 1.5625, delta=2e-6)
        self.assertAlmostEqual(float(initial["d(x)/d(u)"]), 2.5, delta=2e-6)
        self.a4("int", "models/test/ida/event_side.a4c", "-m", "ida_event_rising_inclusive",
                "--duration", 1, "--steps", 4, "--sens-of", "x[1]", "--wrt-initial", "x[1]",
                "--sens-output", self.samples, "--event-output", self.events)
        last = self.rows(self.samples)[-1]
        column, = (name for name in last if name.startswith("d(x[1])/d(initial(x[1]))"))
        self.assertAlmostEqual(float(last[column]), 1)
        self.assertEqual(len(self.rows(self.events)), 2)

    def test_moving_reset_at_report_time(self):
        self.require_idas()
        proc = self.a4("int", EVENTS, "-m", "ida_sensitivity_reset", "--duration", 1, "--steps", 4,
                       "--sens-of", "x", "--wrt", "c", "--sens-output", self.samples, "--event-output", self.events)
        self.assertIn("undefined", proc.stderr)
        samples = self.rows(self.samples)
        before, after = self.rows(self.events)
        self.assertEqual(samples[2]["event"], before["event"])
        self.assertEqual(before["event"], after["event"])
        self.assertEqual([before["side"], after["side"]], ["before", "after"])
        self.assertAlmostEqual(float(samples[2]["x"]), 1.25)
        self.assertTrue(math.isnan(float(samples[2]["d(x)/d(c)"])))
        self.assertAlmostEqual(float(samples[3]["d(x)/d(c)"]), 2.75)
        for side, value, limit, moving in ((before, 1.25, 0, 2), (after, 1.671875, 2.75, 4.75)):
            self.assertEqual(side["boundary"], "trip")
            self.assertAlmostEqual(float(side["t"]), 0.5)
            self.assertAlmostEqual(float(side["d(t@event)/d(c)"]), 1)
            self.assertAlmostEqual(float(side["x"]), value)
            self.assertAlmostEqual(float(side["d(x)/d(c)"]), limit)
            self.assertAlmostEqual(float(side["d(x@event)/d(c)"]), moving)

    def test_rebound_units_and_independent_tables(self):
        self.require_idas()
        self.units.write_text("[global]\ntype.distance = cm\ntype.time = ms\ntype.speed = m/s\n")
        previous = None
        counts = []
        for mode in ("none", "endpoints", "all"):
            # Bounds supplied by INTEGRATE already have base units, regardless of --units.
            self.a4("run", BALL, "--units", "h", "--microstates", mode, "-o", self.obs,
                    "--sens-of", "y", "--sens-of", "v", "--sens-of", "t_last_event",
                    "--wrt", "e", "--wrt", "g", "--wrt-initial", "y",
                    "--sens-output", self.samples, "--event-output", self.events)
            observed = self.rows(self.obs)
            counts.append(len(observed))
            self.assertIn("mode", observed[0])
            self.assertTrue(all("d(" not in name for name in observed[0]))
            data = (self.samples.read_bytes(), self.events.read_bytes())
            if previous is not None:
                self.assertEqual(data, previous)
            previous = data
        self.assertLess(counts[0], counts[1])
        self.assertLess(counts[1], counts[2])
        samples, events = self.rows(self.samples), self.rows(self.events)
        self.assertEqual(len(samples), 61)
        self.assertEqual(len(events), 16)
        self.assertEqual(float(samples[-1]["t [ms]"]), 3000)
        self.assertEqual(float(samples[0]["y [cm]"]), 250)
        self.assertEqual(float(samples[0]["t_last_event [ms]"]), -1000)
        self.assertAlmostEqual(float(samples[10]["d(y)/d(g) [(cm)/(m/s^2)]"]), -12.5, delta=1e-6)
        self.assertAlmostEqual(float(samples[-1]["d(v)/d(e) [m/s]"]), 60.1517613, delta=1e-5)
        self.assertAlmostEqual(float(samples[-1]["y [cm]"]), float(observed[-1]["y [cm]"]))
        first = math.sqrt(3 / 9.81)
        self.assertAlmostEqual(float(events[0]["t [ms]"]), 1000 * first, delta=1e-5)
        self.assertAlmostEqual(float(events[0]["d(t@event)/d(initial(y)) [(ms)/(cm)]"]), 10 / (9.81 * first), delta=1e-6)
        self.assertAlmostEqual(float(events[1]["v [m/s]"]), -0.8 * float(events[0]["v [m/s]"]), delta=1e-6)

    def test_rejections_leave_files_untouched(self):
        self.require_idas()
        self.samples.write_text("previous\n")
        args = ["int", SMOOTH, "-m", "ida_sensitivity", "--duration", 1, "--steps", 4,
                "--sens-output", self.samples, "--event-output", self.events]
        for name in ("x()", "unknown", "x[1]"):
            self.a4(*args, "--sens-of", name, "--wrt", "k", error=name)
        self.a4(*args, "--sens-of", "x", "--wrt", "k", "--wrt", "rate", error="alias")
        self.a4(*args, "--sens-of", "x", "--wrt", "x", error="fixed real")
        self.a4(*args, "--sens-of", "x", "--wrt", "k", "--output", self.obs, error="No observed")
        self.a4("int", BALL, "--sens-of", "mode", "--wrt", "e", error="real variable")
        self.a4("int", EVENTS, "-m", "ida_sensitivity_tie", "--duration", 1, "--steps", 4,
                "--sens-of", "x", "--wrt", "a", "--sens-output", self.samples,
                "--event-output", self.events, error="Forward sensitivity integration failed")
        self.assertFalse(self.events.exists())
        self.assertFalse(self.obs.exists())
        self.assertEqual(self.samples.read_text(), "previous\n")

    @unittest.skipUnless(importlib.util.find_spec("matplotlib"), "Plotting requires matplotlib")
    def test_headless_plot_does_not_scale_exports(self):
        self.require_idas()
        args = ["int", EVENTS, "-m", "ida_sensitivity_switch", "--duration", 1, "--steps", 4,
                "--sens-of", "x", "--wrt", "c", "--wrt-initial", "x", "--sens-output", self.samples]
        self.a4(*args)
        raw = self.samples.read_bytes()
        self.assertIn("starts at zero", self.a4(*args, "--plot").stderr)
        self.assertEqual(raw, self.samples.read_bytes())
        self.a4(*args, "--plot", "--sens-scale", "raw")
        self.assertEqual(raw, self.samples.read_bytes())

    @unittest.skipUnless(importlib.util.find_spec("matplotlib"), "Plotting requires matplotlib")
    def test_plot_uses_fixed_limits_and_stored_initial_value(self):
        import matplotlib
        matplotlib.use("Agg")
        from matplotlib import pyplot as plt
        from sensitivityreport import Quantity, SensitivityReport

        # One scheduled sample coincides with a reset. The incoming and outgoing
        # derivatives have opposite signs, and neither is a moving derivative.
        result = mock.Mock()
        result.getTimes.return_value = [0, 1, 2]
        result.getInputValues.return_value = [2]
        result.getNumEvents.return_value = 1
        result.getEventTime.return_value = 1
        result.getSampleEvent.side_effect = [-1, 0, -1]
        result.getOutputValues.side_effect = [[2], [9]]
        result.getMatrix.side_effect = [[[1]], [[4]]]
        result.getEventOutputValues.side_effect = [[3], [5]]
        result.getEventLimit.side_effect = [[[-2]], [[3]]]
        report = SensitivityReport(result, Quantity("t", "ms", 0.001),
                                   [Quantity("y", "cm", 0.01)], [Quantity("initial(y)", "cm", 0.01)])
        with mock.patch.object(plt, "show"):
            report.plot("relative")
        fig = plt.gcf()
        self.addCleanup(plt.close, fig)
        nominal = fig.axes[0].lines[0]
        curve, = (line for line in fig.axes[1].lines if line.get_label() == "initial(y)")
        for data, expected in ((curve.get_xdata(), [0, 1000, 1000, 2000]),
                               (nominal.get_ydata(), [200, 300, 500, 900]),
                               (curve.get_ydata(), [2, -4, 6, 8])):
            self.assertTrue(math.isnan(data[2]))
            self.assertEqual([data[k] for k in (0, 1, 3, 4)], expected)
        result.getEventMatrix.assert_not_called()
