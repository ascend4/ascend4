import argparse
import os
import pathlib
import re
import sys

def _process_is_privileged():
	if not hasattr(os, "getuid"):
		return False
	return (
		os.getuid() == 0 or os.geteuid() == 0
		or os.getgid() == 0 or os.getegid() == 0
		or os.getuid() != os.geteuid()
		or os.getgid() != os.getegid()
	)

if _process_is_privileged():
	sys.exit("ASCEND refuses to run with root or mismatched effective user/group IDs.")

from plotutils import (
	group_series,
	group_ylabel,
	plot_grouped_time_series,
)
from sensitivityreport import Quantity, SensitivityReport
from integrationargs import (
	DEFAULT_INTEGRATOR, DEFAULT_DURATION, DEFAULT_STEPS,
	SENS_RTOL, SENS_ATOL, SENS_MAX_SUBSTEPS,
	add_integrate_args, integration_argv, sensitivity_request,
)


_COMPONENT = re.compile(r"\.([A-Za-z_][A-Za-z_0-9]*)|\[(-?[0-9]+)\]|\['([^'\t\r\n]*)'\]")


def _resolve_variable(sim, name):
	"""Follow model children and integer or symbol subscripts directly in ASCEND."""
	path = "." + name
	pos = 0
	instance = sim.getModel()
	while pos < len(path):
		match = _COMPONENT.match(path, pos)
		if not match:
			raise ValueError(f"Invalid variable name '{name}'.")
		child, index, symbol = match.groups()
		try:
			if child is not None:
				instance = instance.__getattr__(child)
			else:
				instance = instance[int(index) if index is not None else symbol]
		except (RuntimeError, IndexError, TypeError, OverflowError) as exc:
			raise ValueError(f"Unable to resolve variable '{name}' ({exc}).") from exc
		pos = match.end()
	return instance


def _print_requested_vars(sim, printvars):
	for varname in printvars:
		var = _resolve_variable(sim, varname)
		print(f"{var} = {var.getValue()}")


def _print_default_study_vars(sim):
	hooks = sim.getSolverHooks()
	if hooks is None:
		return
	for var in hooks.getStudyPrintVars(sim):
		print(f"{sim.getInstanceName(var)} = {var.getValue()}")


def _find_method(model_type, method_name):
	for meth in model_type.getMethods():
		if meth.getName() == method_name:
			return meth
	raise RuntimeError(f"Method '{method_name}' not found.")


def _find_optional_method(model_type, method_name):
	for meth in model_type.getMethods():
		if meth.getName() == method_name:
			return meth
	return None


def _needs_final_solve(sim):
	return sim.isSolveDirty()


def _status_label(status):
	if status.isConverged():
		return "converged"
	if status.isReadyToSolve():
		return "ready"
	if status.isDiverged():
		return "diverged"
	if status.isInterrupted():
		return "interrupted"
	if status.hasExceededTimeLimit():
		return "time-limit"
	if status.hasExceededIterationLimit():
		return "iteration-limit"
	if status.hasResidualCalculationErrors():
		return "residual-errors"
	if status.isOverDefined():
		return "over-defined"
	if status.isUnderDefined():
		return "under-defined"
	return "not-converged"


def _print_simstatus(sim, integrated=False):
	state = "integrated" if integrated else "solved"
	parts = []
	if sim.isMethodRunning():
		state = "running-method"
	elif (not integrated) and sim.isSolveDirty():
		state = "dirty"
	parts.append(f"state={state}")
	if integrated:
		print("STATUS: " + ", ".join(parts))
		return
	try:
		target = sim.getSolveTargetName()
	except Exception:
		target = ""
	if target:
		parts.append(f"target={target}")
	try:
		parts.append(f"solver={sim.getSolver().getName()}")
	except Exception:
		pass
	try:
		parts.append(f"solver_status={_status_label(sim.getStatus())}")
	except Exception:
		pass
	print("STATUS: " + ", ".join(parts))


