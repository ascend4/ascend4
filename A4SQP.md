# A4SQP Architecture Notes

## Overview

A4SQP is intended to be a portable sparse SQP-based nonlinear programming
solver, aiming for robust performance across a wide selection of benchmark test
problems while remaining usable as ASCEND's native optimization solver. The
current implementation is still a prototype, but the architectural direction is
to keep the numerical solver core independent of ASCEND and reusable from
callback-driven frontends such as CUTEst/SIFDecode.

## Current Feature Summary

Implemented core capabilities include:

- sparse constrained NLP setup through an IPOPT-like C callback API;
- ASCEND and CUTEst/SIFDecode adapters using the same C API path;
- HiGHS-backed elastic QP subproblem solves;
- damped BFGS Hessian approximation on scaled primal variables;
- optional exact objective and exact Lagrangian Hessian callbacks, with
  core-owned lower-triangle packing and PSD regularization;
- merit line search, trust-radius QP retries, and experimental filter-lite
  acceptance;
- optional feasibility restoration with core-owned phase/status counters;
- a shared least-squares pre-solve for recognised ASCEND expressions and
  CUTEst objective groups, including fits with variable bounds
- KKT, bound-stationarity, restoration, and solve-statistics reporting;
- CUTEst benchmarking support against IPOPT, including JSONL outcome
  classification;
- ASCEND progress/status reporting through `liba4sqp_ascend.so`.

Current important gaps are:

- benchmark robustness is still limited; A4SQP is useful for triage and
  development comparison, but not yet a production-grade IPOPT replacement;
- ASCEND scaling needs review now that the ASCEND adapter routes through the
  public C API path;
- fixed-variable removal is not yet implemented as a full presolve/postsolve
  reduction;
- active-bound identification, restoration handoff, and terminal stationarity
  still need core work on BT13-like cases;
- `OpenA4SqpOutputFile` exists for IPOPT API compatibility but is not yet a
  useful reporting sink.

## CUTEst Regression Notes

The current confirmed rebuilt result for the broad 89-problem CUTEst tracking
set is 66/89 genuine A4SQP exact-Lagrangian passes, plus one suspect
high-KKT LSQ exit not counted as a pass, using the experimental LSQ handoff
profile (`--try-lsq LM --lsq-fallback-start improved --lsq-max-iter 1000`).
This was measured on 2026-05-16 with regenerated CUTEst problem/package
objects after the core option metadata cleanup, explicit-scaling precedence
fix, and LSQ tiny-residual termination.

Important correction: `99928f2b` and nearby commits carried reports claiming
69/89, 70/89, or 71/89, but those counts have not reproduced under clean
`--rebuild` CUTEst runs. Treat those older markdown counts as suspect until
proven otherwise with complete rebuilt TSV output.

Recent failed experiment:

- An apparent improvement to ACOPP14, BATCH, CANTILVR, and related cases was
  seen while changing restoration behaviour and exact-Lagrangian Hessian
  multiplier handling.
- A full rebuilt CUTEst rerun did not reproduce the apparent win. The rebuilt
  result fell to 65/89 genuine A4SQP exact-Lagrangian passes, with ACOPP14,
  BATCH, CANTILVR, BT13, and several related cases still failing.
- Restoring the source to the `99928f2b` 69/89 checkpoint and rerunning the
  full matrix with clean rebuilt CUTEst objects gave 66/89, not 69/89. The
  three old report passes not reproduced were BROWNDEN, BT13, and BT5.
- A focused clean rebuild of `11920c19` reproduced BT5 passing, but BROWNDEN
  still failed and BT13 timed out. That older state also lost BT1, BT7, and
  BT12, so its useful behaviour is a real trade-off rather than a net recovery.
- A narrow immediate-restoration-trigger fix is retained for the ASCEND CUnit
  `a4sqp_bt13_restoration_trigger_zero` test. CUTEst uses the normal default
  restoration trigger, so this does not explain the 66/89 versus 69/89
  discrepancy; a focused rebuilt CUTEst check of BROWNDEN, BT13, and BT5
  remained failing with that fix applied.
- The most damaging change was feeding the exact-Lagrangian Hessian callback
  from recovered stationarity multipliers, with fallback to unsigned scaled
  row duals. The rebuilt signed-row-dual baseline uses the signed HiGHS row-dual
  convention expected by the CUTEst/IPOPT-style Hessian callback path.
- Changing restoration trigger semantics also affected the result set and
  should not be reintroduced as default behaviour without a full rebuilt
  matrix run.
- The apparent ACOPP14/BATCH/CANTILVR gains remain a useful lead, but should
  be reintroduced only behind explicit core solver options and validated with
  `CUTEST_REBUILD=1` or the default rebuilt CUTEst runner path.

Focused follow-up on BROWNDEN and ACOPP14, 2026-05-16:

- BROWNDEN is a confirmed least-squares handoff case. The ASCEND-translated
  model passed because a non-converged LSQ pre-solve left its improved iterate
  in place before SQP fallback. The CUTEst adapter had been restoring the
  original point and therefore lost that benefit.
- The CUTEst runner now exposes `--lsq-fallback-start original|improved` and
  `--lsq-max-iter N` so this behaviour is explicit and reproducible. Earlier
  rebuilt tests showed a strict `BROWNDEN` solve with this handoff, but the
  latest A4SQP-only rebuilt matrix no longer reproduces it after the option
  metadata/scaling cleanup. Treat `BROWNDEN` as unresolved until this trade-off
  is isolated again.
- ACOPP14 remains unsolved. BFGS or recovered exact-Lagrangian multipliers avoid
  driver timeouts and produce deterministic max-iteration failures. Disabling
  active-bound restoration improves the 800-iteration BFGS result from
  `kkt_error ~= 937` to `kkt_error ~= 0.287` with acceptable feasibility, but
  longer 3000-iteration runs stall at the same stationarity level. Immediate
  restoration entry can reduce KKT to about `0.093` at 800 iterations but leaves
  feasibility outside the current threshold and worsens on longer runs.
- These ACOPP14 results suggest the remaining issue is not stale runner state
  or parameter plumbing. It is a core stationarity/active-bound/multiplier
  quality problem near a feasible point.

ACOPP14 follow-up, 2026-05-16:

- CUTEst JSON/TSV reporting now includes final bound activity and bound/free
  stationarity diagnostics (`bound_lower_active`, `bound_upper_active`,
  `bound_stationarity_inf`, `bound_worst_index`,
  `bound_worst_lagrangian_gradient`). This showed the late ACOPP14 residual is
  dominated by stationarity in the reduced space, not by infeasibility.
