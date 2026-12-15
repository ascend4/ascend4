# Convergence on the QO and OO CUTEst cases

Before the retry changes below, from the published starts the exact-Lagrangian A4SQP profile passed 6/10 quadratic-objective cases with other constraints (QO) and 7/10 other-objective cases with other constraints (OO). Lagrangian BFGS passed 5/10 and 6/10 respectively. One QO case is provably infeasible. All three OO failures shared by the two profiles are crescent fits with the same six-variable parametrization. The comparisons below use independent evaluations of the returned points. A verified pass requires solver success, original-unit maximum violation and signed infinity-norm stationarity both at most 1e-5, with activity tolerance 1e-6. [160-case matrix](CUTEST_PROGRESS_160.md#problem-outcomes) · [Audit method](CUTEST_QO.md#regression-and-cost-checks)

## DEMBO7 and engineering nominals

The native ASCEND model has five membrane sections with a shared performance equation, two composition fractions and a molar flow per section. The parent connects the sections through six one-sided balances. The SIF describes a seven-stage process and encodes five repeated performance relations. The port adopts mol/s as the rate basis because the SIF supplies numerical flows without a physical rate unit. The original bounds make all denominators strictly positive, so clearing them preserves the feasible set. A bounded score and its defining equation represent the SIF's ranged objective row, adding one dependent scalar to the original 16 decisions. [ASCEND model](../../models/test/a4sqp/dembo7.a4c) · [DEMBO7.SIF](https://github.com/ralna/SIF/blob/master/DEMBO7.SIF)

Run `./a4 run models/test/a4sqp/dembo7.a4c` to solve the model and execute its self-test. The following native controls use the same published start, variable bounds, score nominal of 200 and Lagrangian BFGS. Only the six rate nominals and the algebraic form of the inequalities vary. The objective and residuals in the table come from the original CUTEst callbacks.

| Native inequalities | Rate nominals | Verified pass | Objective | Max violation | Signed stationarity |
| --- | --- | --- | ---: | ---: | ---: |
| Flow balances | Starting rates | Yes | 174.786885 | 6.33e-7 | 3.01e-7 |
| Ratios | Starting rates | Yes | 174.786963 | 8.54e-8 | 1.42e-7 |
| Flow balances | 1 mol/s | No | 237.538388 | 1.11e-6 | 0.781 |
| Ratios | 1 mol/s | No | 214.832716 | 4.16e-7 | 91.2 |

The flow nominals determine success in these four runs. Both unit-nominal endpoints are nearly feasible, with substantial stationarity error. On the balance formulation the returned auxiliary score is 174.786780. The small difference from the first row measures residual in the defining equation for the score. ASCEND's dimensional check and native self-test passed. At the start, a seeded interior point and the returned endpoint, all bounds, the objective and all 20 SIF rows matched to within 4e-13 after reversing the row multiplications and substituting the computed score.

The original SIF also gave a verified Lagrangian-BFGS solution when supplied starting-magnitude variable nominals. Under exact curvature the same choice reported strict success at original stationarity 0.155. DEMBO7 thus exercises both variable scaling and original-unit termination checks. [Original SIF scaling experiments](CUTEST_QO.md#four-remaining-qo-cases)

### Choosing scale priority in ASCEND

`variable_scale_priority` selects the source of variable scales independently of the row scaling chosen by `scaleopt`. The default, `AUTO`, uses ASCEND's supplied nominals. A callback problem without supplied scales can infer nominals on an eligible retry under `AUTO`. Choose `MODEL` to use only supplied variable nominals, falling back to one if absent. With `START`, presolve takes `max(1, abs(x_start))` in ASCEND base units for each finite, nonzero start and falls back to the model nominal otherwise. The same vector is used throughout a solve. A new presolve captures fresh values. The model's `.nominal` attributes retain their values. In ASCEND, `scaleopt 'NONE'` selects unit scales for all three settings.

Run the two configurations on the native model from the repository root.

```sh
./a4 run models/test/a4sqp/dembo7.a4c
./a4 run models/test/a4sqp/dembo7.a4c -r use_start_scales
```

Both runs pass the model self-test and reach acceptable convergence with the same start, tolerances and iteration limits. The table evaluates their returned decision variables with the original CUTEst callbacks. Two controls replace the six flow nominals with 1 mol/s.

| Variable priority | Row scaling | Model flow nominals | Native termination | Original objective | Max violation | Signed stationarity |
|---|---|---|---|---:|---:|---:|
| MODEL | ROW_2NORM | Starting flows | Acceptable | 174.786885 | 6.33e-7 | 3.01e-7 |
| MODEL | ROW_2NORM_T2 | Starting flows | Iteration limit | 174.787000 | 8.58e-12 | 2.81e-9 |
| START | ROW_2NORM_T2 | Starting flows | Acceptable | 174.786970 | 3.77e-7 | 1.57e-8 |
| MODEL | ROW_2NORM_T2 | 1 mol/s | Iteration limit | 235.148227 | 1.03e-9 | 0.927 |
| START | ROW_2NORM_T2 | 1 mol/s | Acceptable | 174.786970 | 3.77e-7 | 1.57e-8 |

On the supplied model the fractions have nominal one and the six flow nominals already equal their starting magnitudes. Switching priority therefore changes only the scale of the auxiliary score. The unit-nominal control shows the effect when the flow scales also differ. The second row meets the independent endpoint checks, but the native solver exhausted its budget, so it counts as a failure under the benchmark contract.

## CRESC4, CRESC50 and CRESC100

These problems minimize the area of a crescent containing four, fifty or one hundred points. Each starts the first circle centre at (−40, 5). The standard exact profile returns that starting vector on all three, each with eleven QP solves and eleven line-search failures in the final attempt. Original maximum constraint violations are 1715.29, 1711.82 and 1707.30 respectively. Enabling second-order correction gives the same endpoints. [CRESC4.SIF](https://github.com/ralna/SIF/blob/master/CRESC4.SIF)

The first full CRESC4 trial reduces maximum original violation from 1715.29 to 1612.94. Its starting elastic merit is 18240.66. With the base point's Jacobian row weights, the trial merit falls to 17128.61. Recomputing the weights at the trial point gives 29808.15, so the line search rejects it. At one eighth of the step the corresponding merits are 17899.13 and 20987.56. The QP predicts a decrease using one set of weights and the line search measures it using another. [Row scaling](a4sqp_scale.c) · [Merit line search](a4sqp_core.c)

An isolated C-interface prototype kept weights fixed within each major iteration and refreshed them for the next QP. With exact Lagrangian curvature all three reached the feasibility threshold by the 200-iteration endpoint. Increasing the budget fivefold gave no verified passes.

| Case | Max violation at 200 | Stationarity at 200 | Max violation at 1,000 | Stationarity at 1,000 |
| --- | ---: | ---: | ---: | ---: |
| CRESC4 | 2.64e-7 | 4.86e-4 | 1.70e-6 | 4.92e-4 |
| CRESC50 | 1.96e-7 | 0.363 | 2.27e-5 | 0.358 |
| CRESC100 | 1.36e-10 | 0.105 | 1.36e-10 | 0.105 |

Disabling row scaling also allowed movement, but yielded stationarity residuals of 0.885, 6.27 and 5.22 after 200 iterations. The evidence supports testing consistent row weights for merit comparisons across the broader suite. CRESC4 is a small follow-up for examining the step tangent to the active circles. Its 1,000-iteration objective of 1.93381 also exceeds the SIF reference of 0.87189692.

### Restricted feasibility recovery after a failed first line search

At revision `c74d2df4`, stock exact-objective SQP still returned the published starting point on all three problems. Stock Lagrangian BFGS reached feasibility on each, with signed stationarity errors of 11.97, 1.47 and 1.39. Turning on second-order correction alone left all three outside the verification tolerance.

In an experimental build, ordinary SQP runs first. A recovery is eligible only if the first line search terminates the first iteration, no step was accepted, scaled infeasibility exceeds the acceptable tolerance, and restoration and KKT convergence are enabled. The repair takes up to six Levenberg–Marquardt iterations in variables whose initial objective partial derivative equals zero. On these models that selects both centre coordinates and the angle. It holds the other three coordinates fixed, respects variable bounds and minimizes half the sum of squared constraint violations. Each signed residual is `c - clamp(c, lower, upper)`. This uses ordinary objective and constraint callbacks, with unit residual weights. The CUTEst objective-group and affine-variable discovery code is unnecessary. Repeating all three with `A4SQP_TRY_LSQ=OFF` produced the same endpoints. [Experimental repair](cutest/experiments/feasibility_start.c)

The candidate must more than halve the maximum original-unit violation and preserve or reduce the original objective to roundoff. On acceptance, all variables are released and the original objective is optimized with Lagrangian BFGS and second-order correction. The experimental retry allows at most 50 SQP iterations, subject to the remaining first-attempt budget after charging the failed iteration and six repair iterations. Each crescent used nine constraint-value calls and seven full constraint-Jacobian calls for the repair, including handoff checks.

| Problem | Max violation before → after repair | SQP iterations after repair | Final objective | Final original-unit violation | Signed stationarity |
| --- | ---: | ---: | ---: | ---: | ---: |
| CRESC4 | 1715.29 → 8.17 | 13 | 0.871897549 | 1.05e-10 | 0 |
| CRESC50 | 1711.82 → 14.11 | 15 | 0.786246700 | 4.67e-8 | 0 |
| CRESC100 | 1707.30 → 10.20 | 25 | 0.744358869 | 1.70e-11 | 4.37e-8 |

All three returned strict success. Zeros in the last column are at the independent multiplier fit's numerical resolution. CRESC4 reached the coordinates listed in the SIF. A longer feasibility experiment reached another verified CRESC100 endpoint with a lower objective of 0.567603223. These are local first-order results. Disabling second-order correction **after the same repair** still solved all three, in 128, 148 and 110 SQP iterations with a 194-iteration allowance. Multiplying the upper-only residuals and their Jacobian rows by 0.01 or 100 within the repair preserved all three passes. The smaller multiplier increased the CRESC50 retry from 15 to 27 iterations.

| Test | Stock verified | Experimental verified | Scope |
| --- | ---: | ---: | --- |
| Exact objective, repair before ordinary SQP | 147/160 | 146/160 | 61 repairs tried, 26 starting points replaced. Gained all three crescents and lost CHACONN1, CSFI1, DECONVC and DISC2. |
| Exact objective, repair after first line-search failure | 147/160 | 150/160 | Replayed all 160. Only the three crescents triggered recovery. |
| Exact Lagrangian, same trigger | 68/80 | 71/80 | Replayed every constrained case. Only the three crescents triggered recovery. |
| Lagrangian BFGS, same trigger | 61/80 | 64/80 | Replayed every constrained case. CANTILVR also triggered the initial check and skipped the repair. |

The other 80 development cases are unconstrained and ineligible. Across the separate 13-case holdout and three controls, stock and experimental binaries returned the same exit codes and consumed the same number of decoded evaluation batches in all 48 paired runs across the three Hessian profiles. None activated recovery. On CRESC4 itself, total CUTEst objective calls in the exact-objective profile fell from 14,115 to 589, including the failed first attempt.

The guarded strategy merits further testing on unrelated models with poor starts. Its only demonstrated wins come from a single geometric formulation. An objective partial can vanish at an isolated point, and changing units changes the relative importance of the raw residuals. A native implementation would need to respect model row scales and evaluation budgets. The measurements here concern an isolated CUTEst prototype.

## BATCH and the elastic penalty

BATCH has 72 linear constraint rows and one nonlinear row. Exact curvature solves it in nine iterations. Lagrangian BFGS at the initial elastic penalty of 100 stops after four iterations with original violation 52324 and stationarity 60.4. At a penalty of 10000 it reaches strict convergence in 17 iterations, objective 259180.350650, violation 8.9e-16 and stationarity 7.5e-8. A penalty of one million reaches the same objective in 69 iterations. The row-weight prototype also solves BATCH with BFGS and the standard penalty in 25 iterations.

Across all 20 QO and OO cases, raising the initial penalty from 100 to 10000 reduces verified Lagrangian-BFGS passes from **11 to 6**. OO gains BATCH and loses ALLINITC and BT11 (6 → 5). In QO, only ACOPP14 stays verified (5 → 1). ACOPP30 reports acceptable convergence but has original stationarity 0.0382, and ACOPP57 times out under the standard 30-second guard. ACOPR30 and FLT hit the iteration limit. This favors testing a targeted retry when infeasibility stalls and slack penalties saturate. The experiment gives no basis for raising the global default.

## Remaining QO cases

| Case | Diagnosis and next experiment |
| --- | --- |
| BURKEHAN | Its constraint is x² ≤ −1 with x ≤ 0. The smallest possible violation is exactly one, attained at zero. No feasible point or minimizer exists. An infeasibility diagnosis would be the appropriate outcome here. |
| ACOPR14 | Lagrangian BFGS reaches violation 9.1e-15. Its multiplier estimate gives stationarity 1.063e-5, while an independent sign-constrained minimax fit at that point gives 8.88e-6. Test a terminal multiplier refit before a near-threshold exit. |
| FLETCHER | At the all-ones start a violated equality has zero gradient. Moving the first starting coordinate to 0.9 gives a verified exact solve. Test constraint curvature and both signs of an escape direction when first-order restoration stalls. |
| DNIEPER | Lagrangian BFGS reaches violation 1.16e-6 but stationarity 5.63 after 200 iterations. Exact Lagrangian curvature converges in six iterations, and the exact-objective profile passes too. This case can test improvements to the BFGS approximation of objective curvature. |

The earlier QO study records the analytical degeneracy, reference-angle control and multiplier fits. [QO experiments](CUTEST_QO.md#four-remaining-qo-cases) · [BURKEHAN.SIF](https://github.com/ralna/SIF/blob/master/BURKEHAN.SIF)

## Solver retries on the original QO problems

The rebuilt A4SQP solves **the original DEMBO7 SIF**, with its published start, all 16 decisions and all 20 constraint rows, through the standard CUTEst driver. The driver supplies no case-specific scales. The native ASCEND port above provides a separate formulation check. Results below use the same contract as the baseline at `23d521ce`: strict tolerance 1e-7, acceptable tolerance 1e-5 for five iterations, 200 major iterations per attempt, 2,000 per QP and 30 seconds per prebuilt problem including retries. Both libraries ran against the same decoded problems.

| Problem | Profile | Previous outcome | New outcome | Final-attempt iterations | Original objective | Max violation | Signed stationarity |
| --- | --- | --- | --- | ---: | ---: | ---: | ---: |
| DEMBO7 | Lagrangian BFGS | Iteration limit | Strict | 68 | 174.78699891 | 1.23e-8 | 1.41e-8 |
| DEMBO7 | Exact Lagrangian with fallback | Iteration limit | Strict | 68 | 174.78699891 | 1.23e-8 | 1.41e-8 |
| ACOPR14 | Lagrangian BFGS | Iteration limit | Acceptable | 59 | 8081.52628919 | 8.88e-15 | 8.86e-6 |
| ACOPR14 | Exact Lagrangian with fallback | Iteration limit | Acceptable | 36 | 8081.52628942 | 1.14e-14 | 8.88e-6 |
| BT13 (LQ) | Both profiles | Iteration limit | Strict | 38 | 0 | 2.85e-8 | 0 |

**Scaling on retry.** On constrained problems without caller-supplied scales, AUTO can use the existing retry to set variable nominals to `max(1, abs(x_start))` when their largest-to-smallest ratio is at least 100. That ratio is a heuristic. The solver uses the published start again and computes row weights after scaling the variables. In the exact-Lagrangian profile the existing final fallback now uses Lagrangian BFGS for these automatic constrained retries, including problems with smaller spread. Both DEMBO7 runs converge during a Lagrangian-BFGS attempt. As a control, giving the same nominals to the previous solver on its **first and only attempt**, with acceptable termination disabled, also yields strict success in 68 iterations. A tighter independent dual LP (1e-9 LP feasibility tolerances) gives DEMBO7 stationarity at most 5.1e-8 across activity tolerances from 1e-7 to 1e-5. [Retry selection](a4sqp_c.c)

Set `OPTION variable_scale_priority 'MODEL';` in ASCEND or `A4SQP_VARIABLE_SCALE_PRIORITY=MODEL` in the CUTEst driver to disable starting-value inference. With `scaleopt='AUTO'`, native DEMBO7 uses its supplied scales with either `AUTO` or `MODEL` priority and reaches its iteration limit at score 174.786995735. On the original SIF, Lagrangian BFGS reaches the 200-iteration limit with `MODEL` and no supplied scales. Supplying the starting-magnitude nominals explicitly restores strict success in 68 iterations.

**Multiplier refit.** When the primal residual already meets the strict tolerance and the ordinary KKT estimate lies between one and two times the acceptable tolerance, a small LP tries to reduce the infinity norm of the projected Lagrangian gradient. It leaves inactive multipliers at zero, enforces signs on active inequalities and accounts for the feasible side of active bounds. The solver rechecks the full KKT residual and uses its existing stopping rules. The fit supplies reporting and convergence multipliers. QP multipliers used for the Hessian and BFGS updates keep their previous meaning. On ACOPR14 this change alone recovers the Lagrangian-BFGS pass. At fixed row targets of five and one the refit reached acceptable convergence in 59 and 36 iterations respectively. Both controls without the refit hit the limit. The exact profile recovers ACOPR14 on its Lagrangian-BFGS fallback. [Multiplier LP](a4sqp_qp_highs.c)

**Acceptance decision.** In each of the two main profiles all previously verified broad cases remain verified. The three additions are ACOPR14, DEMBO7 and BT13. QO rises from 5/10 to 7/10 with Lagrangian BFGS and from 6/10 to 8/10 with exact Lagrangian curvature available. FLETCHER remains the outstanding feasible case for the exact profile. BURKEHAN remains infeasible. On HS64–HS79, the exact profile adds HS72 (11 → 12), and Lagrangian BFGS retains its 11 passes. Across previously verified broad cases, total constraint-Jacobian calls are 191614 → 190172 for Lagrangian BFGS and 113972 → 114044 for exact Lagrangian. The Lagrangian-BFGS objective on ALLINITC increased from 30.492659 to 30.494605 while meeting the original-unit audit. These are first-order checks on local solutions.

A separate prototype also changed the exact-objective fallback to Lagrangian BFGS. It increased verified coverage in that profile from 115 to 126, but lost the previously verified BT12 pass. The integrated change preserves the objective-BFGS fallback for that profile. The narrower change introduces no additional attempt or Hessian mode. The experiments, endpoint audits and report inputs are in `~/Download/ascend-acop/qo-retry-study.tar.gz`. [Updated matrix](CUTEST_PROGRESS_160.md#problem-outcomes)

## Reproduction

The local archive `~/Download/ascend-acop/qo-oo-study.tar.gz` contains the experiment scripts, returned vectors, independent audits and first-step trace for checkout `23d521ce`. Its README includes commands for the category comparison, extended runs and native checks using the existing decoded CUTEst toolkit. The native model runs directly from the ASCEND checkout without CUTEst.