class CliSolverReporter:
	def __init__(self, ascpy, sim=None, stream=None):
		class _Reporter(ascpy.SolverReporter):
			def __init__(self, owner):
				self._owner = owner
				ascpy.SolverReporter.__init__(self)

			def report(self, status):
				return self._owner.report(status)

			def finalise(self, status):
				self._owner.finalise(status)

			def reportProgress(self, solver_name, message):
				self._owner.report_progress(solver_name, message)

		self.ascpy = ascpy
		self.sim = sim
		self.stream = stream if stream is not None else sys.stdout
		self.reporter = _Reporter(self)

	def set_sim(self, sim):
		self.sim = sim

	def report(self, status):
		try:
			iter_num = status.getIterationNum()
		except Exception:
			iter_num = None
		try:
			label = _status_label(status)
		except Exception:
			label = "unknown"
		parts = [f"solver_status={label}"]
		if iter_num is not None:
			parts.append(f"iter={iter_num}")
		print("SOLVER_STATUS: " + ", ".join(parts), file=self.stream)
		return 0

	def finalise(self, status):
		try:
			label = _status_label(status)
		except Exception:
			label = "unknown"
		print(f"SOLVER_FINAL: solver_status={label}", file=self.stream)

	def report_progress(self, solver_name, message):
		prefix = f"SOLVER_PROGRESS: solver={solver_name}" if solver_name else "SOLVER_PROGRESS:"
		print(f"{prefix}, {message}", file=self.stream)


def _same_time(a, b):
	scale = max(1.0, abs(a), abs(b))
	return abs(a - b) <= 1e-12 * scale


def _get_units_info(inst, autoscale=True):
	try:
		if inst.isReal() and inst.isDimensionless():
			return "", 1.0
		units = inst.getDisplayUnits(autoscale)
		name = units.getName().toString()
		conversion = units.getConversion()
		if conversion == 0:
			conversion = 1.0
		if name in ("?", "dimensionless", "[dimensionless]"):
			name = ""
		return name, conversion
	except Exception:
		return "", 1.0


def _display_label(inst, sim):
	label = sim.getInstanceName(inst)
	if inst.isReal():
		units_name, _ = _get_units_info(inst)
		if units_name and units_name != "1":
			label += f" [{units_name}]"
	return label


def _display_value(inst):
	if inst.isReal():
		_, conversion = _get_units_info(inst)
		return inst.getRealValue() / conversion
	if inst.isBool():
		return "TRUE" if inst.getBoolValue() else "FALSE"
	if inst.isInt():
		return inst.getIntValue()
	if inst.isSelector():
		return "'" + str(inst.getSelectorValue()) + "'"
	if inst.isSymbol():
		return "'" + str(inst.getSymbolValue()) + "'"
	return inst.getValueAsString()


def _format_cell(value):
	if isinstance(value, bool):
		return "TRUE" if value else "FALSE"
	if isinstance(value, int):
		return str(value)
	if isinstance(value, float):
		return f"{value:.15g}"
	return str(value)


def _mark_event_rows(rows):
	for row in rows:
		row["event"] = False
	for i in range(1, len(rows)):
		if _same_time(rows[i]["time_raw"], rows[i - 1]["time_raw"]):
			rows[i]["event"] = True
			rows[i - 1]["event"] = True


def _filter_rows(rows, microstates):
	if microstates == "all":
		return list(rows)
	if microstates == "endpoints":
		filtered = []
		i = 0
		while i < len(rows):
			j = i + 1
			while j < len(rows) and _same_time(rows[j]["time_raw"], rows[i]["time_raw"]):
				j += 1
			group = rows[i:j]
			filtered.append(group[0])
			if len(group) > 1 and group[-1]["values"] != group[0]["values"]:
				filtered.append(group[-1])
			i = j
		return filtered
	filtered = []
	i = 0
	while i < len(rows):
		j = i + 1
		while j < len(rows) and _same_time(rows[j]["time_raw"], rows[i]["time_raw"]):
			j += 1
		filtered.append(rows[j - 1])
		i = j
	return filtered


