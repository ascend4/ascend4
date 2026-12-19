"""Solver settings in the GTK browser and in model methods."""

from pathlib import Path

import pytest


pytestmark = [pytest.mark.gui, pytest.mark.solver]


def edit_dialog(browser, monkeypatch, edits, accept):
	"""Use the real dialog's editors and check the engine before responding."""
	from gi.repository import GLib, Gtk
	from solverparameters import SolverParametersWindow

	before_response = {}
	run = SolverParametersWindow.run

	def edit(window):
		for path, (row, param) in window.otank.items():
			name = param.getName()
			if name not in edits:
				continue
			value = edits[name]
			if param.isBool():
				if param.getBoolValue() != value:
					window.on_paramsview_row_activated(
						window.paramsview, Gtk.TreePath.new_from_string(path), None)
			elif param.isStr():
				menu = window._options_menu(param, row)
				items = {item.get_label(): item for item in menu.get_children()
					if isinstance(item, Gtk.RadioMenuItem)}
				assert [k for k, item in items.items() if item.get_active()] == [param.getValue()]
				items[value].activate()
				assert [k for k, item in items.items() if item.get_active()] == [value]
				menu.destroy()
			else:
				window.on_paramsview_edited(None, path, str(value))
			before_response[name] = browser.sim.getParameterValue(name)
		response = Gtk.ResponseType.OK if accept else Gtk.ResponseType.CANCEL
		GLib.idle_add(window.window.response, response)
		return run(window)

	with monkeypatch.context() as patch:
		patch.setattr(SolverParametersWindow, "run", edit)
		browser.preferences_click(None)
	return before_response


def test_dialog_only_applies_edits_on_ok(browser, monkeypatch):
	if not browser.set_solver("QRSlv"):
		pytest.skip("QRSlv is not available in this build")
	browser.library.load("test/slvreq/test1.a4c")
	browser.sim = browser.library.findType("test1").getSimulation("dialog", False)
	browser.sim.setSolver(browser.solver)
	edits = {"iterationlimit": 42, "feastol": 1e-6, "partition": False, "scaleopt": "NONE"}

	def values():
		return {name: browser.sim.getParameterValue(name) for name in edits}

	initial = values()
	during = edit_dialog(browser, monkeypatch, edits, accept=False)
	assert values() == initial
	assert during == initial
	assert edit_dialog(browser, monkeypatch, edits, accept=True) == initial
	assert values() == edits


@pytest.fixture
def switch_model(browser):
	for solver in ("QRSlv", "A4SQP"):
		if not browser.set_solver(solver):
			pytest.skip("%s is not available in this build" % solver)
	browser.prefs.setBoolPref("SolverReporter", "show_popup", False)
	browser.library.load(str(Path(__file__).with_name("gui_solver_switch.a4c")))
	browser.update_solver_list()
	model = browser.library.findType("gui_solver_switch")
	browser.do_sim(model)
	return model


def test_menu_and_method_share_current_solver(browser, switch_model, monkeypatch):
	sim = browser.sim
	menu = browser.solver_engine_menu_dict
	with pytest.raises(RuntimeError, match="Invalid option name"):
		sim.run(switch_model.getMethod("set_limit"))  # QRSlv has no max_iter.
	menu["A4SQP"].set_active(True)
	sim.run(switch_model.getMethod("set_limit"))
	assert sim.getSolver().getName() == "A4SQP"
	edits = {"scaleopt": "RELNOM", "max_iter": 17}
	initial = edit_dialog(browser, monkeypatch, edits, accept=True)
	assert initial == {"scaleopt": "ROW_2NORM", "max_iter": 24}
	menu["QRSlv"].set_active(True)
	assert sim.getParameterValue("scaleopt") == "NONE"
	menu["A4SQP"].set_active(True)
	assert sim.getParameterValue("scaleopt") == "RELNOM"
	assert sim.getParameterValue("max_iter") == 17
	sim.run(switch_model.getMethod("set_limit"))
	menu["QRSlv"].set_active(True)
	menu["A4SQP"].set_active(True)
	assert sim.getParameterValue("max_iter") == 24

	# Re-instantiating the very same model starts a fresh set of values.
	browser.do_sim(switch_model)
	menu["A4SQP"].set_active(True)
	assert browser.sim.getParameterValue("scaleopt") == "ROW_2NORM"
	assert browser.sim.getParameterValue("max_iter") not in (17, 24)


def test_ineligible_solver_preserves_previous_selection(browser, switch_model):
	# This model's inequality rows rule out QRSlv.
	browser.library.load("test/a4sqp/basic_view.a4c")
	browser.do_sim(browser.library.findType("a4sqp_basic_view"))
	menu = browser.solver_engine_menu_dict
	menu["A4SQP"].set_active(True)
	browser.sim.setParameter("max_iter", 27)
	menu["QRSlv"].set_active(True)
	assert menu["A4SQP"].get_active()
	assert browser.solver.getName() == "A4SQP"
	assert browser.sim.getSolver().getName() == "A4SQP"
	assert browser.sim.getParameterValue("max_iter") == 27


