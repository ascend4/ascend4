# A4SQP zero-step acceptance

Remove the early QP-objective cutoff. A feasible iterate now reaches the line search, which already checks the physical length of the proposed displacement against `step_tol`. The existing convergence tests determine whether the solver is finished. This change adds four independently verified passes to each BFGS profile on the broad 160 and solves both Dallas cases with the ordinary exact-Hessian profile. [Implementation](a4sqp_core.c) · [Original network diagnosis](CUTEST_NETWORK_CONSTRAINTS.md)

## Objective-shift experiment

Minimize `C + (x − 1/8)² + (y − 7/8)²` subject to `x + y = 1`, starting at (3/8, 5/8). The solution is (1/8, 7/8) for every C. The objective improvement available at the start is exactly 1/8, easily representable even after adding 100 million.

| Constant C | Baseline | With the early cutoff removed |
| --- | --- | --- |
| 0 | Strict success in 2 iterations | Strict success in 2 iterations |
| +1e8 or −1e8 | Major iteration limit at 20, stationarity 0.50 | Strict success in 2 iterations, stationarity below 1e−12 |

The old rule accepted a zero step whenever the scaled constraints were feasible and the absolute QP objective was at most `max(merit_tol, 1e−8 × max(1, abs(current_merit)))`. Adding a constant raises this threshold to about 1 in the example. The QP objective measures the model's change and excludes that constant. The ratio therefore discards a useful step purely because of the chosen objective origin. The C API experiment reproduces the failure with KKT convergence enabled or disabled. The native regression tests the positive shift and checks both coordinates. [Regression model](../../models/test/a4sqp/objective_shift.a4c)

On DALLASS, adding 32,393 to the objective alone made the baseline switch from iteration limit to acceptable convergence. Adding ±1 million instead made the baseline stop at an original objective of −32,369.288. With the cutoff removed, all four offsets (including zero) reach −32,393.224299 in 179 BFGS iterations. All objective values here were re-evaluated in the original coordinates.

## Matched results

Each count requires both a strict or acceptable solver classification and an independent check of the returned primal vector. CUTEst supplies the objective, gradients and constraints. The audit fits signed normals at bounds within 1e−6 and requires unscaled feasibility and stationarity residuals at most 1e−5. Every previously verified pass in these comparisons remains verified.

| Profile | Verified before | Verified after | Newly verified |
| --- | ---: | ---: | --- |
| Objective BFGS, KKT on | 98/160 | **102/160** | AVGASB, DALLASS, DUAL2, DUAL4 |
| Lagrangian BFGS, KKT on | 105/160 | **109/160** | Same four |
| Exact Lagrangian Hessian, KKT on, normal fallback | 118/160 | **120/160** | DALLASS, DALLASM |
| Objective BFGS, KKT off | 79/160 | **82/160** | AVGASB, DALLASS, GMNCASE1 |
| Separate HS64–HS79 set, objective BFGS, KKT on | 6/16 | **9/16** | HS67, HS70, HS76 |

With strict KKT checking enabled, the objective-BFGS classified count moves from 99 to 103, Lagrangian BFGS from 107 to 111, and exact Hessians from 119 to 121. For the four objective-BFGS gains the stationarity residuals become <1e−7 on AVGASB, 1.0e−6 on DALLASS, 6.3e−6 on DUAL2 and 4.0e−6 on DUAL4. These were all stationarity failures at the baseline iteration limit.

Exact curvature now solves DALLASS strictly in **18 iterations** and DALLASM to acceptable tolerance in **22**, with the regular fallback policy enabled. In a 150-second control both baselines returned the BFGS endpoint after exhausting the major iteration budget. With objective BFGS alone, DALLASM still exhausts that budget. WATER's original-start feasibility failure also persists. The native DALLASS BFGS run passes its physical reference-flow checks.

## Other zero-step paths and computational cost

I compared three alternatives to the early deletion.

- **Replace the early cutoff with a KKT check** using the current feasible point, the freshly returned QP row duals and the strict feasibility tolerance. This gives the same 102 audited objective-BFGS passes as deletion. Deletion uses the displacement test already in the line search and avoids an additional multiplier-dependent decision.
- **Require that KKT check after an unsuccessful line search as well.** This loses the verified DISC2 solution. On the shifted quadratic it also terminates with a step-computation error at stationarity 1.28e−5. The existing fallback can give the outer solver a chance to recover after an unsuccessful search.
- **Give the failed search one trust-radius retry before accepting zero.** With objective BFGS this adds DUAL3 and reduces SPANHYD's signed stationarity residual from 0.0839 to 0.00141. With Lagrangian BFGS it gains DUAL3 but loses ACOPR30 and BT2. ACOPR30 terminates with a line-search error and signed residual 0.431. BT2 exhausts 200 iterations with signed residual 0.379. The local solver change addresses only the early cutoff.

The deletion also makes stalls more expensive on some cases. DALLASS BFGS Jacobian calls fall from 3,654 to 572. On SPANHYD they rise from 1,658 to 35,734 because the line search now attempts steps and repeatedly backtracks. Across broad objective-BFGS runs with endpoints in both configurations there are 75,824 additional constraint-Jacobian calls. The separate retry experiment identifies feasible line-search stalls as the next performance issue.