def _print_table(headers, rows):
	table_rows = [[_format_cell(v) for v in row] for row in rows]
	widths = [len(h) for h in headers]
	for row in table_rows:
		for i, cell in enumerate(row):
			if len(cell) > widths[i]:
				widths[i] = len(cell)

	def render(row):
		return "  ".join(str(cell).rjust(widths[i]) for i, cell in enumerate(row))

	print(render(headers))
	print("  ".join("-" * width for width in widths))
	for row in table_rows:
		print(render(row))


def _write_tsv(path, headers, rows, formatter=_format_cell):
	with open(path, "w", encoding="utf-8") as fp:
		fp.write("\t".join(headers) + "\n")
		for row in rows:
			fp.write("\t".join(formatter(v) for v in row) + "\n")


def _plot_rows(report):
	try:
		import matplotlib.pyplot as plt
	except Exception as e:
		raise RuntimeError(f"Plotting requested but matplotlib is unavailable ({e})")

	real_columns = [col for col in report["columns"] if col["is_real"]]
	if not real_columns:
		raise RuntimeError("No real-valued observed variables are available for plotting.")

	grouped, order = group_series(real_columns, lambda col: col["units"] if col["units"] else "")
	x_all = [row["time"] for row in report["rows"]]
	event_indices = [i for i, row in enumerate(report["rows"]) if row.get("event")]
	plot_groups = []

	for group in order:
		entries = grouped[group]
		plot_groups.append({
			"ylabel": group_ylabel(entries, lambda col: col["units"], lambda col: col["label"]),
			"series": [
				{
					"label": col["label"],
					"values": [row["values"][col["index"]] for row in report["rows"]],
					"color_index": i,
				}
				for i, col in enumerate(entries)
			],
		})

	plot_grouped_time_series(plt, x_all, plot_groups, report["time_label"], event_indices=event_indices)
	plt.show()


class CliIntegratorReporter:
	def __init__(self, ascpy, sim, integrator, progress=False, stream=None):
		class _Reporter(ascpy.IntegratorReporterCxx):
			def __init__(self, owner, wrapped):
				self._owner = owner
				ascpy.IntegratorReporterCxx.__init__(self, wrapped)

			def initOutput(self):
				try:
					self._owner._capture_columns()
					return 1
				except Exception as e:
					sys.stderr.write(f"runmodel.py: integrator initOutput failed: {e}\n")
					return 0

			def updateStatus(self):
				try:
					self._owner._report_progress()
					return 1
				except Exception as e:
					sys.stderr.write(f"runmodel.py: integrator updateStatus failed: {e}\n")
					return 0

			def recordObservedValues(self):
				try:
					self._owner._capture_row()
					return 1
				except Exception as e:
					sys.stderr.write(f"runmodel.py: integrator recordObservedValues failed: {e}\n")
					return 0

			def closeOutput(self):
				self._owner._report_final()
				return 0

		self.ascpy = ascpy
		self.sim = sim
		self.integrator = integrator
		self.progress = progress
		self.stream = stream if stream is not None else sys.stdout
		self.columns = []
		self.rows = []
		self.reporter = _Reporter(self, integrator)

	def _report_progress(self):
		if not self.progress:
			return
		parts = [f"engine={self.integrator.getName()}"]
		try:
			parts.append(f"step={self.integrator.getCurrentStep()}/{self.integrator.getNumSteps()}")
		except Exception:
			pass
		try:
			parts.append(f"t={self.integrator.getCurrentTime():.17g}")
		except Exception:
			pass
		print("INTEGRATOR_PROGRESS: " + ", ".join(parts), file=self.stream)

	def _report_final(self):
		if not self.progress:
			return
		parts = [f"engine={self.integrator.getName()}"]
		try:
			parts.append(f"step={self.integrator.getCurrentStep()}/{self.integrator.getNumSteps()}")
		except Exception:
			pass
		try:
			parts.append(f"t={self.integrator.getCurrentTime():.17g}")
		except Exception:
			pass
		print("INTEGRATOR_FINAL: " + ", ".join(parts), file=self.stream)

	def _capture_columns(self):
		if self.columns:
			return
		nobs = self.integrator.getNumObservedItems()
		for i in range(nobs):
			inst = self.integrator.getObservedInstance(i)
			units_name, _ = _get_units_info(inst)
			self.columns.append({
				"index": i,
				"instance": inst,
				"label": self.sim.getInstanceName(inst),
				"units": units_name if units_name != "1" else "",
				"is_real": inst.isReal(),
			})

	def _capture_row(self):
		self._capture_columns()
		if not self.columns:
			return
		indep = self.integrator.getIndependentVariable().getInstance()
		_, conversion = _get_units_info(indep)
		time_raw = self.integrator.getCurrentTime()
		row = {
			"time_raw": time_raw,
			"time": time_raw / conversion,
			"values": [_display_value(col["instance"]) for col in self.columns],
			"event": False,
		}
		self.rows.append(row)

	def build_report(self, microstates):
		indep = self.integrator.getIndependentVariable().getInstance()
		time_units, _ = _get_units_info(indep)
		time_label = self.integrator.getIndependentVariable().getName()
		if time_units and time_units != "1":
			time_label += f" [{time_units}]"
		rows = list(self.rows)
		_mark_event_rows(rows)
		rows = _filter_rows(rows, microstates)
		return {
			"time_label": time_label,
			"columns": self.columns,
			"rows": rows,
		}


