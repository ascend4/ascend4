# A4SQP/IPOPTC/CONOPT CUTEst Drivers

This directory contains CUTEst package drivers for the A4SQP IPOPT-like C API
for IPOPT's installed `IpStdCInterface.h`, and for CONOPT's installed C API.
They are intentionally outside normal ASCEND builds.

The local stock CUTEst `ipopt` package uses the older Fortran IPOPT interface
and segfaulted in smoke testing. The `ipoptc` package here uses the same C
callback shape as the A4SQP driver, which makes the benchmark wiring more
comparable.

## Install Package Hooks

```sh
solvers/a4sqp/cutest/install_cutest_package.sh
```

This creates:

- `$CUTEST/src/a4sqp/a4sqp_main.c` as a symlink to this driver.
- `$CUTEST/src/a4sqp/makemaster` as a symlink to this make hook.
- `$CUTEST/packages/defaults/a4sqp` as the runcutest package definition.
- `$CUTEST/src/ipoptc/ipoptc_main.c` as a symlink to the IPOPT C driver.
- `$CUTEST/src/ipoptc/makemaster` as a symlink to the IPOPT C make hook.
- `$CUTEST/packages/defaults/ipoptc` as the runcutest package definition.
- `$CUTEST/src/conoptc/conoptc_main.c` as a symlink to the CONOPT C driver.
- `$CUTEST/src/conoptc/makemaster` as a symlink to the CONOPT C make hook.
- `$CUTEST/packages/defaults/conoptc` as the runcutest package definition.

## Run One Problem

```sh
export CUTEST=/home/john/CUTEst
export SIFDECODE=/home/john/sifdecode
export ARCHDEFS=/home/john/archdefs
export ASCEND_ROOT=/home/john/ascend
export LD_LIBRARY_PATH=/home/john/ascend/solvers/a4sqp:/home/john/ascend:/home/john/.local/lib:${LD_LIBRARY_PATH:-}

runcutest -p a4sqp -D HS11
runcutest -p ipoptc -D HS11
runcutest -p conoptc -D HS11
```

Each driver prints one JSON result line containing dimensions, classification,
status, objective, violation, and CUTEst callback counts. A4SQP records its SQP
and QP diagnostics; IPOPT fields that are not currently collected are emitted
as `null`.

For A4SQP, `termination_reason` identifies the final stop and `sqp_attempts`
lists each attempt in execution order, including its Hessian, row scaling,
stopping residuals and tolerances when available. An empty list occurs when
the least-squares solver returns directly. A backend-confirmed QP limit can
supply a `qp_limit_option`. [Reading termination reports](../TERMINATION_DIAGNOSTICS.md)

## Run A Small Comparison

```sh
solvers/a4sqp/cutest/run_a4sqp_cutest.py \
  --solver both \
  --out /tmp/a4sqp_ipoptc.jsonl \
  --log-dir /tmp/a4sqp_ipoptc_logs \
  --rebuild \
  HS11 ROSENBR
```

To create a starter fixed-size smooth NLP list from the local MASTSIF
classification database:

```sh
solvers/a4sqp/cutest/make_cutest_problem_list.py \
  --fixed-size-only \
  --max-n 100 \
  --max-m 100 \
  --limit 50 \
  --out /tmp/cutest_nlp_small.txt

solvers/a4sqp/cutest/run_a4sqp_cutest.py \
  --solver both \
  --problem-file /tmp/cutest_nlp_small.txt \
  --out /tmp/a4sqp_ipoptc_small.jsonl \
  --tsv-out /tmp/a4sqp_ipoptc_small.tsv \
  --log-dir /tmp/a4sqp_ipoptc_small_logs \
  --timeout-sec 30
```

Useful environment/option overrides:

- `--max-iter N` or `A4SQP_MAX_ITER=N`
- `--tol VALUE` or `A4SQP_TOL=VALUE` sets the stationarity and step tolerances.
  The driver gives `A4SQP_FEAS_TOL` and `A4SQP_STEP_TOL` priority for their
  respective settings in both the least-squares pre-solve and SQP.
