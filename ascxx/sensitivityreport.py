"""Scheduled samples and event sides from one forward sensitivity solve."""
from collections import namedtuple
import math
import sys


def units_info(inst):
	try:
		units = inst.getDisplayUnits(False)
		name = units.getName().toString()
		return name, units.getConversion() or 1.0
	except Exception:
		return "", 1.0


def _label(name, unit):
	return f"{name} [{unit}]" if unit else name


def _ratio(output, denominator):
	if not denominator:
		return output
	return f"({output or '1'})/({denominator})"


class Quantity(namedtuple("Quantity", "name unit factor")):
	"""One display unit equals factor ASCEND base units."""
	__slots__ = ()

	@classmethod
	def from_instance(cls, name, instance):
		unit, factor = units_info(instance)
		return cls(name, "" if unit in ("1", "?") else unit, factor)

	@property
	def label(self):
		return _label(self.name, self.unit)

	def derivative_label(self, parameter, moving=False):
		name = self.name + ("@event" if moving else "")
		return _label(f"d({name})/d({parameter.name})", _ratio(self.unit, parameter.unit))


class SensitivityReport:
	def __init__(self, result, time, outputs, inputs):
		self.result = result
		self.time = time
		self.outputs = outputs
		self.inputs = inputs
		self.times = result.getTimes()

	def _output_headers(self, event=False):
		for output in self.outputs:
			yield output.label
			for parameter in self.inputs:
				yield output.derivative_label(parameter)
				if event:
					yield output.derivative_label(parameter, moving=True)

	def sample_headers(self):
		return ["sample", self.time.label, "event", *self._output_headers()]

	def event_headers(self):
		headers = ["event", "boundary", "direction", self.time.label, "side"]
		headers.extend(self.time.derivative_label(p, moving=True) for p in self.inputs)
		return headers + list(self._output_headers(event=True))

	def _output_values(self, values, fixed, moving=None):
		for i, output in enumerate(self.outputs):
			yield values[i] / output.factor
			for j, parameter in enumerate(self.inputs):
				factor = parameter.factor / output.factor
				yield fixed[i][j] * factor if fixed is not None else math.nan
				if moving is not None:
					yield moving[i][j] * factor

	def sample_rows(self):
		for i, time in enumerate(self.times):
			event = self.result.getSampleEvent(i)
			fixed = None if event >= 0 and self.result.isSampleAmbiguous(i) else self.result.getMatrix(i)
			row = [i, time / self.time.factor, event if event >= 0 else ""]
			row.extend(self._output_values(self.result.getOutputValues(i), fixed))
			yield row

	def event_rows(self):
		r = self.result
		for event in range(r.getNumEvents()):
			meta = [event, r.getEventName(event), r.getEventDirection(event), r.getEventTime(event) / self.time.factor]
			dt = [d * p.factor / self.time.factor for d, p in zip(r.getEventTimeDerivatives(event), self.inputs)]
			for after in (False, True):
				row = meta + ["after" if after else "before"] + dt
				row.extend(self._output_values(r.getEventOutputValues(event, after),
					r.getEventLimit(event, after), r.getEventMatrix(event, after)))
				yield row

	def _plot_points(self):
		"""Insert both event limits, with a line break even between grid points."""
		r = self.result
		event = 0
		for i in range(len(self.times) + 1):
			time = self.times[i] if i < len(self.times) else math.inf
			while event < r.getNumEvents() and r.getEventTime(event) <= time:
				t = r.getEventTime(event)
				yield t, r.getEventOutputValues(event, False), r.getEventLimit(event, False), "before"
				yield math.nan, None, None, None
				yield t, r.getEventOutputValues(event, True), r.getEventLimit(event, True), "after"
				event += 1
			# The solver associates samples with roots using its own roundoff
			# test. The two limits replace such a sample even at the last time.
			if i < len(self.times) and r.getSampleEvent(i) < 0:
				yield time, r.getOutputValues(i), r.getMatrix(i), None

	def _plot_groups(self, scale):
		"""Group comparable curves and give each input its step in base units."""
		relative = []
		raw = {}
		for j, (p, value) in enumerate(zip(self.inputs, self.result.getInputValues())):
			if scale == "relative" and value != 0:
				relative.append((j, 0.01 * value))
			else:
				if scale == "relative":
					print(f"NOTE: {p.name} starts at zero. Plotting its raw derivative.", file=sys.stderr)
				raw.setdefault(p.unit, []).append((j, p.factor))
		if relative:
			yield None, relative
		yield from raw.items()

	def plot(self, scale):
		try:
			import matplotlib.pyplot as plt
			from matplotlib.widgets import MultiCursor
		except ImportError as exc:
			raise RuntimeError(f"Plotting requested but matplotlib is unavailable ({exc})") from exc

		groups = list(self._plot_groups(scale))
		steps = {j: step for _, columns in groups for j, step in columns}
		times = []
		sides = {"before": [], "after": []}
		values = [[] for _ in self.outputs]
		curves = [[[] for _ in self.inputs] for _ in self.outputs]
		for time, y, fixed, side in self._plot_points():
			if side:
				sides[side].append(len(times))
			times.append(time / self.time.factor)
			for i, out in enumerate(self.outputs):
				values[i].append(math.nan if y is None else y[i] / out.factor)
				for j, curve in enumerate(curves[i]):
					curve.append(math.nan if fixed is None else fixed[i][j] * steps[j] / out.factor)

		def draw(ax, series, color, label=None, style="-", **markers):
			ax.plot(times, series, color=color, label=label, linestyle=style, linewidth=1.9, **markers)
			for side, indices in sides.items():
				if indices:
					ax.plot([times[k] for k in indices], [series[k] for k in indices],
						"o", ms=4.5, color=color, mfc="white" if side == "before" else color,
						label=side if label is None else None)

		colors = ("#0072B2", "#D55E00", "#008561", "#894A96", "#A87200", "#396579")
		styles = ("-", "--", "-.", ":")
		shapes = ("o", "s", "^", "D", "v", "p")
		for i, out in enumerate(self.outputs):
			count = len(groups) + 1
			fig, axes = plt.subplots(count, 1, sharex=True, figsize=(10, 3 * count + 1))
			axes[0].set_title(out.name, loc="left", fontweight="bold")
			axes[0].set_ylabel(_label("Value", out.unit))
			draw(axes[0], values[i], "#203D51")
			if sides["before"]:
				axes[0].legend(loc="best", ncol=2, framealpha=1, edgecolor="none")
			for ax, (denominator, columns) in zip(axes[1:], groups):
				if denominator is None:
					ax.set_title("Predicted effect of a 1% change in one input at a time", loc="left")
					ax.set_ylabel(_label("Change", out.unit))
				else:
					ax.set_title("Raw sensitivity", loc="left")
					ax.set_ylabel(_label("Derivative", _ratio(out.unit, denominator)))
				ax.axhline(0, color="#8999A5", linewidth=0.9)
				for order, (j, _) in enumerate(columns):
					# Stagger markers to expose overlapping curves. In event
					# plots reserve markers for the two sides of the root.
					markers = {}
					if not sides["before"] and len(columns) > 1:
						stride = max(len(columns), len(times) // 8)
						offset = order * stride // len(columns)
						markers = dict(marker=shapes[j % len(shapes)], ms=4.5, mfc="white",
							markevery=(offset, stride))
					draw(ax, curves[i][j], colors[j % len(colors)], self.inputs[j].name,
						styles[order % len(styles)], **markers)
				ax.legend(loc="best", ncol=2 if len(columns) > 2 else 1)
			for ax in axes:
				ax.grid(axis="y", color="#DDE3E8", linewidth=0.7)
				ax.margins(x=0.02, y=0.14)
				for k in sides["before"]:
					ax.axvline(times[k], color="#82929F", linestyle=":", linewidth=1, zorder=0)
				for edge in ("top", "right"):
					ax.spines[edge].set_visible(False)
			axes[-1].set_xlabel(self.time.label)
			fig.tight_layout(pad=1.6)
			# Retain the cursor for the lifetime of the figure.
			fig._sensitivity_cursor = MultiCursor(fig.canvas, axes, color="#55717F", linewidth=1)
		plt.show()