class CliSolverHooks:
	def __init__(self, ascpy, suppress_integrate=False, reporter=None, progress=False):
		class _Hooks(ascpy.SolverHooks):
			def __init__(self, owner):
				self._owner = owner
				if owner.reporter is not None:
					ascpy.SolverHooks.__init__(self, owner.reporter.reporter)
				else:
					ascpy.SolverHooks.__init__(self)

			def setIntegrator(self, integratorname, sim):
				res = ascpy.SolverHooks.setIntegrator(self, integratorname, sim)
				if res == 0:
					self._owner.integrator_name = integratorname
				return res

			def doObserve(self, request, sim):
				return ascpy.SolverHooks.doObserve(self, request, sim)

			def doIntegrate(self, request, sim):
				self._owner.integrate_request = {
					"start": request.getStart(),
					"stop": request.getStop(),
					"steps": request.getSteps(),
				}
				self._owner.saw_integrate_request = True
				if self._owner.suppress_integrate:
					return 0
				_run_integration(
					ascpy=self._owner.ascpy,
					sim=sim,
					engine=self._owner.integrator_name or DEFAULT_INTEGRATOR,
					start=None,
					duration=None,
					steps=None,
					defaults=self._owner.integrate_request,
					units_token=None,
					output=None,
					plot=False,
					microstates="endpoints",
					progress=self._owner.progress,
				)
				self._owner.integrated = True
				return 0

		self.ascpy = ascpy
		self.suppress_integrate = suppress_integrate
		self.reporter = reporter
		self.progress = progress
		self.integrator_name = None
		self.integrate_request = None
		self.integrated = False
		self.saw_integrate_request = False
		self.hooks = _Hooks(self)

	def did_integrate(self, sim):
		return self.integrated

	def saw_integrate(self, sim):
		return self.saw_integrate_request

	def get_integrate_request(self, sim):
		return self.integrate_request


def _configure_integrator_observed(sim, integrator):
	hooks = sim.getSolverHooks()
	if hooks is None:
		return
	try:
		observed = hooks.getObservedVars(sim)
	except Exception:
		return
	if not observed:
		return
	integrator.clearObservedInstances()
	for inst in observed:
		integrator.addObservedInstance(inst)


def _observed_table(report, output):
	headers = [report["time_label"]]
	headers.extend(
		col["label"] + (f" [{col['units']}]" if col["units"] else "")
		for col in report["columns"]
	)
	rows = ([row["time"]] + row["values"] for row in report["rows"])
	if output is not None:
		_write_tsv(output, headers, rows)
	else:
		_print_table(headers, rows)


