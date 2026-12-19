#!/usr/bin/env python3
"""Check solver requests when a model alternates simulation and optimisation."""
import importlib.util
import unittest


@unittest.skipUnless(importlib.util.find_spec("ascpy"), "Run with ./a4 pytest and built ascpy")
class SolverOptions(unittest.TestCase):
    def setUp(self):
        import ascpy

        self.lib = ascpy.Library()
        self.addCleanup(self.lib.clear)

    def qrslv_model(self, filename):
        import ascpy

        self.lib.load("test/slvreq/%s.a4c" % filename)
        if "QRSlv" not in {s.getName() for s in ascpy.getSolvers()}:
            self.skipTest("Requires QRSlv")
        return self.lib.findType(filename)

    def test_qrslv_status_before_and_after_last_block(self):
        import ascpy

        sim = self.qrslv_model("test1").getSimulation("status", False)
        try:
            model = sim.getModel()
            model.x.setFixedValue(2)
            sim.presolve(ascpy.Solver("QRSlv"))
            # Before the first block and after the last one, QRSlv's index
            # lies outside the block array. Both states occur in the GUI.
            self.assertEqual(sim.getStatus().getCurrentBlockNum(), -1)
            sim.processVarStatus()
            self.assertEqual(model.y.getStatus(), ascpy.ASCXX_VAR_UNSOLVED)
            while sim.getStatus().isReadyToSolve():
                self.assertEqual(sim.iterate(), 0)
            status = sim.getStatus()
            self.assertTrue(status.isConverged())
            self.assertEqual(status.getCurrentBlockNum(), status.getNumBlocks())
            sim.postsolve(status)
            self.assertEqual(model.x.getStatus(), ascpy.ASCXX_VAR_FIXED)
            self.assertEqual(model.y.getStatus(), ascpy.ASCXX_VAR_SOLVED)
        finally:
            sim.invalidateSystem()

    def test_settings_belong_to_each_simulation(self):
        import ascpy

        m = self.qrslv_model("test1")
        # Browser simulations of the same type normally use the same name.
        a = m.getSimulation("test1_sim", False)
        b = m.getSimulation("test1_sim", False)
        solver = ascpy.Solver("QRSlv")
        try:
            a.setSolver(solver)
            baseline = a.getParameterValue("feastol")
            a.setParameter("feastol", 1e-6)
            a.setParameter("scaleopt", "NONE")
            b.setSolver(solver)
            self.assertEqual(b.getParameterValue("feastol"), baseline)
            b.setParameter("feastol", 1e-4)
            b.setParameter("scaleopt", "RELNOM")
            for sim, tolerance in ((a, 1e-6), (b, 1e-4)):
                sim.invalidateSystem()
                sim.setSolver(solver)
                self.assertEqual(sim.getParameterValue("feastol"), tolerance)
            self.assertEqual(a.getParameterValue("scaleopt"), "NONE")
            self.assertEqual(b.getParameterValue("scaleopt"), "RELNOM")
        finally:
            a.invalidateSystem()
            b.invalidateSystem()

    def test_solve_only_the_requested_submodel(self):
        self.qrslv_model("test3")
        self.lib.loadString("""
            MODEL solve_child REFINES test3;
            METHODS
                METHOD solve_a;
                    FIX a.x, b.x;
                    a.x := 2;
                    b.x := 3;
                    b.y := -12;
                    SOLVER QRSlv;
                    SOLVE a;
                END solve_a;
            END solve_child;
        """, "solve_child")
        model = self.lib.findType("solve_child")
        sim = model.getSimulation("child", False)
        try:
            sim.run(model.getMethod("solve_a"))
            self.assertEqual(sim.getSolveTargetName(), "a")
            self.assertAlmostEqual(float(sim.getModel().a.y), 15)
            self.assertAlmostEqual(float(sim.getModel().b.y), -12)
        finally:
            sim.invalidateSystem()

    def test_a4sqp_complementarity_defaults(self):
        import ascpy

        self.lib.load("test/a4sqp/phase_slack.a4c")
        if "A4SQP" not in {s.getName() for s in ascpy.getSolvers()}:
            self.skipTest("Requires A4SQP")
        self.lib.loadString("""
            MODEL reversed_product;
                x, y IS_A generic_real;
                product: 0 = y*x;
                cost: MINIMIZE (x^2 - 1)^2;
            METHODS
                METHOD on_load;
                    x.lower_bound := 0;
                    y.lower_bound := 0;
                    SOLVER A4SQP;
                END on_load;
            END reversed_product;
        """, "reversed_product")
        for name, hessian, sweeps in (
            ("a4sqp_phase_optimum", "EXACT_OBJ", 8),
            ("reversed_product", "BFGS", 8),
            ("a4sqp_phase_slack", "BFGS", 0),
        ):
            model = self.lib.findType(name)
            sim = model.getSimulation("options_" + name, False)
            try:
                sim.run(model.getMethod("on_load"))
                self.assertEqual(sim.getParameterValue("hessian"), hessian)
                self.assertEqual(sim.getParameterValue("second_order_correction"), bool(sweeps))
                if sweeps:
                    self.assertEqual(sim.getParameterValue("soc_max_iter"), sweeps)
                    sim.setParameter("second_order_correction", False)
                    sim.setParameter("hessian", "BFGS")
                    sim.invalidateSystem()
                    sim.run(model.getMethod("on_load"))
                    self.assertFalse(sim.getParameterValue("second_order_correction"))
                    self.assertEqual(sim.getParameterValue("hessian"), "BFGS")
            finally:
                sim.invalidateSystem()

    def test_flash_with_solver_selected_before_initialisation(self):
        import ascpy

        self.lib.load("test/a4sqp/phase_flash.a4c")
        if not {"QRSlv", "A4SQP"}.issubset(s.getName() for s in ascpy.getSolvers()):
            self.skipTest("Requires QRSlv and A4SQP")
        model = self.lib.findType("a4sqp_heat_from_liquid")
        sim = model.getSimulation("flash_options", False)
        try:
            sim.setSolver(ascpy.Solver("A4SQP"))
            sim.setParameter("decomp", "EXPAND")
            sim.run(model.getMethod("on_load"))
            sim.run(model.getMethod("self_test"))
            self.assertTrue(sim.getStatus().isConverged())
            self.assertEqual(sim.getParameterValue("decomp"), "EXPAND")
            self.assertEqual(sim.getParameterValue("hessian"), "EXACT_OBJ")
        finally:
            sim.invalidateSystem()

    def test_options_survive_switch_and_rebuild(self):
        import ascpy

        lib = self.lib
        lib.load("atoms.a4l")
        lib.loadString("""
            IMPORT "qrslv";
            IMPORT "a4sqp";
            MODEL solver_switch;
                x, y IS_A solver_var;
                balance: y = x + 1;
                cost: MINIMIZE (x - 3)^2;
            METHODS
                METHOD simulate;
                    FIX x := 1;
                    SOLVER QRSlv;
                END simulate;
                METHOD optimise;
                    FREE x;
                    SOLVER A4SQP;
                END optimise;
                METHOD initialise;
                    RUN simulate;
                    OPTION feastol 1e-6;
                    SOLVE;
                    RUN optimise;
                    OPTION max_iter 20;
                    SOLVE;
                END initialise;
                METHOD resolve;
                    SOLVE;
                END resolve;
                METHOD set_scale;
                    OPTION scaleopt 'NONE';
                END set_scale;
            END solver_switch;
        """, "solver_switch")
        if not {"QRSlv", "A4SQP"}.issubset(s.getName() for s in ascpy.getSolvers()):
            self.skipTest("Requires QRSlv and A4SQP")
        model = lib.findType("solver_switch")
        sim = model.getSimulation("switch_test", False)
        try:
            sim.run(model.getMethod("initialise"))
            for method, option, value, y in (
                ("simulate", "feastol", 1e-6, 2.0),
                ("optimise", "max_iter", 20, 4.0),
            ):
                sim.run(model.getMethod(method))
                sim.invalidateSystem()
                sim.build()
                with self.assertRaises(RuntimeError):
                    sim.getParameters()
                sim.run(model.getMethod("set_scale"))
                sim.run(model.getMethod("resolve"))
                self.assertEqual(sim.getParameterValue("scaleopt"), "NONE")
                self.assertAlmostEqual(sim.getParameterValue(option), value)
                self.assertAlmostEqual(float(sim.getModel().y), y, places=5)
        finally:
            sim.invalidateSystem()


if __name__ == "__main__":
    unittest.main()
