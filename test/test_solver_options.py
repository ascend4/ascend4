#!/usr/bin/env python3
"""Check solver requests when a model alternates simulation and optimisation."""
import importlib.util
import unittest


@unittest.skipUnless(importlib.util.find_spec("ascpy"), "Run with ./a4 pytest and built ascpy")
class SolverOptions(unittest.TestCase):
    def test_options_survive_switch_and_rebuild(self):
        import ascpy

        lib = ascpy.Library()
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
                sim.run(model.getMethod("resolve"))
                self.assertAlmostEqual(sim.getParameterValue(option), value)
                self.assertAlmostEqual(float(sim.getModel().y), y, places=5)
        finally:
            sim.invalidateSystem()


if __name__ == "__main__":
    unittest.main()