def _solve_forward(sim, integrator, request):
	def select(names, option):
		instances = []
		seen = set()
		for name in names:
			inst = _resolve_variable(sim, name)
			if not inst.isReal():
				raise ValueError(f"{option} requires a real variable, got '{name}'.")
			if inst.getInstanceId() in seen:
				raise ValueError(f"Repeated variable or alias '{name}' for {option}.")
			seen.add(inst.getInstanceId())
			instances.append(inst)
		return instances

	params = select(request.parameters, "--wrt")
	initial = select(request.initial, "--wrt-initial")
	outputs = select(request.outputs, "--sens-of")
	time = integrator.getIndependentVariable()
	clock = Quantity.from_instance(time.getName(), time.getInstance())
	rows = [Quantity.from_instance(n, v) for n, v in zip(request.outputs, outputs)]
	columns = [Quantity.from_instance(n, v) for n, v in zip(request.parameters, params)]
	columns.extend(Quantity.from_instance(f"initial({n})", v) for n, v in zip(request.initial, initial))
	result = integrator.solveWithSensitivities(params, outputs, initial)
	return SensitivityReport(result, clock, rows, columns)


def _sensitivity_tables(report, request):
	# str(float) round-trips even when adjacent times differ in their last digits.
	if request.sample_path is None:
		_print_table(report.sample_headers(), report.sample_rows())
	else:
		_write_tsv(request.sample_path, report.sample_headers(), report.sample_rows(), str)
	if request.event_path is not None:
		_write_tsv(request.event_path, report.event_headers(), report.event_rows(), str)
	if report.result.getNumEvents() and any(report.result.isSampleAmbiguous(i) for i in range(len(report.times))):
		print("WARNING: Fixed-time sensitivities at a moving event are undefined (nan). "
			"Use --event-output for the two limits.", file=sys.stderr)


def _configure_accuracy(integrator, forward, rtol, atol, max_substeps):
	if forward:
		# Tighten the default tolerances so estimates of the same crossing's
		# time derivative agree across a reset and its numerical release.
		if rtol is None:
			rtol = SENS_RTOL
		if atol is None:
			atol = SENS_ATOL
		if max_substeps is None:
			max_substeps = SENS_MAX_SUBSTEPS
	if (rtol is not None or atol is not None) and integrator.getName() != "IDA":
		raise ValueError("--rtol and --atol require the IDA engine.")
	if rtol is not None:
		if not 0 < rtol <= 1:
			raise ValueError("--rtol must be greater than zero and at most 1.")
		integrator.setParameter("rtol", rtol)
	if atol is not None:
		if not 0 < atol <= 1e10:
			raise ValueError("--atol must be greater than zero and at most 1e10.")
		integrator.setParameter("atolvect", False)
		integrator.setParameter("atol", atol)
	if max_substeps is not None:
		if not 0 < max_substeps < 2 ** 31:
			raise ValueError("--max-substeps must be a positive 32-bit integer.")
		integrator.setMaxSubSteps(max_substeps)


