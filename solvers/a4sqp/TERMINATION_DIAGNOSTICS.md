# What A4SQP can tell the user when a solve stops

Native ASCEND now reports which operation stopped the returned SQP attempt, the Hessian mode of that attempt, and the measured stopping residuals and targets when available. CUTEst exposes the same evidence in JSON. The audit below records the earlier behaviour at `88482d97`.

## Reading a termination report

For a direct least-squares return, both adapters verify the original
objective gradient in SQP coordinates with active bounds taken into
account. Native progress reports `lsq_status=acceptable_gradient` for a
relaxed exit. When the fit hands off to SQP, ASCEND names the reason
and the starting point used. CUTEst records the pre-solve separately in
`lsq_iterations`, `lsq_status` and `lsq_handoff_improved`. Status 5
means the fit failed the original objective gradient check. Status 6
means a fitted variable violated its bound and SQP restarted from the
original point. Status 3 indicates a failed linear step.

A native DISC2 control with `qp_iteration_limit=1` reported that the quadratic subproblem hit its iteration limit, named the setting, and identified `boundary[1]` as the worst scaled row. Its violation was 49.75 in original model units. In a separate Rosenbrock control with `max_iter=1`, the message identified the major iteration limit, zero constraint violation and stationarity 19.17 against 1e−7. Only the first run received the QP limit hint.

The C API exposes `GetA4SqpTermination(problem,0,&record)` for the attempt whose point was returned. Indices starting at one select individual attempts in chronological order, including a failed Lagrangian BFGS continuation whose trial point was discarded. CUTEst writes `termination_reason`, `returned_attempt` and `sqp_attempts`. The one-based `returned_attempt` identifies the point selected from this history. Zero means there is no returned SQP record. Each SQP record identifies its return code, terminal operation, Hessian, row scaling and iteration count. When valid, it includes the convergence criterion, residuals and tolerances. A direct least-squares return has an empty SQP history. A timeout can prevent the driver from writing any record. Historical CUTEst JSON continues to use the original classifier. [Public accessor](a4sqp_c.h) · [CUTEst driver](cutest/a4sqp_main.c)