## Reproduction

Baseline `3e8294d7`, HiGHS 1.15.1, published CUTEst starts. All primary profiles use 200 major iterations per attempt, a limit of 2,000 per QP, AUTO scaling, restoration, fallback reduced-gradient polish, strict tolerance 1e−7, acceptable tolerance 1e−5 and five acceptable iterations. The matched broad runs use a 30-second guard per prebuilt executable and six workers for the primary comparisons. Timeouts count as failures. The exact profile timed out on 11 baseline and 10 modified cases, including DALLASM on the baseline. The longer controls above distinguish the Dallas effects from wall-clock limits.

```sh
./a4 cutest solver_a4sqp
./a4 run models/test/a4sqp/dallass.a4c -r use_a4sqp
```

The shifted native CUnit failed on the baseline and passed after rebuilding. The A4SQP suite reported 33 passed, zero failed and three existing skips. On 13 cases including all four ACOP comparisons, the built repository library reproduced the deletion prototype's final vectors, statuses, iterations and objective-gradient call counts.

The local archive at `~/Download/ascend-acop/zero-step-study.tar.gz` contains the raw endpoints, audited TSVs, per-case Markdown comparison and replay scripts. Extract it and run `bash zero-step-study/replay.sh /path/to/ascend` alongside the existing CUTEst download kit. Set `QUICK=1` for the shift experiments and a three-case CUTEst check. The historical 160-case tracking report uses its original profiles. [Historical report](CUTEST_PROFILE_MATRIX_160.md)

## BROWNDEN at objective roundoff

The Brown–Dennis fit has four free parameters and twenty positive or zero residuals. At sample time $t=i/5$, let $a=x_1+t x_2-\exp(t)$ and $b=x_3+\sin(t)x_4-\cos(t)$. Each residual is $r=a^2+b^2$, and the objective is $\sum_i r_i^2$. The residuals are substantial at the optimum. The exact Hessian includes $2\sum_i r_i\nabla^2 r_i$ in addition to the Gauss–Newton term $2J^TJ$. Near the solution, the exact directional curvature can be about 280 times the Gauss–Newton prediction. With the matrix settings, Levenberg–Marquardt reduces the objective from 7.93 million to 1.25 million in 200 iterations and hands the point to SQP. [Native formulation](../../models/test/a4sqp/brownden.a4c)

With the WATER baseline (3c1b94a9), all three SQP profiles reach an objective of 85,822.20162469 but return a line-search error with maximum gradient 9.44e−4. At that point the predicted improvement from a Newton step is about 6.4e−12. Adjacent double-precision objectives are 1.46e−11 apart. Computing the model decrease directly from the QP preserves the prediction, but alone it still leaves all three profiles stalled.

For a full QP descent step $s$ on a smooth unconstrained problem, the objective decrease can also be estimated by integrating its directional derivative. The trapezoidal estimate is $-s^T(g_{\rm old}+g_{\rm trial})/2$, exact for a quadratic. A4SQP uses it when both the positive QP prediction and the observed absolute objective change are within $8\epsilon |f|$, and the trial cuts the scaled gradient infinity norm by at least half. The estimate goes through the existing sufficient-decrease and trust-ratio checks. Both endpoint gradients come from the ordinary line search. The outer solver still tests stationarity. [Shared line search](a4sqp_core.c)

| CUTEst Hessian profile | SQP iterations after LSQ | Audited gradient infinity norm | CUTEst objective-gradient calls, before → after |
| --- | ---: | ---: | ---: |
| Lagrangian BFGS | 35 | 3.03e−8 | 473 → 199 |
| Exact objective | 9 | 2.18e−11 | 1,665 → 53 |
| Exact Lagrangian | 9 | 2.18e−11 | 1,665 → 53 |

All three results are strict successes from the published start with LSQ AUTO. The objective-gradient counts come from CUTEst and exclude the separate LSQ residual evaluations. A control with the LSQ pre-solve disabled takes 12 SQP iterations with exact curvature. The native model evaluates its coefficients directly at each sample time, giving an objective of 85,822.20162636. Its self-test checks that objective and all four analytic gradient components. Run it with `./a4 run models/test/a4sqp/brownden.a4c`.

A separate C API regression starts at $x=1+10^{-5}$ on $10^8+(x-1)^2/2$. The starting objective and the minimum round to the same double. The strict solve fails on the baseline and passes with the gradient test. A bounded companion checks every trial point against its upper limit. It exposed a second issue in the steepest-descent fallback following a rejected QP step. Re-evaluating the original point can replace the view's arrays, and the gradient fallback must clip its displacement to the variable bounds. Run both controls with `./a4 cutest solver_a4sqp.a4sqp_c_api_objective_only`. [C API regression](../../ascend/solver/test/test_a4sqp.c)

Relative to the WATER baseline, the 480 matched runs retain every independently verified pass. All three profiles gain BROWNDEN and DJTL. The two exact profiles also gain CHWIRUT1LS and GAUSS2LS, while BFGS gains ALLINIT and DEVGLA2B. FBRAIN2LS moves from strict to acceptable with exact curvature and still passes the independent stationarity audit. [Current matrix](CUTEST_PROGRESS_160.md) · [Endpoint audits](cutest/results/current_160.tsv)