def _run_integration(ascpy, sim, engine, start, duration, steps, units_token, output, plot,
		microstates, progress=False, defaults=None, sensitivity=None, rtol=None, atol=None, max_substeps=None):
	sim.build()
	integrator = ascpy.Integrator(sim)
	integrator.setEngine(engine or DEFAULT_INTEGRATOR)
	hooks = sim.getSolverHooks()
	if hooks is not None:
		try:
			hooks.applyIntegratorConfig(integrator, sim)
		except Exception:
			pass
	if sensitivity is not None and not integrator.hasForwardSensitivities():
		raise RuntimeError("Forward sensitivities require --engine IDA built with IDA_BACKEND=IDAS.")
	_configure_accuracy(integrator, sensitivity is not None, rtol, atol, max_substeps)
	integrator.findIndependentVar()
	indep_inst = integrator.getIndependentVariable().getInstance()
	display_units = indep_inst.getDisplayUnits(False)
	units = ascpy.Units(units_token) if units_token is not None else display_units
	if units_token is not None:
		# A bare solver_var clock can have wildcard display units.
		dims = display_units.getDimensions()
		if not dims.isWild() and dims != units.getDimensions():
			raise ValueError(f"--units '{units_token}' does not match the independent variable.")

	# setLinearTimesteps and the model's INTEGRATE request use base units.
	# Only the user's numeric overrides and CLI defaults use the selected units.
	conversion = units.getConversion() or 1.0
	start_value = start * conversion if start is not None else (defaults["start"] if defaults else 0.0)
	if duration is not None:
		duration_value = duration * conversion
	elif defaults:
		duration_value = defaults["stop"] - defaults["start"]
	else:
		duration_value = DEFAULT_DURATION * conversion
	steps_value = steps if steps is not None else (defaults["steps"] if defaults else DEFAULT_STEPS)
	if steps_value < 1:
		raise RuntimeError("Integration steps must be at least 1.")

	integrator.setLinearTimesteps(units, start_value, start_value + duration_value, steps_value)
	_configure_integrator_observed(sim, integrator)
	reporter = CliIntegratorReporter(ascpy, sim, integrator, progress=progress)
	integrator.setReporter(reporter.reporter)
	integrator.analyse()

	observed = integrator.getNumObservedItems() or integrator.getNumObservedVars()
	if not observed and (sensitivity is None or output is not None):
		raise RuntimeError("No observed variables are defined. Add OBSERVE statements or obs_id defaults "
			"for --output, or use --sens-of with --sens-output alone.")

	reporter._capture_columns()
	if sensitivity is None:
		integrator.solve()
	else:
		forward = _solve_forward(sim, integrator, sensitivity)

	if observed:
		report = reporter.build_report(microstates)
		_observed_table(report, output)
	if sensitivity is not None:
		_sensitivity_tables(forward, sensitivity)
		if plot:
			forward.plot(sensitivity.scale)
	elif plot:
		_plot_rows(report)

	if units_token is None and (start is not None or duration is not None or not defaults):
		name = units.getName().toString()
		if name not in ("", "1", "?"):
			print(f"NOTE: integration bounds interpreted in independent-variable display units '{name}'.")