- **BATCH** with Lagrangian BFGS hit the HiGHS QP iteration limit in both attempts. Repeating the run at 4,000 and 8,000 QP iterations produced the same endpoint as 2,000. The hint identifies the resource the backend exhausted. It makes no prediction of convergence. The current traffic-light matrix now records QP failure for this cell. [Current matrix](CUTEST_PROGRESS_160.md)
- **ORTHREGA** used 200 major iterations on each of two exact-Lagrangian attempts, followed by a Lagrangian BFGS restart that ended in line search after 17 iterations. The final scaled violation was 6.26e−11 and stationarity was 0.231. No QP-limit hint applies to the terminal failure. [ORTHREGA study](CUTEST_ORTHREGA.md)
- **WATER** exposed a useful distinction. At the all-zero start, both the objective and its gradient are valid. An auxiliary gradient evaluation used to estimate the Hessian leaves the domain. AUTO can still try the existing feasibility restart when the failed evaluation was this probe and the equality balance lies outside the trust box. The exact-objective run records the failed probe followed by convergence in 14 iterations. A failed callback at the starting point, a user stop and an allocation failure cannot trigger that retry. [WATER feasibility restart](CUTEST_NETWORK_CONSTRAINTS.md#water-feasibility-restart)

The native adapter now checks value and derivative errors on both fresh and cached views. A temporary probe updates the model for evaluation without overwriting the solver's iterate. The CUnit controls exercise invalid starts, a recoverable invalid trial, a failed Hessian probe with a valid returned point, and a one-shot callback cancellation under AUTO scaling. Run them with `./a4 cutest solver_a4sqp`. [Regression models](../../models/test/a4sqp/evaluation_domain.a4c) · [CUnit regressions](../../ascend/solver/test/test_a4sqp.c)

The 480-run replay reproduced all 478 solver return codes, objective values, endpoints, major iteration counts and reported objective, gradient, constraint and Jacobian call counts. The same two runs timed out. Verified totals are 127/160 for Lagrangian BFGS, 129/160 for exact objective and 143/160 for exact Lagrangian. The A4SQP CUnit suite passed 43 tests with three existing skips. The CUTEst classifier regression checks both explicit reasons and historical JSON.

## Returning an earlier point after unsuccessful retries

When a constrained solve uses automatic variable and row scaling without supplied scales, two attempts can use different coordinates. Their reported residuals can then rank the points incorrectly. With KKT checking enabled, A4SQP can retain one earlier failed point and compare both endpoints using the scales at the original start. Native ASCEND supplies its own scales and uses the existing fixed-scale policy.

Only iteration limits and step computation failures qualify. A4SQP first checks the objective and maximum violation, including variable bounds. Neither may increase and at least one must decrease. If the saved point exceeds the feasibility tolerance, the sum of constraint violations must also be no larger. This avoids rejecting feasible points because of roundoff in the sum. Only then does A4SQP fit signed multipliers at each point using the saved derivatives. Feasibility, stationarity and complementarity must all be no worse, with at least one strict improvement.

The saved view, scales, statistics and comparison buffers have a combined 64 KiB budget. The budget excludes temporary HiGHS workspace. If the point does not fit, allocation fails or either multiplier fit fails, A4SQP keeps the latest result. Restoring a point requires one objective callback to resynchronise the model. The solver returns the selected attempt's status and statistics. It never grants convergence from this comparison.

For example, on SPANHYD with Lagrangian BFGS at 200 iterations per attempt, the first attempt stopped in the line search. The second exhausted its iteration allowance. Returning attempt 1 reduced the maximum violation in model units from 23.2 to 3.02e−7 and the independently fitted stationarity residual from 382,191 to 5.86. The returned status still indicates failure. The last entry of `sqp_attempts` explains why the retry stopped.

## Baseline audit at 88482d97

### Two small reproductions

**Invalid native objective.** Minimise `ln(x) + x^2` for an ASCEND `factor` starting at `x := -1`. Select A4SQP with `try_lsq 'OFF'`, `kkt_convergence TRUE`, and `max_iter 5`. Running the model with `./a4 run MODEL.a4c --no-test --progress -p x` produced the following results. The third row changes the objective and starting point to isolate a derivative error.

| Objective and start | `safeeval` | What the user sees |
| --- | --- | --- |
| `ln(x) + x^2`, −1 | FALSE | Callback evaluation failed, final status `residual-errors`, exit 1 |
| `ln(x) + x^2`, −1 | TRUE | `calc_errors=1`, then `converged` at −1, iteration 0, exit 0 |
| `sqrt(x) + x^2`, 0 | TRUE | `derivative_errors=1`, then `converged` at 0, iteration 0, exit 0 |

The native view records objective evaluation and derivative errors separately from relation errors. Presolve checks the relation counters. The value and gradient callbacks can report success after reading an erroneous view, including a cached one. This lets an invalid value or gradient participate in the convergence test. Propagate errors for the quantity requested and identify the objective or relation. An invalid starting point calls for a valid initial value. A trial outside a function's domain can still be rejected and backtracked. The square-root example also shows why the message should distinguish an undefined derivative from an undefined value. [View capture](asc_a4sqp_view.c) · [Native callbacks and presolve](asc_a4sqp.c)

**Stop request followed by success.** Through the C API, minimise `(x−2)^2` from zero with an analytic gradient, no constraints and no caller-supplied scales. Register an intermediate callback that returns false the first time it is called. With `scaleopt=NONE`, the solve returned 5 after one callback and three objective calls. With `AUTO`, it returned 0 after three callbacks and seven objective calls. Making the callback return false every time gave status 5 under AUTO, but still doubled the work to two callbacks and six objective calls. The AUTO scaling retry admits every unsuccessful return, including stop, invalid evaluation and allocation failure. Restrict that retry to eligible numerical stops and test that a stop is final on the first request. The current native adapter supplies scales and its intermediate callback returns true. This reproduction exercises the public C interface. [Retry policy](a4sqp_c.c)

### How often the distinctions matter

These are **profile runs** from the 160-problem matrix, three per problem. The counts use the saved run JSON and the independent checks in the result table. I replayed every step-computation failure with a temporary build that logged the existing internal step status immediately before returning −3. All 16 reproduced the recorded return code, iteration count and solution vector. [Matrix and verification criteria](CUTEST_PROGRESS_160.md) · [Per-run audit](cutest/results/current_160.tsv)

| Returned outcome | Runs | What the evidence says |
| --- | ---: | --- |
| 0, strict success | 349 | 341 passed the independent original-unit feasibility and signed stationarity checks. Of the other eight, the runner already flagged three for high KKT error. |
| 1, acceptable success | 58 | All 58 passed the independent checks. |
| −1, major iteration limit | 55 | 41 were within the profile's acceptable scaled constraint violation of 1e−5 and still missed stationarity. The remaining 14 were also above that feasibility threshold. |
| −3, step computation | 16 | The runner labelled all 16 as line-search errors. The replay found 15 final line-search failures and one final QP failure. |
| External timeout | 2 | The harness ended the process before it returned a solver status. |
| **Total** | **480** | **399 independently verified runs.** |

- **ACOPP14, exact objective Hessian.** The final scaled violation was 5.37e−6 and the stationarity residual was 17.9. Both numbers belong in the iteration-limit message. Merely increasing the iteration allowance has little evidential basis without a trend over recent accepted steps.
- **BATCH, Lagrangian BFGS.** Five line-search failures accumulated, but the last operation failed in the QP solver. The CUTEst classifier gives any earlier line-search failure priority. Conversely, on DISCS and ELATTAR with the exact Lagrangian profile, an exact attempt ended at the QP and the final BFGS retry ended in line search. Both the final cause and the effective Hessian mode matter. [CUTEst classifier](cutest/run_a4sqp_cutest.py)
- **ORTHREGA, separate holdout.** I replayed the 133-variable exact-Lagrangian profile with the same tracing. Its last attempt used Lagrangian BFGS and ended in line search, after ten QP failures and two line-search failures. It reproduced the endpoint and 12,968 decoded evaluation batches. Scaled violation was 6.26e−11 and stationarity was 0.231. A user can act on the distinction between satisfying the equations and still missing stationarity. Recommending the experimental reduced-space recovery would additionally require a build that provides it and evidence that the model qualifies, such as the equality and exact-curvature checks in the study. A generic −3 is insufficient. [ORTHREGA study](CUTEST_ORTHREGA.md)

For example, a final message for the ORTHREGA replay could read “Line search found no acceptable step on the Lagrangian BFGS retry. Scaled constraint violation is 6.26e−11. Stationarity is 0.231, above the acceptable tolerance of 1e−5.” The trial history supports that message directly. A recommendation to change algorithms needs additional evidence.

### Inventory of public SQP exits

Eight of the 18 declared application statuses have return paths from the current C solve. Native ASCEND special-cases success, acceptable success, the iteration limit and invalid evaluations. Its catch-all sets the divergence flag and prints the numeric code. The GTK reporter can consequently say “Solver diverged” even for resource or step-construction failures. [Public status definitions](a4sqp_c.h) · [Core solve](a4sqp_c.c) · [ASCEND status mapping](asc_a4sqp.c) · [GTK reporter](../../pygtk/solverreporter.py)

| Code | Current meaning | What the user should learn |
| ---: | --- | --- |
| 0 | Configured convergence test passed. Depending on the path this can be feasibility, KKT, projected gradient, small step or an LSQ test. | Give the test, achieved residual and tolerance, especially when using a small-step criterion. |
| 1 | The acceptable test passed. Native ASCEND announces this. | Give the achieved residual and both tolerances. The normal iteration check counts consecutive acceptable iterates, while terminal checks can accept the current point directly. |
| 5 | Intermediate callback requested a stop. | Acknowledge interruption and preserve the last accepted point. Suppress automatic retries. |
| −1 | The major iteration allowance for the attempt ran out. | Show the remaining feasibility, stationarity or complementarity residual, its target and the number of attempts. Suggest increasing `max_iter` only with evidence of continued progress. |
| −3 | Hessian preparation, QP construction, QP solve and line search have distinct internal reasons that can collapse into this code. | Report the terminal stage and effective method. For a QP, include the backend reason when available. Recommend `qp_iteration_limit` or `qp_time_limit` only if that specific limit bound the QP. For line search, say whether trials failed to evaluate or failed acceptance if the implementation recorded it. |
| −11 | Invalid problem argument to the C solve, e.g. missing iterate storage for a nonempty problem. | Identify the invalid argument for the API caller. Constructors and option setters can also reject input before the solve starts. |
| −13 | A callback failed or returned an invalid value. Native ASCEND gives that description. | Identify the requested value or derivative, model entity if available, and whether this was the start, an accepted iterate or a trial. |
| −102 | Core allocation failure. | Give the operation, dimensions and requested workspace if known. Identify optional work that can be skipped only when that work caused the allocation. |

The other declared codes are 2 (infeasible problem), 3 (small direction), 4 (diverging iterates), 6 (feasible point), −2 (restoration failed), −4 (CPU limit), −10 (degrees of freedom), −12 (invalid option), −100 (unrecoverable exception) and −199 (internal error). These names should not be used to infer a diagnosis from a superficially similar symptom. For example, a failed restoration attempt and a persistent violated constraint can justify naming the constraint and examining its bounds or initial values. They do not establish that the nonlinear problem is infeasible.

### Stops outside the main SQP return

- **Presolve and setup.** Native ASCEND already distinguishes unsupported relations, residual and derivative errors, sorting, building the view, allocating or synchronising vectors, and installing scale data. Include the first affected model entity for evaluation and unsupported-relation errors. Also check the return of `asc_a4sqp_set_core_options` at its call site and identify any rejected setting before the solve proceeds. [Native adapter](asc_a4sqp.c)
- **Least squares.** The LSQ core has five statuses. Native ASCEND accepts `SOLVED` and can emit the looser gradient criterion only in progress output. It groups `MAX_ITER` and `LINEAR_ERROR` under “did not converge”, and reports `EVAL_ERROR` and `INVALID_PROBLEM` by number before handing off to SQP. The LSQ core itself can return `MAX_ITER` for a stall. Preserve the distinction at the point it is known and identify which point SQP inherits. Some setup and allocation exits also need direct messages. There are good existing examples to keep: the native progress message names the variable and bounds that disqualified a specialised LSQ route, and the CUTEst driver can give the settings to reuse a successful discovery or skip it. [LSQ implementation](a4sqp_lsq.c) · [Native LSQ adapter](asc_a4sqp.c) · [CUTEst driver](cutest/a4sqp_main.c)
- **Command and harness.** A native Rosenbrock control from (−1.2, 1), with BFGS, KKT checking, LSQ off and `max_iter=1`, printed `solver_status=iteration-limit` and stationarity 19.17 in progress output. The command nevertheless exited 0 and printed `state=solved`. A script consuming this interface needs the solver status to determine convergence. Review CLI exit compatibility separately. A driver setup error, external evaluation limit or process timeout belongs to the driver and may leave no valid endpoint. [Holdout protocol and results](CUTEST_HOLDOUT_2026_12.md)

### Implementation priorities identified by the audit

1. Fix and regression-test the two incorrect outcomes independently. Include a recoverable invalid line-search trial alongside the invalid-start tests, and assert callback counts after cancellation.
2. Preserve a small termination record in the C core and expose it to both adapters. The existing step enum supplies the terminal stage. Add the effective Hessian and scaling, attempt count, backend status when valid, the stopping test and its tolerance, and already-computed residuals at the returned point. Preserve an attempt summary before retries clear the statistics. A separate accessor can leave the layout of the public statistics struct intact. Make the classifier prefer an explicit reason and handle historical JSON without one. [Core step reasons](a4sqp_core.h) · [QP backend status](a4sqp_qp_highs.h)
3. Emit one plain-language final message through native ASCEND and equivalent structured fields through CUTEst. Name the largest violated native relation in original units when known. Gate each option hint on a recorded event and on whether that option was already tried. A small rolling trend of existing residuals could distinguish progress from stagnation at an iteration limit. These diagnostics need no additional objective, residual, Jacobian or Hessian evaluations.