- Active-bound restoration is now skipped at already-feasible KKT-convergence
  points. On ACOPP14 this avoids the earlier costly rejected probes and gives
  the same deterministic feasible stall (`kkt_error ~= 0.287`) as explicitly
  disabling active-bound restoration.
- The stationarity correction now uses the same recovered stationarity
  multipliers as KKT reporting, rather than raw QP row duals. This did not
  solve ACOPP14, but it removes an inconsistency in the core polish step.
- Two opt-in experiments were added but left disabled by default:
  `active_bound_release` and `reduced_gradient_polish`. The reduced-gradient
  polish moved ACOPP14 closer to IPOPT's objective and reduced KKT from about
  `0.287` to `0.208`, but then stalled even at 3000 iterations and was too
  expensive to enable by default.
- The ASCEND-translated dimensional ACOPP14 model exposed a scale-consistency
  issue in the C API solve driver: terminal stationarity-polish triggers were
  comparing physical step norms against scaled-model tolerances. The driver now
  retains both the physical step norm for reporting and the scaled step infinity
  norm for internal stationarity/polish gating. This does not solve ACOPP14; it
  only makes opt-in polish logic behave consistently for dimensional models.
- A bounded `./a4 run ... --progress` sweep on the dimensional ACOPP14 model
  still converges to a feasible high-objective/high-stationarity branch with
  BFGS and `ROW_2NORM` scaling. Exact-Hessian ASCEND variants did not reach the
  first progress callback within short timeouts, so exact Hessians are not yet a
  practical route for this model through the ASCEND adapter.
- Enabling `reduced_gradient_polish` and `active_bound_release` after the
  scaled-step fix reduced the late KKT residual only slowly and left the solve on
  the same high-objective branch. These options should remain opt-in until they
  show a reproducible CUTEst matrix improvement.
- `reduced_gradient_polish_mode=FALLBACK` is an opt-in stressed-solve
  globalization probe. It is deliberately not the same as `ON`, which probes
  after every accepted small feasible step. In `FALLBACK` mode the core probes
  only after the solve has already accumulated line-search or QP failures, or at
  terminal failure handling, and caps probes at 32 per solve. The underlying
  probe still requires restoration and KKT convergence to be enabled, an
  objective and constraints to exist, the current point to be feasible to
  `acceptable_tol`, the KKT residual to remain above `acceptable_tol`, and the
  last scaled step to be small
  (`last_scaled_step_inf <= max(sqrt(acceptable_tol), 10*step_tol)`). It forms a
  reduced-gradient direction by projecting the Lagrangian gradient against
  active bounds and active/equality constraint normals, takes a bounded
  objective-improving step, and then runs a short nonlinear restoration. The
  step is accepted only if feasibility is not worsened beyond the previous
  violation/`acceptable_tol` envelope and KKT improves by at least
  `max(feas_tol, 1e-12)`. CUTEst JSON/TSV reporting records the configured mode,
  attempted fallback count, and accepted fallback count.

CUTEst scaling follow-up, 2026-05-16:

- After the core option metadata cleanup, the default rebuilt matrix with
  `scaleopt=ROW_2NORM` gives 66/89 genuine exact-Lagrangian passes plus one
  suspect high-KKT LSQ exit.
- A full rebuilt `scaleopt=NONE` experiment recovered exact-Lagrangian passes
  for BT4, DEGENLPA, BATCH, BT5, and CANTILVR, but lost BT1, BT12, EXPFITA,
  and other cases. The net exact-Lagrangian count fell to 65/89, so
  `ROW_2NORM` remains the tracked default for now.
- Less aggressive row scaling was tested by capping row norms at 2, 5, 10, and
  100 instead of 1. The best simple profile was `ROW_2NORM_T5`: it raised the
  exact-Lagrangian matrix to 69/89, gaining BROWNDEN, BT4, BT5, and DEGENLPA,
  but losing BT1.
- The C API now has `scaleopt=AUTO` for internally scaled solves. It tries
  `ROW_2NORM_T5` first and, if that solve exits unsuccessfully, retries from
  the original point with strict `ROW_2NORM`. On the 89-problem CUTEst matrix
  this gives 55/89 BFGS, 62/89 exact-objective, and 70/89 exact-Lagrangian
  genuine passes. This restart is currently only meaningful when the C API owns
  scaling; ASCEND still supplies explicit adapter-built scales.
- This is a real solver sensitivity, not just an adapter issue. Scaling should
  remain a controlled profile dimension when investigating specific failures.

Potential future switches for controlled experiments:

- exact-Lagrangian multiplier source: signed QP row duals versus recovered NLP
  stationarity multipliers;
- active-bound or bound-target restoration probe enabled/disabled;
- restoration trigger policy: immediate, stall-count gated, or infeasibility
  magnitude gated.
- LSQ-to-SQP handoff policy: restore original point versus continue from the
  best LSQ iterate when the LSQ pre-solve improves the point but does not meet
  its own convergence test.

### AC optimal power flow on 14 and 30 buses

All four SLSQP passes in the 160-problem ledger reproduced using the default SIF
starts. The polar and rectangular formulations reached dispatch costs within
0.00004 of each other on the same network. There are two separate reasons for
the gap to A4SQP. The drivers accept different stopping conditions, and the
solvers take different steps.

The following endpoints were evaluated with the **same** unscaled CUTEst
objective, bounds and derivatives. For stationarity, minimise
`||grad f + J_active^T lambda||_inf` over unrestricted equality multipliers
and sign-correct multipliers for row and variable bounds within 1e-6 of
activity. This diagnostic depends on the active-set tolerance. It measures
first-order accuracy, and gives no global optimality certificate.

| Problem | SLSQP cost | Max violation | Stationarity | Objective evals | A4SQP BFGS cost | Max violation | Stationarity |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| ACOPP14 | 8081.526322 | 1.60e-10 | 2.30e-6 | 38 | 8081.497802 | 2.40e-6 | 0.288 |
| ACOPP30 | 576.892426 | 2.22e-9 | 6.08e-4 | 46 | 576.892699 | 9.35e-7 | 0.109 |
| ACOPR14 | 8081.526283 | 8.45e-9 | 1.25e-3 | 50 | 8081.518036 | 1.85e-6 | 0.332 |
| ACOPR30 | 576.892427 | 3.04e-10 | 6.40e-4 | 45 | 576.893231 | 3.19e-13 | 0.0645 |