def run_ascend_model(
	filen,
	model=None,
	printvars=None,
	test=True,
	runmethod=None,
	integrate=False,
	engine=None,
	start=None,
	duration=None,
	steps=None,
	units=None,
	output=None,
	plot=False,
	microstates="endpoints",
	progress=False,
	solver_progress=False,
	sensitivity=None,
	rtol=None,
	atol=None,
	max_substeps=None,
):
	"""
	Run an ASCEND model from the command line.

	If the model's own methods already performed a solve/integration during
	`on_load`, no extra steady QRSlv solve is forced afterward.
	"""

	import platform
	if platform.system() == "Windows":
		import os
		os.add_dll_directory(pathlib.Path(__file__).parent.parent)
	import ascpy
	try:
		if ascpy.reloadDisplayUnitsOverrides() != 0:
			print("WARNING: failed to reload display-units overrides", file=sys.stderr)
	except Exception as e:
		print(f"WARNING: failed to reload display-units overrides: {e}", file=sys.stderr)
	old_hooks = ascpy.SolverHooksManager.Instance().getHooks()
	integrate = integrate or sensitivity is not None
	progress = bool(progress or solver_progress)
	solver_reporter = CliSolverReporter(ascpy) if progress else None
	cli_hooks = CliSolverHooks(ascpy, suppress_integrate=integrate, reporter=solver_reporter, progress=progress)
	ascpy.SolverHooksManager.Instance().setHooks(cli_hooks.hooks)
	if solver_reporter is not None:
		ascpy.setSolverProgressReporter(solver_reporter.reporter)

	try:
		L = ascpy.Library()
		L.load(str(filen))
		if model is None:
			model = filen.stem
		try:
			T = L.findType(model)
		except RuntimeError as e:
			print(e)
			from pathlib import Path
			for M in L.getModules():
				if Path(M.getFilename()) == Path(filen):
					print(f"Module {M.getFilename()} contains:")
					for m in L.getModuleTypes(M):
						print(f"  {m}")
			sys.exit(2)

		M = T.getSimulation("sim", True)
		if solver_reporter is not None:
			solver_reporter.set_sim(M)
		if runmethod is not None:
			M.run(_find_method(T, runmethod))

		if integrate:
			request_defaults = cli_hooks.get_integrate_request(M)
			effective_engine = engine
			if effective_engine is None and request_defaults is not None:
				effective_engine = cli_hooks.integrator_name
			_run_integration(
				ascpy=ascpy,
				sim=M,
				engine=effective_engine,
				start=start,
				duration=duration,
				steps=steps,
				defaults=request_defaults,
				sensitivity=sensitivity,
				rtol=rtol,
				atol=atol,
				max_substeps=max_substeps,
				units_token=units,
				output=output,
				plot=plot,
				microstates=microstates,
				progress=progress,
			)
		elif cli_hooks.did_integrate(M):
			pass
		elif _needs_final_solve(M):
			try:
				solver = M.getSolver()
			except RuntimeError:
				solver = ascpy.Solver("QRSlv")
			if solver_reporter is not None:
				M.solve(solver, solver_reporter.reporter)
			else:
				M.solve(solver, ascpy.SolverReporter())

		if printvars is not None:
			test = False
			_print_requested_vars(M, printvars)
		elif not integrate and not cli_hooks.did_integrate(M):
			_print_default_study_vars(M)

		if test and not integrate and not cli_hooks.did_integrate(M):
			try:
				self_test = _find_optional_method(T, "self_test")
				if self_test is not None:
					M.run(self_test)
			except Exception as e:
				raise RuntimeError(f"While attempting to run 'self_test': {str(e)}")

		_print_simstatus(M, integrated=integrate or cli_hooks.did_integrate(M))
	finally:
		if solver_reporter is not None:
			try:
				ascpy.setSolverProgressReporter(None)
			except Exception:
				pass
		ascpy.SolverHooksManager.Instance().setHooks(old_hooks)


if __name__ == "__main__":
	p = argparse.ArgumentParser(description="Solve or integrate ASCEND models via the command line.")
	p.add_argument("file", type=pathlib.Path, help="ASCEND model file to be opened")
	p.add_argument("--model", "-m", help="Name of MODEL to instantiate (defaults to filename without extension)")
	p.add_argument("-r", "--run-method", dest="runmethod", help="Run METHOD after 'on_load' and before the final action")
	p.add_argument("-p", "--print", dest="printvars", action="append", nargs="+", help="Variables to print (can be used multiple times). Implies --no-test.")
	p.add_argument("--no-test", "-n", action="store_false", help="Suppress running of 'self_test' method after solving")
	p.add_argument("--integrate", "--int", "-i", action="store_true", help="Run via the integrator API instead of steady-state solve")
	add_integrate_args(p)
	p.add_argument("--progress", action="store_true", help="Print solver/integrator progress messages during runs")
	args = p.parse_args()
	printvars = None
	if args.printvars:
		printvars = [name for group in args.printvars for name in group]

	try:
		run_ascend_model(
			filen=args.file,
			model=args.model,
			printvars=printvars,
			test=args.no_test,
			runmethod=args.runmethod,
			integrate=bool(integration_argv(args)),
			sensitivity=sensitivity_request(args),
			rtol=args.rtol,
			atol=args.atol,
			max_substeps=args.max_substeps,
			engine=args.engine,
			start=args.start,
			duration=args.duration,
			steps=args.steps,
			units=args.units,
			output=args.output,
			plot=args.plot,
			microstates=args.microstates,
			progress=args.progress,
		)
		sys.exit(0)
	except Exception as e:
		sys.stderr.write(f"{pathlib.Path(sys.argv[0]).name}: {str(e)}\n")
		sys.exit(1)