- `--acceptable-iter N` or `A4SQP_ACCEPTABLE_ITER=N`
- `--acceptable-tol VALUE` or `A4SQP_ACCEPTABLE_TOL=VALUE`
- `--kkt-convergence`, `--no-kkt-convergence`, or
  `A4SQP_KKT_CONVERGENCE=0|1`
- `--filter-accept` or `A4SQP_FILTER_ACCEPT=1`
- `--filter-margin VALUE` or `A4SQP_FILTER_MARGIN=VALUE`
- `--trust-unconstrained` or `A4SQP_TRUST_UNCONSTRAINED=1`
- `--restoration` or `A4SQP_RESTORATION=1`
- `--restoration-trigger-iter N` or `A4SQP_RESTORATION_TRIGGER_ITER=N`
  (`N <= 0` uses the conservative default trigger count, currently 3)
- `--restoration-improve VALUE` or `A4SQP_RESTORATION_IMPROVE=VALUE`
- `--restoration-margin VALUE` or `A4SQP_RESTORATION_MARGIN=VALUE`
- `--restoration-handoff-reduction VALUE` or `A4SQP_RESTORATION_HANDOFF_REDUCTION=VALUE`
- `--restoration-reentry-factor VALUE` or `A4SQP_RESTORATION_REENTRY_FACTOR=VALUE`
  (default `2.0`)
- `--elastic-penalty VALUE` or `A4SQP_ELASTIC_PENALTY=VALUE`
- `--a4sqp-qp-iteration-limit N` or `A4SQP_QP_ITERATION_LIMIT=N` overrides
  the core limit on each HiGHS solve. Omitting both inherits the A4SQP
  default (2,000). An explicit zero disables the limit.
- `--a4sqp-hessian BFGS|BFGS_LAGRANGIAN|EXACT_OBJ|EXACT_LAGRANGIAN|AUTO` or `A4SQP_HESSIAN=...`
- `A4SQP_CONSTRAINT_PROBE_LIMIT=N` caps the extra constraint Jacobian calls
  used to estimate curvature during an exact-objective AUTO retry. The default
  is 128 per solve. Zero disables probing and leaves the Lagrangian BFGS
  retries available. The core only probes on the second exact attempt, with
  at most nine variables and no caller-supplied scale vectors. With KKT
  convergence enabled, `stalled_exact_model` in the attempt history means the
  solver switched after 24 accepted iterations without sufficient progress.
- `A4SQP_VARIABLE_SCALE_PRIORITY=AUTO|MODEL|START` selects variable nominals.
  The default `AUTO` uses supplied scales and can infer nominals on an eligible
  constrained retry when neither variable nor row scales were supplied.
  `MODEL` uses supplied variable nominals (unit scales if absent) on every
  attempt. `START` prefers starting magnitudes from the first SQP attempt.
  `--a4sqp-scaleopt NONE` disables row scaling and uses unit variable
  scales in both LSQ and SQP. This also overrides `START` and
  `--a4sqp-x-scale` (`A4SQP_X_SCALE`).