The BFGS endpoints use the tracking options with a 2000-iteration limit on
**each HiGHS QP** and enough wall time to finish. All four exhausted the
200-major-iteration budget on the final attempt. The ledger used an unlimited
inner QP and a 30-second timeout for the whole driver invocation. The original
ledger records 11 timeouts across the 12 A4SQP profiles, plus a BFGS
stationarity failure on ACOPR14. Timing is machine dependent. With prebuilt
drivers on this host, unlimited BFGS also finished ACOPP30.

**Stopping tests.** All four NLopt runs returned `FTOL_REACHED`. For a
constrained problem, the SLSQP runner calls this strict success if max
violation is at most 1e-6. It checks projected objective gradients only on
bound-only or unconstrained problems. A4SQP tests its KKT residual with
strict and acceptable thresholds of 1e-7 and 1e-5. Three SLSQP endpoints
exceed 1e-5 on the independent stationarity diagnostic. All four still have
smaller stationarity errors than BFGS. The slightly lower BFGS costs on the
14-bus cases accompany larger power-balance errors. [SLSQP classification](solvers/slsqp/cutest/run_slsqp_cutest.py)

**What happens inside the timeouts.** A4SQP builds a HiGHS subproblem with
two elastic variables per constraint. For ACOPR30 this gives 416 columns
from 72 primal variables and 172 rows. Tracing entry and return from
`Highs_run` put the BFGS timeout inside the third such call on ACOPP14 and
the 212th on ACOPR30. Once a QP returns, A4SQP can retry with a different
step. Its AUTO scaling can also restart from the initial point, and an
exact-Hessian profile can subsequently restart with BFGS. Final iteration
statistics cover the final attempt. CUTEst callback counts span the solve.
[QP construction and HiGHS options](solvers/a4sqp/a4sqp_qp_highs.c) ·
[Retry and restart logic](solvers/a4sqp/a4sqp_c.c)

**ACOPR30 is recoverable.** The existing `qp_iteration_limit` option had
only set the HiGHS simplex and IPM limits. Forwarding it to the active-set
QP solver let exact-Lagrangian A4SQP reach acceptable success with limits of
2000 and 5000. Both runs reported 13 major iterations, 15 QP solves, two QP
failures, objective 576.892423, unscaled violation 3.67e-8 and independently
fitted stationarity 1.08e-6. A limit of 500 led to 200 iterations and a poor
dispatch. A separate 0.25-second per-QP cap recovered the same solution
before the iteration-limit change. For the other three problems this time cap
let the exact-Lagrangian profile finish at the BFGS endpoint after restarts.
The option default is zero. To repeat the ACOPR30 test with a configured
CUTEst tree, use the following command. The standalone build used CUTEst
2.7.1, SIFDecode 3.1.1, HiGHS 1.15.1 and Ubuntu NLopt 2.7.1.

```sh
python3 solvers/a4sqp/cutest/run_a4sqp_cutest.py --solver a4sqp --rebuild \
  --a4sqp-hessian EXACT_LAGRANGIAN --a4sqp-qp-iteration-limit 2000 \
  --acceptable-iter 5 --restoration --reduced-gradient-polish-mode FALLBACK \
  --timeout-sec 120 --out /tmp/acopr30.jsonl --log-dir /tmp/acopr30-logs ACOPR30
```

