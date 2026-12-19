import ascpy
import time
import gi
gi.require_version('Gtk','3.0')
from gi.repository import Gtk, GObject

class PythonSolverReporter(ascpy.SolverReporter):
	def __init__(self,browser,message=None):
		self.browser=browser
		self.updateinterval = self.browser.prefs.getRealPref("SolverReporter","update_interval", 0.5)
		self.progress_note_interval = self.browser.prefs.getRealPref("SolverReporter","progress_note_interval", 1.0)
		self.last_progress_note = 0.0
		self.progress_note_emitted = False
		self.reporter = self.browser.reporter
		if self.reporter==None:
			raise RuntimeError("Can't find reporter")
		self.starttime = time.perf_counter()
		self.statusbarcontext = self.browser.statusbar.get_context_id("pythonsolverreporter")
		if message:
			self.browser.statusbar.push(self.statusbarcontext,"Solving (%s)..." % message)
		else:
			self.browser.statusbar.push(self.statusbarcontext,"Solving..." )
		ascpy.SolverReporter.__init__(self)

	def abort(self):
		"""Remove the progress message if presolve produced no status."""
		self.browser.statusbar.pop(self.statusbarcontext)

	def report_to_browser(self,status):
		self.browser.statusbar.pop(self.statusbarcontext)

		if status.isConverged():
			self.reporter.reportSuccess("Converged")
			return
		elif status.hasExceededTimeLimit():
			_msg = "Solver exceeded time limit"
		elif status.hasExceededIterationLimit():
			_msg = "Solver exceeded iteration limit"
		elif status.isDiverged():
			_msg = "Solver diverged"
		elif status.isInconsistent():
			_msg = "System is inconsistent"
		elif status.isOverDefined():
			_msg = "Solver system is over-defined"
		elif status.isUnderDefined():
			_msg = "Solver system is under-defined"
		elif status.isInterrupted():
			_msg = "Solver interrupted"
		elif status.hasResidualCalculationErrors():
			_msg = "Solve had residual calculation errors"
		else:
			_msg = "Solve failed"

		_msg = _msg + " while solving block %d/%d (%d vars in block)" % (status.getCurrentBlockNum(),
				status.getNumBlocks(),status.getCurrentBlockSize() )
		self.reporter.reportError(_msg)

	def _report_progress_ui(self, solver_name, message):
		try:
			self.browser.statusbar.pop(self.statusbarcontext)
			self.browser.statusbar.push(
				self.statusbarcontext,
				"Solving (%s): %s" % (solver_name, message)
			)
		except Exception:
			pass
		return False

	def reportProgress(self, solver_name, message):
		now = time.perf_counter()
		try:
			GObject.idle_add(self._report_progress_ui, solver_name, message)
		except Exception:
			pass
		if (
			not self.progress_note_emitted
			or (now - self.last_progress_note) >= self.progress_note_interval
		):
			self.progress_note_emitted = True
			self.last_progress_note = now
			try:
				GObject.idle_add(
					lambda: self.reporter.reportNote("(%s) %s" % (solver_name, message)) or False
				)
			except Exception:
				pass