- [Matching native ASCEND settings](#matching-native-ascend-settings) describes
  how to request the same recovery strategies in a model.
- `--try-lsq OFF|GAUSS|LM|AUTO|PROJECTED_NEWTON|CONTINUATION` or `A4SQP_TRY_LSQ=...` controls the experimental
  CUTEst objective-group least-squares path. Both the standalone driver
  and the runner default to `LM` for unbounded fits. Use `OFF` to bypass
  the pre-solve. Mode names are case-insensitive and `0` means `OFF`.
  The runner and the compiled driver reject unknown names.
  For finite bounds, select `AUTO` for bounded LM or
  `GAUSS` for Gauss–Newton. Both modes hold variables at active bounds
  when descent points out of the box and release them when the gradient
  reverses. Both stages treat lower bounds at or below
  `A4SQP_NLP_LOWER_BOUND_INF` and upper bounds at or above
  `A4SQP_NLP_UPPER_BOUND_INF` as absent.
  Problems with constraint rows start with ordinary SQP.
  Both projected Newton modes require
  an unbounded fit and an explicit affine block
  (`--lsq-affine-vars`) and request the exact objective Hessian through
  `CUTEST_udh`. `CONTINUATION` adds a decreasing all-variable penalty,
  a sinh coordinate map and a trust region. It requires an A4SQP build
  with LAPACK. [Matched results](../CUTEST_DIAMON.md#continuation-in-the-shared-core)
- On eligible unconstrained fits, `--try-lsq AUTO` starts with ordinary LM.
  The common solver resolves the requested Hessian model. With the CUTEst
  Hessian callback, `--a4sqp-hessian AUTO` qualifies alongside `EXACT_OBJ`
  and `EXACT_LAGRANGIAN`. Discovery requires an unbounded fit, LAPACK, dense QR,
  no declared affine variables and at least 1,000 residuals or 200,000 dense
  Jacobian entries. Only a stalled or iteration-limited LM run with iterations
  left triggers discovery. The driver checks the element Hessians once, then
  tests the signed residuals at two anchors. A validated block permits
  continuation from the published start with the remaining iteration budget.
  For a successful solve the driver prints the direct continuation options.
- On constrained fits, `--try-lsq AUTO` can retry an iteration-limit or step
  failure when all constraints are linear and both scaling policies are AUTO.
  The driver checks for weighted square groups and a zero-start variable whose
  nominal can be inferred from a two-variable balance. The common solver
  then tries constrained Gauss–Newton with the original bounds and rows.
  A retry uses at most 64 additional major iterations and 64 residual-Jacobian
  evaluations. The retry has its own allowance and reports `GAUSS_NEWTON`
  as its curvature model.
  The JSON records `constrained_lsq_screened`, `constrained_lsq_jacobians` and
  `constrained_lsq_accepted`. An accepted retry also retains the original SQP
  attempt history in `ordinary_sqp`. [ANTWERP study](../CUTEST_ANTWERP.md)
- `--lsq-discovery-mib N` (`A4SQP_LSQ_DISCOVERY_MIB`) sets the budget
  for estimated discovery workspace. The default is 512 MiB per solve. Zero
  disables discovery. The in-process probe checks the estimate before allocating
  the element Hessians and checks each allocation. On Linux it also consults
  available host and cgroup v2 memory. Process-wide memory limits stay in effect.
  After each element-Hessian call the driver frees the probe buffers and reloads
  the unconstrained CUTEst workspace before continuation or SQP. A budget skip
  needs no reload. A rejected block or a reported allocation failure preserves
  the LM handoff. If reloading itself fails, the driver reports
  `cutest_workspace_reset_failed`; `A4SQP_DUMP_X=1` includes the saved LM point.
  The JSON records the estimate, evaluation counts and `discovery_workspace_reset`.
  Native ASCEND and the declared-block CUTEst route get their affine block directly.
- `--lsq-max-iter N` or `A4SQP_LSQ_MAX_ITER=N` caps the LSQ pre-solve. The
  default `0` inherits the SQP iteration limit for direct modes. AUTO gives
  large fits up to 20 LM iterations by default. When discovery is enabled on
  an eligible fit, LM and continuation share the smaller of the SQP limit and
  any explicit LSQ limit. Only an actual AUTO continuation attempt reduces
  the per-attempt SQP limit by the combined LM and continuation iterations.
- `--lsq-fallback-start original|improved` or `A4SQP_LSQ_FALLBACK_START=...`
  controls the SQP start after a stall or iteration limit. The default
  `improved` keeps the last accepted point. `original` restores the start.
  An evaluation failure in the initial fit also restores the start.
- `--lsq-affine-vars B1,B3,B6` or `A4SQP_LSQ_AFFINE_VARS=B1,B3,B6`
  declares unbounded variables that enter every residual jointly affinely at
  fixed values of the remaining variables. This example applies to GAUSS1LS
  through GAUSS3LS. The driver fits these coefficients at each nonlinear trial.
  With the default LM policy an empty declaration uses the ordinary LSQ solve. [Variable-projection study](../CUTEST_DIAMON.md#running-variable-projection-in-the-a4sqp-cutest-driver)
- `--lsq-linear-solver DENSE_QR|NORMAL` or `A4SQP_LSQ_LINEAR_SOLVER=...`
  controls the LSQ trial-step linear solve. The default is `DENSE_QR`.
- `--lsq-damping-update NIELSEN|MINPACK|BOLD|TRUST` or
  `A4SQP_LSQ_DAMPING_UPDATE=...` sets the LM update rule. The default is `NIELSEN`.
- `--lsq-lambda-init VALUE` or `A4SQP_LSQ_LAMBDA_INIT=VALUE` sets the initial
  damping. Zero selects the built-in value.
- `--lsq-scaled-stationarity`, `--no-lsq-scaled-stationarity` or
  `A4SQP_LSQ_SCALED_STATIONARITY=0|1` controls diagonal scaling by the
  weighted normal matrix in the preliminary stationarity test. The default
  is off. The final gradient check always uses SQP variable scales.

Focused notes for the dense QR LSQ CUTEst work are in
`solvers/a4sqp/CUTEST_LSQ_DENSE_QR_EXPERIMENT.md`.

- `--a4sqp-hess-reg VALUE` or `A4SQP_HESS_REG=VALUE`
- `--ipopt-max-iter N` or `IPOPTC_MAX_ITER=N`
- `--ipopt-tol VALUE` or `IPOPTC_TOL=VALUE`
- `--ipopt-hessian limited-memory|exact` or `IPOPTC_HESSIAN=...`
- `--conopt-max-iter N` or `CONOPTC_MAX_ITER=N`
- `--tol VALUE` is also passed to CONOPT as `CONOPTC_FEAS_TOL`,
  `CONOPTC_OPT_TOL`, and `CONOPTC_OBJ_TOL`
- `--solver a4sqp|ipoptc|conoptc|both|all`
- `--jobs N` runs independent problem/package jobs concurrently. For `N > 1`
  the runner creates one private CUTEst tree per worker under `--workdir` so
  concurrent `runcutest` invocations do not mutate the same
  `objects/.../libcutest.a` archive.
- `--timeout-sec SECONDS` records a timeout JSON entry and continues with the
  next solver/problem pair.

Do not run multiple `runcutest` processes against the same writable CUTEst tree.
CUTEst rebuilds package/tool archives as part of normal `runcutest` execution,
and concurrent invocations can corrupt the shared archive. Use this runner's
`--jobs` option instead; it isolates each worker's CUTEst object tree while
still keeping each solver process single-threaded.

The CUTEst driver can use the standalone C API's BFGS path or CUTEst exact
Hessians. Exact Hessians are regularized to PSD before the QP model is built.

The CUTEst package compiles `a4sqp_cutest_lsq.F90` to extract residuals.
The shim reads CUTEst's internal `CUTEST_data_global` and
`CUTEST_work_global(1)` structures after setup, verifies that objective groups
are square/L2 groups with positive scale, and exposes the pre-square group
arguments as residuals. The driver checks `try_lsq`, variable bounds,
objective availability and the CUTEst classification letter before calling the shim. Recognised
fits use the [shared pre-solve](../a4sqp_lsq.c) in `liba4sqp.so`. If the probe
fails, the driver goes directly to SQP.

When `used_lsq=1`, `iterations` includes the LSQ work. After a handoff,
`used_lsq=0` and `lsq_iterations` records the separate pre-solve cost.
`lsq_handoff_improved=1` means SQP started at the changed fit point.
Use `sqp_attempts` to count iterations across multiple SQP attempts.

Acceptable convergence is disabled by default. A positive `--acceptable-iter`
enables relaxed LSQ termination. The count of consecutive acceptable
iterations applies to SQP. LSQ checks its own stopping conditions and reports
`A4SqpSolvedToAcceptableLevel` when the final gradient exceeds the strict
tolerance but meets the relaxed one. Every candidate solution, including
the final permitted step, must pass an independent check of the original
objective gradient. This uses the same variable scales as SQP and ignores
outward descent at active bounds. The driver reuses the checked gradient
for reporting. A finite norm above tolerance gives `lsq_status=5` and
allows SQP to continue. An infeasible fit gives `lsq_status=6` and
restores the original point for SQP, even with `IMPROVED` selected.

KKT-residual convergence is enabled by default in this runner, although the
standalone C API default remains off for compatibility. Use
`--no-kkt-convergence` to reproduce legacy small-step convergence behavior.

On the current 20-problem fixed-size smoke sample, default KKT-residual
convergence gives 4/20 clean strict successes. Adding `--acceptable-iter 5`
raises that to 11/20 clean strict-or-acceptable successes without accepting the
legacy high-stationarity cases.

Each JSON result includes `outcome_class` for failure taxonomy. The
`--filter-accept` and `--trust-unconstrained` profiles are experimental
globalization probes; early 20-problem smoke testing did not improve pass count,
so they are not recommended as defaults.

A4SQP records KKT diagnostics in each JSON row: `kkt_error`,
`dual_infeasibility_inf`, `complementarity_inf`, and `kkt_lambda_sign`. The
taxonomy flags successful solver statuses with high KKT residual as
`strict_success_high_kkt` or `acceptable_success_high_kkt`; with default
KKT-residual convergence these should normally be reported as stationarity
failures instead of successes.

## Matching native ASCEND settings

To request the equivalent of `--try-lsq AUTO --a4sqp-hessian AUTO` with
discovery enabled, use these settings in the model's `on_load` method.

```ascend
SOLVER A4SQP;
OPTION hessian 'AUTO';
OPTION try_lsq 'AUTO';
OPTION lsq_variable_projection 'AUTO';
```

Both adapters try LM first on eligible large unbounded fits. Only after LM
stalls does ASCEND look for jointly affine variables in the expression.
CUTEst uses numerical probes under a memory limit. Both check the gradient
of the full objective before accepting convergence from continuation.
In ASCEND, `lsq_variable_projection='OFF'` skips the search and `'ON'`
requests projection up front. Both adapters can eliminate only unbounded
columns. In ASCEND, `OPTION lsq_fallback_start 'ORIGINAL';` has
the same effect as `--lsq-fallback-start original`.

For constrained recovery add `OPTION scaleopt 'AUTO';` and leave
`variable_scale_priority` at `AUTO`. ASCEND checks both sides of each
constraint for linearity and keeps the model's variable and row scales.
CUTEst uses its linearity flags and infers missing nominals from balances.
The common retry is limited to 200 variables, 200 rows and 2,000 residuals.
It must pass the KKT test and the original bounds and constraints without
worsening the objective. Otherwise the ordinary SQP result is retained.
Use `try_lsq='OFF'` to skip LSQ recognition and recovery.

The native defaults remain BFGS, LM and projection off. The benchmark
runner also sets tolerances and other options independently. See the
[native regression models](../../../models/test/a4sqp/lsq_basic.a4c).

## Constrained exact-objective recovery

With `EXACT_OBJ`, the Hessian callback receives zero constraint multipliers. The SQP step can still need the curvature of a nonlinear constraint. When AUTO scaling manages both scale vectors and Hessian fallback is enabled, the core can use the following information from the ordinary model callbacks.

- On the second exact attempt, a small model can supply curvature through differences of its constraint Jacobian within the variable bounds. The core stores the separate row estimates and reweights them with the current multipliers while they predict the observed Jacobian to tolerance. Each construction reserves at most `2*n+2` callbacks, including restoration of the caller's evaluation point. A failed perturbation leaves the objective model available. Failure to restore the point is an evaluation error.
- A subsequent Lagrangian BFGS retry learns curvature from already accepted steps. If needed, a final retry uses thresholded row scaling when it gives a distinct model. With KKT stopping, the exact attempts can hand off early when neither feasibility nor the KKT residual makes 10% progress in 24 accepted iterations. The ordinary convergence tests run first. Native ASCEND supplies both scale vectors and uses its separate 16-step continuation.

One common configuration verified 147/160 on the broad suite, up from 131. The separate 16-problem sample verified 12, up from 11 with the addition of MARATOS. On the broad suite, setting `constraint_probe_limit=0` lost BT12 and GIGOMEZ2 compared with the default. All five ACOP gains used Lagrangian BFGS without probes. [Traffic-light matrix](../CUTEST_PROGRESS_160.md#problem-outcomes) · [Per-case audit](results/current_160.tsv)

| CUTEst calls across the 80 constrained problems | Previous exact-objective profile | With recovery |
| --- | ---: | ---: |
| Objective | 495,020 | 311,531 |
| Constraint Jacobian (rounded) | 332,438 | 237,915 |

These totals include unsuccessful attempts. Individual models can cost more. CRESC4 still failed and its Jacobian calls rose from 3,004 to 14,192. The probe cap bounds only the extra curvature estimates. Ordinary SQP and line searches also evaluate the model. The separate sample used a 20,000 decoded-element/group evaluation limit per problem.

## Track Progress

The checked-in 89-problem progress ledger is `../CUTEST_PROGRESS.md`. Do not
edit it by hand; regenerate it with the wrapper so ASCEND, `liba4sqp.so`, the
CUTEst package hooks, and the generated CUTEst problem/package objects are all
fresh:

```sh
solvers/a4sqp/cutest/update_cutest_progress.py \
  --problem-set solvers/a4sqp/cutest/problem_sets/broad_stratified_89.tsv \
  --out solvers/a4sqp/CUTEST_PROGRESS.md
```

By default this runs `scons -j6`, forces CUTEst `runcutest -r` rebuilds, runs the
three standard A4SQP profiles (`BFGS`, `EXACT_OBJ`, `EXACT_LAGRANGIAN`) with
`scaleopt=AUTO`, `--acceptable-iter 5`, `--restoration`, six parallel workers,
and then calls `generate_cutest_progress.py`.

The 160-case overview keeps the per-problem traffic lights and category
totals for the current solver comparisons. It compares A4SQP and IPOPT
by Hessian availability and shows which problems pass in one mode only.
The lights use classified outcomes. A4SQP's verified counts also require
the independent original-unit endpoint audit. The companion matrix keeps
all recorded profile columns, including superseded solver revisions.
[160-case overview](../CUTEST_PROGRESS_160.md) · [Full matrix](../CUTEST_PROFILE_MATRIX_160.md)

For an exploratory run of the 160-case superset, generate a scratch matrix:

```sh
solvers/a4sqp/cutest/update_cutest_progress.py \
  --problem-set solvers/a4sqp/cutest/problem_sets/broad_stratified_160.tsv \
  --out /tmp/CUTEST_PROFILE_MATRIX_160.md
```

For a published refresh, give `generate_cutest_progress.py` the retained
and new profile TSVs and write `../CUTEST_PROFILE_MATRIX_160.md`.
Run `python3 solvers/a4sqp/cutest/refresh_cutest_160_tables.py` from the
repository root to refresh the category table, traffic lights and legend
from that matrix. Its `PROFILES` mapping selects the overview columns.
Update the narrative by comparing the audited sets by problem name. The local archive
`~/Download/ascend-acop/profile-overlap.tar.gz` contains the inputs for the
19-profile matrix, the objective-Hessian run and the audit tables.
From an extracted copy, run `bash profile-overlap/matrix.sh /path/to/ascend`
to regenerate the matrix, or `python3 profile-overlap/overlap.py` to list
the problems unique to each side of the comparisons. The QO retry and multiplier-refit runs are in
`~/Download/ascend-acop/qo-retry-study.tar.gz`. The subsequent
`~/Download/ascend-acop/cantilvr-study.tar.gz` contains the historical matrix
inputs through the row-retry profiles, endpoint audits and replay commands.
To regenerate the full matrix, use the generator arguments from
`cantilvr-study/matrix.sh` and append
both `--input solvers/a4sqp/cutest/results/exact_lagrangian_lsq_auto_160.tsv`
and `--input solvers/a4sqp/cutest/results/current_160.tsv` to the generator
command. The latter contains the three current A4SQP profiles. Retain the current benchmark notes for the AUTO
replay. Then run `refresh_cutest_160_tables.py` to project the current profiles
into the overview. The AUTO input contains all 160 outcomes and their
independent verification flags.
[CANTILVR study](../CUTEST_CANTILVR.md)

To include previously generated IPOPT or CONOPT TSVs without rerunning them,
pass `--input-tsv path/to/results.tsv` one or more times. To rerun IPOPT
profiles as well, add `--include-ipopt`; to rerun CONOPT, add
`--include-conopt`.

The progress report intentionally excludes volatile metrics such as iteration
counts, solve times, objective values, and log paths. It records the benchmark
contract, profile summary, and compact per-problem light+number status codes so
`git diff` shows solver progress rather than run-to-run noise.

CONOPT reports `projected_gradient_inf` only for unconstrained and bound-only
problems, where the CUTEst objective gradient can be projected against variable
bounds directly. For constrained problems the driver records CONOPT marginal
norms as diagnostics, but does not treat them as a common KKT residual until the
CONOPT row/column marginal sign convention is validated against CUTEst.


## Testing the least-squares adapters

The paired regression uses a driver linked for EXP2B and the native model
in `models/test/a4sqp/lsq_basic.a4c`. It checks default eligibility, infinity
thresholds, enabled and disabled scaling, convergence at the iteration
limit and SQP handoff. It also checks how the driver handles invalid modes.
Run from the checkout after building
`ascpy` and both A4SQP libraries. Each executable below needs its own
matching decoded data directory containing `OUTSDIF.d`.

```sh
driver=solvers/a4sqp/cutest
export LD_LIBRARY_PATH="$PWD:$PWD/solvers/a4sqp:${LD_LIBRARY_PATH:-}"
export ASCENDLIBRARY="$PWD/models"
export ASCENDSOLVERS="$PWD/solvers/a4sqp:$PWD/solvers/qrslv"
PYTHONPATH="$PWD/ascxx:$PWD/pygtk" python3 "$driver/tests/test_lsq_adapters.py" /path/to/bin/EXP2B /path/to/EXP2B
python3 "$driver/tests/test_lsq_tolerances.py" /path/to/bin/GAUSS1LS /path/to/GAUSS1LS
python3 "$driver/tests/test_constrained_recovery.py" /path/to/bin/ANTWERP /path/to/ANTWERP
```

### Discovery failure handling

The standalone regression injects allocation failures into the probe and checks
budget rejection, signed-residual validation and recovery on the next call.
Run it from the checkout with the CUTEst headers used to build the driver.

```sh
driver=solvers/a4sqp/cutest
cc -O2 -I. -I"$CUTEST/include" -Dcalloc=test_calloc -c \
  "$driver/a4sqp_cutest_discover.c" -o /tmp/a4sqp-discover-test.o
cc -O2 -I. -I"$CUTEST/include" "$driver/tests/test_discover.c" \
  /tmp/a4sqp-discover-test.o -lm -o /tmp/a4sqp-test-discover
/tmp/a4sqp-test-discover
```

The DIAMON2DLS regression checks a low-memory handoff, iteration limits on
both sides of the handoff and repeated dense Hessian evaluations following
discovery. It requires LAPACK.

```sh
python3 "$driver/tests/test_discovery_workspace.py" /path/to/a4sqp /path/to/DIAMON2DLS
```