**Why BFGS stalls near feasibility.** The objective depends only on real
generation. All curvature in voltage and angle directions comes from the
nonlinear constraints. A4SQP's default BFGS mode uses differences of scaled
*objective* gradients. Kraft's SLSQP takes differences of *Lagrangian*
gradients at common subproblem multipliers. SLSQP also solves the linearised
constraints through a dense constrained least-squares subproblem. These are
material algorithmic differences even when both solvers select BFGS.
[A4SQP update](solvers/a4sqp/a4sqp_c.c) ·
[NLopt 2.7.1 SLSQP implementation](https://github.com/stevengj/nlopt/blob/v2.7.1/src/algs/slsqp/slsqp.c#L2071-L2077)

A diagnostic build included the constraint-gradient differences in A4SQP's
BFGS update, using the same QP row duals on both sides of the update.
With the 0.25-second QP cap on both builds, independent stationarity changed
from 0.288 to 0.115 (P14), 0.109 to 0.00758 (P30), 0.332 to 0.0798 (R14)
and 0.0645 to 0.0384 (R30). All four still reached the major iteration limit.
This supports constraint curvature as a contributor. The secant experiment
was confined to the diagnostic build.

There is also a difference in which limits are binding. On P30 the SLSQP
point has bus 29 at its voltage ceiling, line 10 at its sending limit and
line 35 at its receiving limit. BFGS misses the last of these at the 1e-6
activity threshold. On both 14-bus cases the solvers identify the same five
bounds, yet BFGS still has a substantial residual. ACOPR30 BFGS is feasible
to 3.2e-13 and still has a stationarity error of 0.0645.
For P30 and R14, CUTEst counted 20,340 and 27,918 constraint-Jacobian
evaluations in the capped BFGS runs versus 68 each for SLSQP. Feasibility,
agreement on active limits, and recomputing multipliers each leave part of
the observed gap unexplained.

**Native models.** ACOPP14 and ACOPP30 now share one polar model. The bus,
generator and line-endpoint tables specify the topology, starts, limits,
admittance terms and costs. The common model assembles nodal balances and
applies the thermal equation at each end of every branch. It preserves the
SIF's separately rounded coefficients, free phase reference and original
variable and constraint counts. ACOPP14 keeps its dimensional variables and
scalar variable aliases. Its former scalar relation names such as `RP1` and
`FN1` correspond to `RP[1]` and `thermal[1]['from']`. ACOPP30 uses per-unit
variables. [Common model](models/test/a4sqp/acop_polar.a4l) ·
[14-bus data](models/test/a4sqp/acopp14.a4c) · [30-bus data](models/test/a4sqp/acopp30.a4c)

The old ACOPP14 translation used the diagonal entries in the SIF
`QUADRATIC` section as polynomial coefficients. SIFDecode evaluates a
diagonal term as half that entry times the variable squared. The corrected
14-bus start cost is 8172.002165968. This discrepancy affected earlier
*native* experiments. The direct CUTEst runs always used the decoded cost.

Both ports matched all CUTEst starts and finite bounds. The native objective
and every constraint residual agreed within 2e-12 at the start, the SLSQP
endpoint and a perturbed point for each case. Native ACOPP30 solves and passes
its self-test with SLSQP using ordinary expression evaluation. The default
`safeeval` path in the ASCEND adapter stopped with a violation of about 0.035
in this build. The direct CUTEst driver uses CUTEst's own evaluations throughout.

## Current Direction

A4SQP is now structured as one portable SQP solver library with thin adapters.
The current design goal is not two solvers and not one ASCEND-specific solver
plus a separate CUTEst solver. The intended runtime shape is:

```text
ASCEND model
    -> liba4sqp_ascend.so adapter
        -> IPOPT-like A4SQP C API
            -> liba4sqp.so core solver
                -> HiGHS QP backend

SIFDecode / CUTEst problem
    -> CUTEst adapter
        -> IPOPT-like A4SQP C API
            -> liba4sqp.so core solver
                -> HiGHS QP backend
```

`liba4sqp.so` owns solver policy and numerical step computation. Adapter code
owns frontend data translation, evaluation callbacks, status mapping, and
frontend-specific diagnostics.

The public C API is intentionally close to IPOPT's C API so CUTEst and other
external NLP drivers can be wired with minimal solver-specific bridge code.

## Library Split

### `liba4sqp.so`

`liba4sqp.so` is the portable solver library. It must not include ASCEND
headers, call `libascend.so`, or access `slv_system_t`, `struct var_variable`,
or `struct rel_relation`.

The build currently links this library to HiGHS and not ASCEND. Its primary
source files are:

- `solvers/a4sqp/a4sqp_c.c`: public IPOPT-like C API and current solve driver.
- `solvers/a4sqp/a4sqp_core.c`: shared SQP step, merit, line-search,
  convergence, KKT, restoration, multiplier, and bound-activity logic.
- `solvers/a4sqp/a4sqp_core_view.h`: solver-neutral borrowed numeric view.
- `solvers/a4sqp/a4sqp_hessian.c`: dense Hessian lifecycle, BFGS update,
  relation Hessian packing helpers, matrix products, and PSD regularization.
- `solvers/a4sqp/a4sqp_lsq.c`: core Gauss-Newton/Levenberg-Marquardt
  least-squares solve loop driven by residual/Jacobian callbacks.
- `solvers/a4sqp/a4sqp_qp_highs.c`: QP assembly and HiGHS solve glue.
- `solvers/a4sqp/a4sqp_scale.c`: scaling helpers.
- `solvers/a4sqp/a4sqp_trust.c`: trust-radius policy.
- `solvers/a4sqp/a4sqp_view.c`: numeric view lifecycle.
- `solvers/a4sqp/a4sqp_types.h`: core numeric types and allocator macros.

The stable external boundary is `solvers/a4sqp/a4sqp_c.h`. Some additional
core and Hessian helper symbols are exported today because the ASCEND adapter
uses them for exact-Hessian packing and diagnostics. Treat those as internal
adapter support, not as a stable third-party ABI.

Core-owned decisions include merit acceptance, line search, QP construction,
QP retry policy, trust-radius updates, restoration entry/exit, convergence
tests, multiplier estimation, BFGS updates, exact-Hessian packing, and Hessian
PSD regularization.

### `liba4sqp_ascend.so`

`liba4sqp_ascend.so` is the ASCEND solver plugin. It links to `liba4sqp.so` and
`libascend.so`. It must not link directly to HiGHS. The built adapter currently
exports only the ASCEND registration symbol, `a4sqp_register`.

ASCEND adapter code lives in:

- `solvers/a4sqp/asc_a4sqp.c`: ASCEND solver lifecycle, C API callback
  implementation, option transfer, solve/status mapping, and exact Hessian
  callback bridge.
- `solvers/a4sqp/asc_a4sqp_adapter.c`: ASCEND adapter entry points.
- `solvers/a4sqp/asc_a4sqp_decomp.c` selects PRE, OPT and POST and runs QRSlv on the equation subsystems.
- `solvers/a4sqp/asc_a4sqp_diag.c`: ASCEND progress callback bridge.
- `solvers/a4sqp/asc_a4sqp_params.c`: ASCEND solver parameter definitions.
- `solvers/a4sqp/asc_a4sqp_report.c`: ASCEND-facing progress/view/iteration
  reporting.
- `solvers/a4sqp/asc_a4sqp_view.c`: construction of an ASCEND-backed numeric
  view from `slv_system_t`.

The ASCEND adapter is allowed to:

- sort and read ASCEND solver variable and relation lists;
- maintain the ASCEND-side trial vector mapping;
- push a trial A4SQP `x` vector into ASCEND variables for evaluation;
- evaluate objective values, relation residuals, gradients, Jacobians, and
  relation Hessians using ASCEND machinery;
- optionally analyse an ASCEND objective expression for least-squares form and
  pass residual/Jacobian callback evaluations to the core LSQ solve path;
- translate ASCEND options into C API options;
- translate A4SQP statuses into `slv_status_t`;
- render diagnostics with ASCEND variable/relation names and source indices.

The ASCEND adapter should not implement solver policy. In particular,
restoration, filtering, trust-region handling, QP retry policy, convergence
logic, elastic penalty updates, BFGS mechanics, and Hessian PSD repair belong
inside `liba4sqp.so`.

## Callback Boundary

The only frontend-facing solve callbacks should be the IPOPT-like C API
callbacks:

- objective value;
- objective gradient;
- constraint residual vector;
- sparse Jacobian structure and values;
- sparse lower-triangle Hessian of the Lagrangian;
- optional intermediate/progress callback.

ASCEND currently implements these callbacks in `asc_a4sqp.c`. CUTEst implements
the same callback shape in `solvers/a4sqp/cutest/a4sqp_main.c`.

Exact ASCEND Hessian data acquisition remains adapter-side because it requires
`relman` and ASCEND relation handles. The adapter emits objective/relation
second-derivative entries; `liba4sqp.so` owns lower-triangle packing, multiplier
weighting, and PSD regularization.

No restoration, filter, trust-region, or convergence decisions should be made
by the adapters. If a future change requires putting that policy back into
`liba4sqp_ascend.so` or the CUTEst driver, stop and discuss first.

## Numeric View

`A4SqpView` is a core-owned numeric container with optional opaque frontend
handles. Its public core header does not expose ASCEND types.

The portable numeric fields include:

- variable and relation counts;
- objective value and gradient;
- variable values, bounds, fixed flags, nominals, scales, and scaled values;
- relation residuals, bounds, nominals, scales, and scaled values;
- relation kind;
- sparse Jacobian row starts, column indices, and values;
- diagnostic counters for calculation and derivative failures.

The ASCEND adapter stores opaque handles in optional fields so diagnostics and
exact-Hessian evaluation can map back to ASCEND objects. Core code must treat
those handles as opaque.

Current important limitation: `A4SqpView` records fixed variables, but A4SQP
does not yet have a full optimization presolve/postsolve reducer that removes
fixed variables from the NLP and maps the solution back afterward. That remains
a separate cleanup item.

## ASCEND Expression Evaluation Note

ASCEND token relations currently carry both postfix token arrays and infix tree
roots. The postfix arrays are the preferred execution representation for
whole-relation residual and derivative evaluation. The infix tree roots are a
structural view into the same token storage, useful for expression analysis,
printing, simplification, inversion/search logic, and the current
least-squares residual extraction work.

The current ASCEND least-squares analyser uses infix residual subtrees because
they are convenient stable references to extracted residual expressions. A
future cleanup should push value and derivative evaluation down to a single
expression-level subsystem that can evaluate either whole postfix expressions
or partial postfix subexpressions from the same routines. In that design, LSQ
recognition could tag residuals by postfix side/root token, and residual values,
gradients, and higher derivatives would all come from shared expression
evaluation code rather than LSQ-specific recursive evaluators.

## Solver Algorithm Snapshot

A4SQP currently implements an elastic line-search SQP method:

```text
minimize    grad f(x_k)^T p + 1/2 p^T B_k p + rho * sum(elastic_slacks)

subject to  r_L - e_L <= r(x_k) + J_r(x_k) p <= r_U + e_U
            x_L <= x_k + p <= x_U
            ||p||_inf <= trust_radius       (constrained problems)
            e_L, e_U >= 0
```

The general default is damped objective-gradient BFGS on scaled primal
variables. Native [complementarity models](#native-complementarity-models)
with a single-variable quadratic target start with `EXACT_OBJ`.
Select `OPTION hessian 'BFGS_LAGRANGIAN';` to include nonlinear
constraint curvature using first derivatives. This mode holds the signed QP
multipliers fixed in physical row units across each accepted regular step.
When the objective gradient is identical at both endpoints of the first
update, it keeps the identity scale and applies the Lagrangian BFGS update.
[160-case comparison](solvers/a4sqp/CUTEST_BFGS_INITIAL_SCALE.md)

The following modes can use an exact Hessian callback.

- `EXACT_OBJ` uses objective curvature.
- `EXACT_LAGRANGIAN` uses objective and constraint curvature.
- `AUTO` selects `EXACT_LAGRANGIAN` when available and BFGS otherwise.

For native ASCEND models, `OPTION hessian 'AUTO';` checks the objective and
the active, included constraints retained in OPT. A retained blackbox has
no second derivative support in ASCEND. A4SQP names the first such row in
an informational message and uses BFGS for that solve. An explicit
`EXACT_LAGRANGIAN` request fails with a diagnostic in this case.
`EXACT_OBJ` remains available with blackbox constraints when the objective
supports exact derivatives.

An exact Hessian can be zero, for example when minimising a calculated
heat duty. A4SQP accepts explicit zeros without differencing objective
gradients. Missing entries or a failed callback cause an evaluation
error. HiGHS requires a convex QP, so exact Hessians are regularized to
a positive-semidefinite step model before QP assembly. The option
`hess_fallback_ratio` controls when a large regularization triggers
BFGS. On small constrained problems, an `EXACT_OBJ` retry with automatic
scaling can still estimate constraint curvature by differencing
Jacobians. The option `constraint_probe_limit` caps those extra calls.
See the [callback contract](A4SQP_C_API.md) and the
[distillation column benchmark](solvers/a4sqp/benchmarks/README.md#native-distillation-columns).

Restoration, acceptable convergence, KKT convergence, multiplier recovery, and
bound-stationarity diagnostics are core policy. The adapters only pass options
and relay the resulting status/progress data.

The core reuses a successful stationarity fit and projected gradient for
repeated checks of one complete evaluation at the same activity tolerance.
Starting any new trial invalidates both, even if the trial fails. Updating
the multiplier workspace after a QP invalidates the fit. The QP row duals
remain separate. A relaxed projected-gradient test with a different
activity tolerance computes its own projection.

For the stationarity fit the core indexes the active Jacobian by column.
It stores each orthonormal vector sparsely while this saves space and
uses each column of the triangular factor immediately. The two passes
of modified Gram–Schmidt and the order of the arithmetic are unchanged.
The regularised least-squares fallback builds a dense normal matrix only
when needed, accumulating contributions from rows sharing a variable.

A4SQP tries LM by default on recognised least-squares objectives with
no general constraints or finite variable bounds. Set `try_lsq` to
`AUTO` to include bounded fits, `GAUSS` to request Gauss–Newton or `OFF`
to skip the pre-solve. To request reduced Newton on a native model, use

```ascend
OPTION try_lsq 'PROJECTED_NEWTON';
OPTION lsq_variable_projection 'ON';
```

At each trial the core refits a structurally identified jointly affine
block by weighted pivoted QR. At accepted points it requests the exact
objective Hessian in original variables, forms the Schur complement using
the same QR factors and computes the Newton step in the remaining
variables. It shifts indefinite curvature and backtracks on the refitted
objective. The convergence test uses the largest absolute component of the
full objective gradient in SQP coordinates. Projected Newton requires an unbounded
problem and a full-column-rank affine block. If the initial conditional
fit fails, the core tries ordinary LM before handing the problem to SQP. The dense objective
Hessian costs quadratic storage in the variable count. Trial evaluations
during backtracking require neither a new objective Hessian nor a full
residual Jacobian from the core. A frontend may evaluate derivatives to
construct the affine block itself.

With `try_lsq 'CONTINUATION'` and projection enabled, the core follows a
sequence of objectives `F(x) + mu * sum(x_i^2)`, where `F` is the original
weighted least-squares objective. The affine fit uses augmented pivoted QR.
The Schur complement uses singular values of the augmented affine matrix,
with a relative cutoff of `1e-13`. Each free coordinate uses
`x_j = u_j sinh(v_j)`, with `u_j = max(abs(x_j at start), 1e-8)`.
A trust region limits the scaled step. The schedule and coordinate map
depend on the numerical units of the original variables and objective.

The total trial budget is `lsq_max_iter`. Each stage takes at most 25
trials. The solver can finish at any stage when the original full gradient
meets the configured strict or enabled acceptable tolerance. Rejected
trials reuse the current eigensystem. If the budget expires, the core
returns the accepted point with the lowest original objective, including
the starting point among the candidates. This option requires LAPACK
at build time (`sudo apt-get install liblapack-dev` on Ubuntu).
[Native DIAMON2DLS and CUTEst results](solvers/a4sqp/CUTEST_DIAMON.md#continuation-in-the-shared-core)

## Public C API

The public C API is declared in:

```text
solvers/a4sqp/a4sqp_c.h
```

It follows IPOPT's C callback shape:

- problem creation with dimensions, bounds, Jacobian nonzeros, Hessian
  nonzeros, index style, and callback table;
- objective, objective-gradient, constraint, Jacobian, and Hessian callbacks;
- string, numeric, and integer option setters;
- solve function that updates `x` in place;
- optional output arrays for constraint values, objective value, constraint
  multipliers, and bound multipliers;
- solve statistics, including phase/restoration counters and KKT diagnostics.

The CUTEst driver reads environment variables. ASCEND reads parameters
from the current simulation. Both supply typed values to the shared
library for the least-squares pre-solve and the ordinary C API setters.

## CUTEst / SIFDecode Bridge

Both [ASCEND](solvers/a4sqp/asc_a4sqp.c) and the
[CUTEst driver](solvers/a4sqp/cutest/a4sqp_main.c) use the same
least-squares pre-solve and SQP loop in `liba4sqp.so`.

```text
ASCEND ─┐               ┌─ eligible fit → a4sqp_lsq_presolve → solution
        ├─ callbacks ───┤                         ↓ handoff
CUTEst ─┘               └─ other NLP ───→ CreateA4SqpProblem → A4SqpSolve
```

The adapters translate the [shared options](solvers/a4sqp/a4sqp_options.inc)
and supply the callbacks, bounds, starting point and derivative structure.
Changes to trial evaluation, curvature, QPs, stationarity and trust radius
reach both through the C library. ASCEND can use nominal values, inspect
expressions for complementarity and missing blackbox derivatives, and
partition the model with libascend and QRSlv. SIFDecode supplies CUTEst
with problem data. A CUTEst replay cannot test native PRE, POST or EXPAND.

### Comparing the two adapters

Match the starting point, objective and row signs, bounds, variable and
row scales, derivative availability, tolerances and iteration limits.
Use the native `on_load_test` method where available to avoid settings
from a model's `on_load`. Compare the original objective and feasibility
at the same point before comparing iteration counts. Count all attempts
when measuring work, including any least-squares pre-solve and retries.

* **Scaling.** With least squares disabled, the native
  [BROWNBS](models/test/a4sqp/brownbs.a4c) run uses variable scales of
  0.5. Setting `A4SQP_X_SCALE=0.5` reproduced its 200-iteration BFGS
  endpoint in CUTEst. With LM enabled, both found the solution in 15 steps.
* **Arithmetic.** With scaling and least squares off, six Boggs–Tolle
  models (BT2, BT4, BT5, BT8, BT10 and BT13) agreed on convergence and
  iteration count with BFGS, exact objective and exact Lagrangian Hessians.
  These runs enabled restoration and used 200 iterations per attempt,
  a strict tolerance of 10⁻⁷ and five acceptable iterations at 10⁻⁵.
  In [BT4](models/test/a4sqp/bt4.a4c) subtracting the right-hand sides
  before summing the terms reproduced all 200 CUTEst BFGS iterates.
  Subtracting them last changed the initial residual by about 2 × 10⁻¹⁵
  and eventually changed the restoration path. Both hit the iteration limit.
* **Input precision.** In [CERI651ALS](models/test/a4sqp/ceri651als.a4c)
  13 observations differ from the SIF source by up to 5 × 10⁻⁸. SIFDecode
  also rounds the coefficients for the background and measurements
  separately. At the same native fit, the derivative with respect to
  `ell` was about −3.5 × 10⁻⁶ using the native table and −1.8 × 10⁻³
  using the decoded coefficients. Both objectives rounded to 334.815206.

### Least-squares policy

Both adapters call [`a4sqp_lsq_presolve`](solvers/a4sqp/a4sqp_lsq.c)
before creating an SQP problem for a recognised fit with no general
constraints. ASCEND extracts residuals from expressions and CUTEst reads
objective groups. Both supply weights for ½ Σ wᵢ rᵢ² so the value,
gradient and Hessian match the original objective. For example, the native
term `3*(x-y)^2` gives the core a weight of six. Fixed ASCEND inputs
contribute to residual values and drop out of the Jacobian and affine
variable search.

The same [option reader](solvers/a4sqp/a4sqp_adapter.h) interface supplies
the least-squares and SQP settings. The core chooses the iteration budget,
checks the full objective gradient before accepting a fit and selects the point
for SQP if the fit stalls. `lsq_fallback_start='IMPROVED'` keeps the last
accepted point by default. Use `'ORIGINAL'` to restart SQP at the original
point. An evaluation failure in the initial fit restores the original
point. A failed AUTO continuation leaves the LM point available.

| Setting | ASCEND | CUTEst |
|---|---|---|
| Default `try_lsq` | `LM` | `LM` in the driver and Python runner. The 160-case study specifies `AUTO`. |
| Default `scaleopt` | `ROW_2NORM` | `ROW_2NORM` in the driver and `AUTO` in the Python runner. |
| Affine variables | `lsq_variable_projection` selects structural analysis. | `--lsq-affine-vars` supplies names. AUTO can also discover a block numerically. |
| Tolerances | `feas_tol` for stationarity and `step_tol` for steps | `A4SQP_FEAS_TOL` and `A4SQP_STEP_TOL` take precedence over `A4SQP_TOL` independently. |

For a variable with nominal `s`, SQP uses the coordinate `x/s`. The
stationarity test therefore uses `s * dF/dx`. Both adapters check the
original objective in these coordinates, including on the last allowed
step. With `scaleopt='NONE'`, both adapters use unit variable scales for
LSQ and SQP, even if `variable_scale_priority='START'` is set or CUTEst
receives an explicit nominal through `A4SQP_X_SCALE`.
Enabling `lsq_scaled_stationarity` adds a preliminary check using
Jacobian column norms. The same full gradient test still decides success.

The two stages interpret bounds using the same `nlp_lower_bound_inf`
and `nlp_upper_bound_inf` settings. For example, with an upper infinity
threshold of 10²⁵, an upper bound of 10¹⁹ prevents elimination of that
variable. The core checks all physical variables after reconstructing
the fit, before accepting the result or keeping it as an improved SQP
start. A bound violation restores the original start for SQP.

For a bounded fit, `AUTO` and `GAUSS` hold a variable at its bound while
steepest descent points outside the box. They solve for the remaining
variables and reconsider the active bounds after each accepted step.
Only feasible descent directions count towards stationarity. Damping
uses the predicted reduction for the step actually taken after clipping
and backtracking. Projection can eliminate only unbounded columns.
Projected Newton and continuation require the entire fit to be unbounded.

On the [bounded EXP2B example](models/test/a4sqp/lsq_basic.a4c), both
adapters reached (1, 10) in five steps with `AUTO` or `GAUSS` and
13 SQP steps with the default `LM` or `OFF`. Dense QR reuses the Jacobian
rows collected for the gradient and column norms. This reduced the native
`AUTO` fit from 110 row evaluations to 60, including the final stationarity
test. The [paired regression](solvers/a4sqp/cutest/tests/test_lsq_adapters.py)
also checks infinity thresholds, scaling and the SQP handoff after one LSQ step.

In the CUTEst JSON, `used_lsq` identifies the solver that returned the
endpoint. Check `lsq_iterations` for work done before a handoff. For
example, in the 160-case study BROWNDEN took 200 LM iterations, kept the
improved point and reached strict convergence in SQP. The two exact
profiles took nine SQP iterations each and Lagrangian BFGS took 35.

In the [160-case profiles](solvers/a4sqp/CUTEST_PROGRESS_160.md),
CERI651ALS, ENSOLS and GAUSS1LS returned a least-squares
gradient between 10⁻⁷ and 10⁻⁵ in all three profiles. These are acceptable
successes under the study's relaxed tolerance. BA-L1LS reaches strict
tolerance after one further step. See the
[runner settings](solvers/a4sqp/cutest/README.md#matching-native-ascend-settings)
for the options that enable continuation and constrained recovery.

## Testing Workflows

A4SQP currently has three distinct test paths. They are deliberately separate,
because they catch different classes of regressions:

1. Direct ASCEND model runs for focused debugging:

```text
./a4 run models/test/a4sqp/FILE.a4c --progress
```

Use this when investigating one translated problem, checking solver progress
messages, or comparing ASCEND-side behaviour with a CUTEst case. The
`--progress` output is the best way to inspect phase changes, KKT residuals,
bound activity, restoration counters, and line-search behaviour from the normal
user-facing runner.

2. ASCEND CUnit regression suite:

```text
./a4 cutest solver_a4sqp
```

This is ASCEND's CUnit harness; despite the name, it is unrelated to the
CUTEst benchmark corpus. Use this as the normal gate before broader profiling.
Do not use `./a4 cutest -t solver_a4sqp` as a pass/fail check: `-t` lists test
names only and does not run the suite.

3. CUTEst/SIFDecode benchmark matrix:

```text
solvers/a4sqp/cutest/run_a4sqp_cutest.py ...
solvers/a4sqp/cutest/generate_cutest_progress.py ...
```

This path exercises the external SIFDecode/CUTEst adapter and writes TSV/JSONL
results that are summarized into `solvers/a4sqp/CUTEST_PROGRESS.md`. Use it for
benchmark pass-rate tracking and IPOPT comparison. Full matrix results should
be generated from rebuilt CUTEst objects, preferably through the runner's
default rebuild mode, because stale `runcutest` package objects have produced
misleading historical pass counts.

## Current Test Status

The focused ASCEND CUnit suite is run through:

```text
./a4 cutest solver_a4sqp
```

Current local result after the core option metadata cleanup:

```text
33 selected tests: 30 passed, 3 skipped, 0 failed
```

The active suite includes registration, a HiGHS QP smoke test, C API smoke
tests, view/presolve checks, exact-Hessian checks, and model-run regressions
for translated ASCEND problems including `hs21`, `bqp1var`, `bt10`, `cb3`,
`bt2`, `brownbs`, `alsotame`, `bt4`, `bt8`, `avgasa`, `avgasb`, `dgospec`,
`brownden`, `lsnnodoc`, `degenlpb`, and `jannson3`.

The following model-run regressions remain in the suite but are explicitly
skipped because they previously passed but are not reliable enough for default
CUnit gating:

- `rosenmmx`
- `lubrifc`
- `cont6_qq`

Representative model-level checks should use the normal runner:

```text
./a4 run models/test/a4sqp/hs3.a4c
./a4 run models/test/a4sqp/hs11.a4c
```

Recent CUTEst profiling should be treated as a snapshot, not a permanent
baseline. On the fixed-size smooth NLP sample capped at `n <= 20`, `m <= 20`,
BFGS, 200 iterations, and KKT convergence enabled, the last recorded profile
had 4 strict successes and 11 clean successes when `--acceptable-iter 5` was
enabled. The main failure classes were near-solved maximum-iteration exits,
stationarity failures, line-search failures, infeasible/stalled exits, and one
QP failure.

## Current Open Items

- The ASCEND adapter now calls the public C API, which is the desired simpler
  boundary, but scaling parity still needs continued review. The C API now
  accepts `scaleopt=AUTO`, `NONE`, `ROW_2NORM`, capped `ROW_2NORM_T*`,
  floored `ROW_2NORM_F*`, and `RELNOM`. Core metadata and ASCEND still default
  to `ROW_2NORM`; the CUTEst runner defaults to `AUTO` for the tracking matrix.
  `ROW_2NORM` only scales down oversized rows; it does not amplify rows with
  small Jacobian norms, because that makes degenerate constraints singular near
  solutions such as BT13.
- Fixed-variable reduction is not yet a full presolve/postsolve layer.
- BT13 passes all three A4SQP profiles in the
  [160-case matrix](solvers/a4sqp/CUTEST_PROGRESS_160.md). The historical
  active-bound restoration probe described above was retired after its
  eligibility checks became mutually exclusive. Its option remains accepted
  for compatibility.
- `OpenA4SqpOutputFile` is present for IPOPT API shape but is not implemented
  as a useful output sink yet.

## Native ASCEND decomposition

Choose a decomposition mode in a model method with

```ascend
SOLVER A4SQP;
OPTION decomp 'CHECK';
OPTION progress_log TRUE;
SOLVE;
```

| `decomp` | What A4SQP does |
| --- | --- |
| `OFF` (default) | Optimise the full problem. |
| `PRE` | Solve the equations determined by fixed inputs once before optimisation. |
| `QUICK` | Apply PRE and defer unbounded downstream blocks. Keep finite bounds and inequalities in SQP. |
| `CHECK` | Apply PRE and defer downstream blocks even when bounded. Check their limits and associated inequalities after SQP. |
| `EXPAND` | Start with CHECK. If limits fail, add them and their dependencies to SQP and optimise again. |

For models using the earlier boolean option, replace `TRUE` with `'PRE'`
and `FALSE` with `'OFF'`. The progress log is optional. For the
[coupled example](models/test/a4sqp/decomp.a4c) the message
`decomp pre=3 pre_blocks=2 opt_vars=2 opt_rels=2 post=0 post_ineq=0` means QRSlv solved
three equations in two blocks, leaving two variables and two constraints
for SQP. The [blackbox example](models/test/a4sqp/decomp_blackbox.a4c)
leaves a single variable and an objective.

With decomposition enabled, libascend's `slvDOF_eligible` finds the variables
reachable from unassigned variables through the active equality assignment.
The remaining free variables and the equalities that determine them form
PRE. QRSlv gets an equation-only subsystem with private solver
lists and incidence, so it can partition and solve nonlinear blocks without
seeing the objective or reordering the parent lists. It shares the model
values and external function caches. The parent variables keep their
original fixed flags.

A4SQP checks that the PRE values are finite and inside their bounds and
that the absolute residual of every removed equation is at most `feas_tol`.
If QRSlv is unavailable, fails, or fails these checks, A4SQP restores the
starting values and tries the full problem. A user interrupt stops the
solve. Systems without a remaining degree of freedom use the full
problem. With multiple roots, the starting values
can affect which branch QRSlv selects. Use this option when the upstream
solution is unique or the chosen branch is appropriate.

`QUICK`, `CHECK` and `EXPAND` can find downstream blocks (POST) even when
PRE is empty. QRSlv solves POST after SQP converges. A failed POST solve
restores the deferred outputs and fails the overall solve. If a downstream
equation cannot be solved, use `PRE` or `OFF`.

`CHECK` reports violated limits and fails the solve. `EXPAND` collects
all violations at that point and moves the necessary blocks into OPT.
Each retry keeps the previous OPT variables and equations, even if a
bound later becomes slack. PRE runs once. A fresh presolve starts over.
When a known limit is likely to bind, `QUICK` can avoid the cost of a retry.
See [decomposition details](solvers/a4sqp/DECOMPOSITION.md) for how
design variables are selected and a worked example.

The reduced view omits PRE and POST rows and columns from trial points
and derivative matrices. It bypasses the native least-squares shortcut,
which uses the full variable list. The standalone C and CUTEst/SIFDecode
solve paths have no ASCEND decomposition step.

## Native complementarity models

At solver selection ASCEND checks for an active, included equality of
the form `u*v = 0` or `0 = u*v` with two distinct free variables whose
lower bounds are zero. For an optimisation with such a row it enables
second-order corrections with up to eight sweeps. If the objective is
a sum of squares of affine residuals involving just one variable, the
initial Hessian setting is `EXACT_OBJ`. These are editable solver
parameters. Explicit METHOD and GUI choices take precedence. The
standalone C defaults and the meaning of `hessian='AUTO'` are unchanged.

With `variable_scale_priority='AUTO'` and `scaleopt='ROW_2NORM'`, presolve
also checks for weakly scaled outputs when OPT contains a product of
this form. A candidate must occur in one equality only and be absent
from the objective. If its nonzero scaled derivative is less than 1%
of the largest in the row, the solver increases its scale by up to 100
times, capped by the finite bound range. The scales stay fixed for this
OPT problem. Expansion repeats the check for the new columns. Model
nominals are unchanged. Use `variable_scale_priority='MODEL'` to keep
them as supplied. See the [phase boundary examples](solvers/a4sqp/benchmarks/README.md#crossing-a-phase-boundary).

## Native blackbox derivatives

A blackbox in OPT supplies first derivatives through its Jacobian callback
or through ASCEND's one-sided finite differences. The initial step is
`1e-6 * max(abs(input), abs(nominal))`, with unit scale when both are zero.
ASCEND prefers a full step within the variable bounds and tries the
opposite direction if the property call fails. It divides by the actual
floating-point displacement. A failed derivative evaluation is reported
if neither direction works.

All output rows of one external call share a value vector and Jacobian at
the same input point, subject to the external function's input tolerance.
A new value invalidates the Jacobian. Failed or nonfinite results are
never reused. A derivative failure leaves the valid base value available
for another attempt.

A Jacobian callback can return `ASC_BBOX_DERIV_FD` to request finite
differences at the current point. The FPROPS stream callbacks use this
when the analytic derivatives are unavailable. The exchanger callback
also uses it when multiple slices tie for the minimum temperature
difference. The [regenerative CO₂ benchmark](solvers/a4sqp/benchmarks/README.md#native-regenerative-co₂-cycle)
compares property calls for both derivative paths and illustrates the decomposition modes.

Run the focused tests with

```sh
./a4 cutest solver_a4sqp.a4sqp_decomp solver_a4sqp.a4sqp_decomp_blackbox solver_a4sqp.a4sqp_post \
    solver_a4sqp.a4sqp_expand solver_a4sqp.a4sqp_blackbox_modes compiler_blackbox.cache_retry solver_fprops.property_cache_retry \
    solver_fprops.property_jacobians solver_fprops.heatex_slices
```

## Presolve/Postsolve Pin

There is still a separate optimization-layer idea for A4SQP to run a presolve
before the core solve and a postsolve after it.

That layer could remove fixed variables, tighten or substitute simple bounds,
detect redundant rows, rescale or reorder the active NLP, and map the reduced
solution back to the original frontend problem.

This should be implemented without moving ASCEND model access into
`liba4sqp.so`. The likely shape is a core-owned reduced numeric problem plus
adapter-owned mapping data.

## Development Rules

- `liba4sqp.so` must not depend on ASCEND.
- `liba4sqp_ascend.so` must not depend directly on HiGHS.
- `liba4sqp_ascend.so` should expose only ASCEND registration externally.
- Solver algorithm work belongs in `liba4sqp.so`.
- Adapter work is limited to native model preparation, evaluation, option
  translation, status mapping, progress reporting, and frontend diagnostics.
- Use `./a4 run ...` and `./a4 cutest ...` for normal testing so runtime paths
  match the expected user pattern.