def test_switch_solver_and_rebuild(browser, switch_model, monkeypatch, wait_until):
	sim = browser.sim
	sim.run(switch_model.getMethod("both"))
	assert browser.solver.getName() == "A4SQP"
	assert sim.getParameterValue("max_iter") == 30
	assert sim.getParameterValue("scaleopt") == "ROW_2NORM"
	sim.run(switch_model.getMethod("simulate"))
	assert browser.solver.getName() == "QRSlv"
	assert sim.getParameterValue("scaleopt") == "NONE"
	assert sim.getParameterValue("feastol") == 1e-6

	assert not sim.isSolveDirty()
	edit_dialog(browser, monkeypatch, {"scaleopt": "RELNOM"}, accept=False)
	assert not sim.isSolveDirty()
	assert sim.getParameterValue("scaleopt") == "NONE"
	edit_dialog(browser, monkeypatch, {"scaleopt": "ROW_2NORM"}, accept=True)
	assert sim.isSolveDirty()
	browser.solvebutton.emit("clicked")
	wait_until(lambda: not browser.solving, description="manual solve")
	assert sim.getParameterValue("scaleopt") == "ROW_2NORM"
	for method in ("resolve", "rebuild"):
		sim.run(switch_model.getMethod(method))
		assert sim.getParameterValue("scaleopt") == "ROW_2NORM"
		assert sim.getParameterValue("feastol") == 1e-6

	# New explicit OPTION statements take precedence over earlier GUI edits.
	sim.run(switch_model.getMethod("on_load"))
	sim.run(switch_model.getMethod("resolve"))
	assert sim.getParameterValue("scaleopt") == "NONE"
	sim.run(switch_model.getMethod("both"))
	assert sim.getParameterValue("scaleopt") == "RELNOM"


def test_failed_solve_stops_method(browser, switch_model):
	sim = browser.sim
	with pytest.raises(RuntimeError, match="Solve failed"):
		sim.run(switch_model.getMethod("fail"))
	assert float(sim.getModel().y) != -99
	assert not sim.getStatus().isConverged()
	assert not browser.solving
	assert browser.window.get_sensitive()
	sim.run(switch_model.getMethod("on_load"))
	sim.run(switch_model.getMethod("resolve"))
	assert sim.getStatus().isConverged()


def test_presolve_failure_closes_popup_and_stops_method(browser, switch_model, monkeypatch):
	import ascpy

	def fail_presolve(sim, solver):
		raise RuntimeError("Test presolve failure")

	browser.prefs.setBoolPref("SolverReporter", "show_popup", True)
	sim = browser.sim
	with monkeypatch.context() as patch:
		patch.setattr(ascpy.Simulation, "presolve", fail_presolve)
		with pytest.raises(RuntimeError, match="Solve failed"):
			sim.run(switch_model.getMethod("both"))
	assert not browser.builder.get_object("solverstatusdialog").get_visible()
	assert not browser.solving
	assert browser.window.get_sensitive()
	assert sim.getSolver().getName() == "QRSlv"
	assert any("Test presolve failure" in row[2] for row in browser.errorstore)
	sim.run(switch_model.getMethod("both"))
	assert sim.getStatus().isConverged()


def test_method_waits_for_each_submodel(browser, models_dir):
	if not browser.set_solver("QRSlv"):
		pytest.skip("QRSlv is not available in this build")
	browser.prefs.setBoolPref("SolverReporter", "show_popup", True)
	browser.library.load(str(models_dir / "test/slvreq/test3.a4c"))
	model = browser.library.findType("test3")
	# on_load solves a, asserts its result, then solves b and asserts again.
	browser.do_sim(model)
	assert float(browser.sim.getModel().a.y) == 15
	assert float(browser.sim.getModel().b.y) == 26
	assert browser.sim.getSolveTargetName() == "b"
	assert browser.sim.getParameterValue("convopt") == "RELNOM_SCALE"
	assert browser.sim.getStatus().isConverged()
	assert not browser.solving


def test_stop_during_method_leaves_browser_ready(browser, switch_model, monkeypatch):
	"""Deliver a real Stop click while the solver is inside its first step."""
	import threading
	import ascpy
	from gi.repository import GLib

	browser.prefs.setBoolPref("SolverReporter", "show_popup", True)
	sim = browser.sim
	stop = threading.Event()
	iterate = ascpy.Simulation.iterate

	def click_stop():
		browser.builder.get_object("stopbutton").emit("clicked")
		stop.set()
		return False

	def guarded_step(sim):
		GLib.idle_add(click_stop)
		if not stop.wait(timeout=3):
			raise RuntimeError("GTK was blocked during SOLVE")
		return iterate(sim)

	with monkeypatch.context() as patch:
		patch.setattr(ascpy.Simulation, "iterate", guarded_step)
		with pytest.raises(RuntimeError):
			sim.run(switch_model.getMethod("both"))
	assert stop.is_set()
	assert sim.getSolver().getName() == "QRSlv"
	assert sim.isSolveDirty()
	assert not browser.solving
	assert browser.window.get_sensitive()
	sim.run(switch_model.getMethod("both"))
	assert sim.getStatus().isConverged()