class PopupSolverReporter(PythonSolverReporter):
	def __init__(self,browser,sim):
		PythonSolverReporter.__init__(self,browser)

		self.browser.builder.add_objects_from_file(self.browser.glade_file, ["solverstatusdialog"])
		self.window = self.browser.builder.get_object("solverstatusdialog")
		self.browser.builder.connect_signals(self)
		if self.browser.icon:
			self.window.set_icon(self.browser.icon)
		self.window.set_transient_for(self.browser.window)
		
		self.numvars = self.browser.builder.get_object("numvarsentry")
		self.numblocks = self.browser.builder.get_object("numblocksentry")
		self.elapsedtime = self.browser.builder.get_object("elapsedtimeentry")
		self.numiterations = self.browser.builder.get_object("numiterationsentry")
		self.blockvars = self.browser.builder.get_object("blockvarsentry")
		self.blockiterations = self.browser.builder.get_object("blockiterationsentry")
		self.blockresidual = self.browser.builder.get_object("blockresidualentry")
		self.blockelapsedtime = self.browser.builder.get_object("blockelapsedtimeentry")
	
		self.progressbar = self.browser.builder.get_object("progressbar")
		self.diagnose_button = self.browser.builder.get_object("diagnose_button")
		self.closebutton = self.browser.builder.get_object("closebutton1")
		self.stopbutton = self.browser.builder.get_object("stopbutton")
			
		self.solvedvars = 0

		self.lasttime = 0
		self.blockstart = self.starttime
		self.blocktime = 0
		self.elapsed = 0
		self.blocknum = 0
		self.guiinterrupt = False
		self.finished = False
		self.guitime = 0

		self.sim = sim

		self.nv = self.sim.getNumVars()
		try:
			ascpy.setSolverInterrupt(False)
		except Exception:
			pass
		self.window.show_all()
		self.window.present()

	def on_diagnose_button_click(self,*args):
		try:
			import diagnose
			_bl = self.sim.getActiveBlock()
			_db = diagnose.DiagnoseWindow(self.browser,_bl)
			_db.run()
		except RuntimeError as e:
			self.reporter.reportError(str(e))
			return

	def on_stopbutton_activate(self,*args):
		if self.finished:
			return
		self.guiinterrupt = True
		self.browser.solve_interrupt = True
		try:
			ascpy.setSolverInterrupt(True)
		except Exception:
			pass

	def on_solverstatusdialog_response(self,widget,response):
		if self.finished:
			self.window.destroy()
		else:
			self.on_stopbutton_activate()
			self.window.hide()

	def abort(self):
		self.finished = True
		self.window.destroy()
		super().abort()
		
	def fill_values(self,status):
		self.numblocks.set_text("%d of %d" % (status.getCurrentBlockNum(),status.getNumBlocks()))
		self.numvars.set_text("%d of %d" % (status.getNumConverged(), self.nv))
		self.elapsedtime.set_text("%0.1f s" % self.elapsed)
		self.numiterations.set_text(str(status.getIterationNum()))
		self.blockvars.set_text(str(status.getCurrentBlockSize()))
		self.blockiterations.set_text(str(status.getCurrentBlockIteration()))
		self.blockresidual.set_text("%8.5e" % status.getBlockResidualRMS())
		self.blockelapsedtime.set_text("%0.1f s" % self.blocktime)

		_frac = float(status.getNumConverged()) / self.nv if self.nv else 0.0
		self.progressbar.set_text("%d vars converged..." % status.getNumConverged())
		self.progressbar.set_fraction(_frac)

	def report(self,status):
		_time = time.perf_counter()
		_sincelast = _time - self.lasttime
		if status.getCurrentBlockNum() > self.blocknum:
			self.blocknum = status.getCurrentBlockNum()
			self.blockstart = _time

		if self.lasttime == 0 or _sincelast > self.updateinterval or status.isConverged():
			self.lasttime = _time
			self.elapsed = _time - self.starttime
			self.blocktime = _time - self.blockstart
			self.fill_values(status)

		self.guitime = self.guitime + (time.perf_counter() - _time)

		if self.guiinterrupt:
			return True

		return False

	def _report_progress_popup(self, solver_name, message):
		if self.finished or self.guiinterrupt:
			return False
		parts = {}
		text = message.strip()
		if not text:
			return False

		for token in text.split(","):
			if "=" not in token:
				continue
			k, v = token.split("=", 1)
			parts[k.strip()] = v.strip()

		if len(text) > 84:
			text = text[:81] + "..."
		self.progressbar.set_text("%s: %s" % (solver_name, text))
		self.progressbar.pulse()

		if "iter" in parts:
			self.numiterations.set_text(parts["iter"])
			self.blockiterations.set_text(parts["iter"])
		if "t" in parts:
			self.elapsedtime.set_text(parts["t"])
			self.blockelapsedtime.set_text(parts["t"])
		if "obj" in parts:
			self.blockresidual.set_text(parts["obj"])

		# HiGHS MIP callback extras.
		if "mip_nodes" in parts:
			self.blockvars.set_text("%s nodes" % parts["mip_nodes"])
		if "mip_gap" in parts:
			self.numblocks.set_text("MIP gap %s" % parts["mip_gap"])
		return False

	def reportProgress(self, solver_name, message):
		PythonSolverReporter.reportProgress(self, solver_name, message)
		try:
			GObject.idle_add(self._report_progress_popup, solver_name, message)
		except Exception:
			pass

	def finalise(self,status):
		self.finished = True
		try:
			_time = time.perf_counter()
			try:
				ascpy.setSolverInterrupt(False)
			except Exception:
				pass

			_p = self.browser.prefs
			_close_on_converged = _p.getBoolPref("SolverReporter","close_on_converged",True)
			_close_on_nonconverged = _p.getBoolPref("SolverReporter","close_on_nonconverged",False)

			if status.isConverged() and _close_on_converged:
				self.report_to_browser(status)
				self.window.response(Gtk.ResponseType.CLOSE)
				return
			
			if not status.isConverged() and _close_on_nonconverged:
				self.report_to_browser(status)
				if self.window:
					self.window.response(Gtk.ResponseType.CLOSE)
				return

			self.fill_values(status)

			if status.isConverged():
				self.progressbar.set_fraction(1.0)
				self.progressbar.set_text("Converged")
			elif status.hasExceededTimeLimit():
				self.progressbar.set_text("Exceeded time limit")
			elif status.hasExceededIterationLimit():
				self.progressbar.set_text("Exceeded iteration limit")
			elif status.isDiverged():
				self.progressbar.set_text("Diverged")
			elif status.isOverDefined():
				self.progressbar.set_text("Over-defined")
			elif status.isUnderDefined():
				self.progressbar.set_text("Under-defined")
					
			self.closebutton.set_sensitive(True)
			self.stopbutton.set_sensitive(False)

			self.report_to_browser(status)

			self.guitime = self.guitime + (time.perf_counter() - _time)
		except Exception as e:
			print("SOME PROBLEM: %s" % str(e))

class SimpleSolverReporter(PythonSolverReporter):
	def __init__(self,browser,message=None):
		#print "CREATING SIMPLESOLVERREPORTER..."
		PythonSolverReporter.__init__(self,browser,message)
		self.lasttime = self.starttime

	def report(self,status):
		_time = time.perf_counter()
		if _time - self.lasttime > self.updateinterval:
			self.lasttime = _time
			_msg = "Solved %d vars in %d iterations" % (status.getNumConverged(),status.getIterationNum())
			self.browser.statusbar.push(self.statusbarcontext, _msg )

		return False

	def finalise(self,status):
		self.report_to_browser(status)
		
