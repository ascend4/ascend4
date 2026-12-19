import threading
import loading
import ascpy
from gi.repository import GLib

from study import StudyWin


class SolverHooksPython(ascpy.SolverHooks):
	def __init__(self):
		loading.print_status("","Loaded python solver hooks")
		ascpy.SolverHooks.__init__(self,None)

	def _apply_defaults(self, sim):
		# Avoid high-frequency HiGHS callbacks unless explicitly requested.
		if sim.getSolver().getName().lower() == "highs" and not sim.hasRememberedParameter("progress_callbacks"):
			sim.setParameter("progress_callbacks", False)

	def select_solver(self, sim, solver):
		# Selecting the same solver again would mark a solved model dirty
		# when the user merely opens the parameter dialog.
		if not sim.hasSolver() or sim.getSolver().getName() != solver.getName():
			sim.setSolver(solver)
			self._apply_defaults(sim)

	def setSolver(self, solvername, sim):
		result = super().setSolver(solvername, sim)
		if result == 0:
			self._apply_defaults(sim)
		return result

	def doStudy(self,request,sim):
		print("PYTHON: STUDY is not implemented for this solver hook")
		return ascpy.SLVREQ_NOT_IMPLEMENTED


class SolverHooksPythonBrowser(SolverHooksPython):
	def __init__(self, browser):
		self.browser = browser
		super().__init__()

	def _select_engine(self, name):
		self.browser.set_solver(name)
		self.browser.update_simulation_statusbar()
		return False

	def setSolver(self, solvername, sim):
		result = super().setSolver(solvername, sim)
		if result == 0:
			name = sim.getSolver().getName()
			if threading.current_thread() is threading.main_thread():
				self._select_engine(name)
			else:
				GLib.idle_add(self._select_engine, name)
		return result

	def doSolve(self, inst, sim):
		# Methods run by a study worker already have a synchronous caller.
		if threading.current_thread() is not threading.main_thread():
			return super().doSolve(inst, sim)
		try:
			if self.browser.solving:
				raise RuntimeError("A solve is already in progress")
			# Use the actual target of SOLVE, which can be a submodel.
			sim.build(ascpy.Instance(inst))
			if self.browser.solve_system(sim, wait=True):
				return 0
		except RuntimeError as error:
			self.browser.reporter.reportError(str(error))
		return ascpy.SLVREQ_SOLVE_FAIL

	def _get_study_observer(self):
		if self.browser.currentobservertab is None or self.browser.currentobservertab not in self.browser.tabs:
			observer = self.browser.create_observer()
		else:
			observer = self.browser.tabs[self.browser.currentobservertab]
		try:
			self.browser.maintabs.set_current_page(observer.tab)
		except Exception:
			pass
		return observer

	def doStudy(self, request, sim):
		try:
			observer = self._get_study_observer()
			if request.hasVary() and request.getMode() != ascpy.SLVREQ_STUDY_NONE:
				observer.add_instance(request.getVary())
			for inst in request.getObserved():
				observer.add_instance(inst)
			observer.sync()

			if request.hasFilename():
				self.browser.reporter.reportNote(
					"STUDY FILE output is not implemented in the GTK browser; results remain in the active Observer."
				)

			if not request.hasVary() or request.getMode() == ascpy.SLVREQ_STUDY_NONE:
				self.browser.reporter.reportNote("Observer populated from METHOD STUDY.")
				self.browser.update_simulation_statusbar()
				return 0

			dia = StudyWin(self.browser, request.getVary())
			dia.configure_from_request(request)
			if request.getNow():
				if not dia.run_now():
					return 1
				self.browser.update_simulation_statusbar()
				return 0
			dia.run()
			self.browser.update_simulation_statusbar()
			return 0
		except Exception as e:
			print("PYTHON ERROR:", str(e))
			return 1

	def _system_deleted(self):
		self.browser.disable_on_sim_delete()
		self.browser.update_simulation_statusbar()
		return False

	def deleteSystem(self, sim):
		result = super().deleteSystem(sim)
		if result == 0:
			if threading.current_thread() is threading.main_thread():
				self._system_deleted()
			else:
				GLib.idle_add(self._system_deleted)
		return result
