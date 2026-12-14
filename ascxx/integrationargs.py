"""Shared integration options for the a4 launcher and its runmodel subprocess."""
import pathlib
from collections import namedtuple

DEFAULT_INTEGRATOR = "IDA"
DEFAULT_DURATION = 100.0
DEFAULT_STEPS = 30
SENS_RTOL = 1e-9
SENS_ATOL = 1e-10
SENS_MAX_SUBSTEPS = 100000


def add_integrate_args(parser):
	parser.add_argument("--engine", "-e", help=f"Integrator engine (default {DEFAULT_INTEGRATOR})")
	parser.add_argument("--start", "-s", type=float, help="Integration start value in the selected units")
	parser.add_argument("--duration", "-d", type=float, help=f"Duration in the selected units (default {DEFAULT_DURATION:g})")
	parser.add_argument("--steps", type=int, help=f"Number of reporting intervals (default {DEFAULT_STEPS})")
	parser.add_argument("--units", "-u", help="Units for integration bounds, e.g. 's' or 'h'")
	parser.add_argument("--rtol", type=float, help=f"IDA relative tolerance (sensitivity default {SENS_RTOL:g})")
	parser.add_argument("--atol", type=float, help=f"IDA scalar absolute tolerance in base units (sensitivity default {SENS_ATOL:g})")
	parser.add_argument("--max-substeps", type=int, help=f"Maximum internal steps per report (sensitivity default {SENS_MAX_SUBSTEPS})")
	parser.add_argument("--output", "-o", type=pathlib.Path, help="Write observed time series to a TSV file")
	parser.add_argument("--plot", action="store_true", help="Plot observations or, with --sens-of, values and sensitivities")
	parser.add_argument("--microstates", nargs="?", choices=("none", "endpoints", "all"), const="all", default="endpoints",
		help="Same-time event rows for observations (default endpoints, bare --microstates selects all)")

	group = parser.add_argument_group("forward sensitivities (IDA built with IDAS)")
	group.add_argument("--sens-of", action="append", metavar="VAR", help="Select a real output (repeatable, independent of OBSERVE)")
	group.add_argument("--wrt", action="append", metavar="VAR", help="Differentiate with respect to a fixed real parameter (repeatable)")
	group.add_argument("--wrt-initial", action="append", metavar="VAR", help="Differentiate with respect to a prescribed initial state (repeatable)")
	group.add_argument("--sens-output", type=pathlib.Path, metavar="FILE", help="Write scheduled values and raw derivatives to TSV (default prints a table)")
	group.add_argument("--event-output", type=pathlib.Path, metavar="FILE", help="Write event times, values and derivatives on both sides to TSV")
	group.add_argument("--sens-scale", choices=("relative", "raw"), help="Plot the effect of a 1%% input change (default) or raw derivatives")


def integration_argv(args):
	"""An integration option also requests integration for 'a4 run'."""
	flags = []
	for key in ("engine", "start", "duration", "steps", "units", "rtol", "atol", "max_substeps",
			"output", "sens_output", "event_output", "sens_scale"):
		value = getattr(args, key)
		if value is not None:
			flags.extend(["--" + key.replace("_", "-"), str(value)])
	for key in ("sens_of", "wrt", "wrt_initial"):
		for name in getattr(args, key) or ():
			flags.extend(["--" + key.replace("_", "-"), name])
	if args.plot:
		flags.append("--plot")
	if args.microstates != "endpoints":
		flags.extend(["--microstates", args.microstates])
	if args.integrate or flags:
		return ["--integrate"] + flags
	return []


SensitivityRequest = namedtuple("SensitivityRequest", "outputs parameters initial sample_path event_path scale")


def sensitivity_request(args):
	if all(v is None for v in (args.sens_of, args.wrt, args.wrt_initial, args.sens_output, args.event_output, args.sens_scale)):
		return None
	if not args.sens_of or not (args.wrt or args.wrt_initial):
		raise ValueError("Forward sensitivities require --sens-of and at least one --wrt or --wrt-initial.")
	if args.sens_scale and not args.plot:
		raise ValueError("--sens-scale requires --plot. TSV files always contain raw derivatives.")
	paths = {"model": args.file}
	for option, path in (("--output", args.output), ("--sens-output", args.sens_output), ("--event-output", args.event_output)):
		if path is None:
			continue
		if path.is_dir() or not path.parent.is_dir():
			raise ValueError(f"{option} needs a file in an existing directory, got '{path}'.")
		for other, previous in paths.items():
			if path.resolve() == previous.resolve() or (path.exists() and previous.exists() and path.samefile(previous)):
				raise ValueError(f"{option} and {other} must use different files.")
		paths[option] = path
	return SensitivityRequest(args.sens_of, args.wrt or [], args.wrt_initial or [],
		args.sens_output, args.event_output, args.sens_scale or "relative")
