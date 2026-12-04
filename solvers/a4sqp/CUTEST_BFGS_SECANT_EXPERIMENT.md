# Using the Lagrangian gradient in A4SQP's BFGS update

The recommended default remains objective-gradient BFGS. Including nonlinear constraint curvature gives seven independently corroborated new passes, including ACOPR30. It also loses two existing passes and substantially increases derivative evaluations on some problems that both methods solve. The experiment supports offering the update as an opt-in and treating multiplier sign checks as a separate correctness issue.

## What changed

At an accepted step from `x` to `x+s`, A4SQP supplies BFGS with the change in the objective gradient. The experimental build adds the change in constraint gradient, weighted by the multipliers of the QP that produced the step. In original variable coordinates the secant vector is

```
y = grad f(x+s) - grad f(x) + [J(x+s) - J(x)]ᵀ λ
```

Here `f` includes the solver's objective scaling. Internally the vector is multiplied by the diagonal variable scales to express it in the QP coordinates. Each multiplier is the negative HiGHS row dual times the row scale at the QP base point. Both Jacobians use that same multiplier in the original row units. This matters because automatic row scaling depends on the Jacobian at each point. Bounds and linear rows contribute zero curvature. The prototype uses existing derivatives and skips restoration steps. Both builds use the same Powell damping and positive-definiteness regularization. Kraft's implementation in NLopt likewise differences Lagrangian gradients with the same subproblem multipliers. [NLopt 2.7.1 source, lines 1913–1918 and 2071–2078](https://github.com/stevengj/nlopt/blob/v2.7.1/src/algs/slsqp/slsqp.c#L1913-L2078)

## Matched comparison

Both builds use commit `4d2f855c`, HiGHS 1.15.1, identical decoded SIFs and starts, 2,000 iterations per QP, 200 major iterations per attempt, and 30 seconds per prebuilt executable. The runs used six workers, alternating build order by problem, with the LM/DENSE_QR path, improved LSQ handoff, AUTO scaling, restoration, KKT stopping and fallback reduced-gradient polishing. Strict and acceptable tolerances were 1e-7 and 1e-5. AUTO can start again from the original point with stricter row scaling. Reported iteration and QP counts cover the final attempt. CUTEst callback counts include the whole invocation. These timings and the explicit QP cap differ from the historical progress ledger.

| Broad 160 result | Objective BFGS | Lagrangian BFGS |
| --- | ---: | ---: |
| Strict passes | 83 | 88 |
| Acceptable passes | 16 | 17 |
| Total passes by the repository classifier | 99 | 105 |
| Suspect high-KKT successes | 1 | 1 |
| Timeouts | 1 | 1 |
| Independently checked passes among problems with nonlinear rows | 20 of 21 reported | 25 of 27 reported |

Both builds timed out on ACOPP57. With a 180-second allowance both returned the major iteration limit. On all 109 completed problems with only linear rows, bounds, or no constraints, the final vector, status, iterations, QP count and Jacobian evaluation count matched exactly.

The independent check re-evaluated the returned vectors with CUTEst. It measured unscaled maximum constraint and bound violation, then minimized the infinity norm of the Lagrangian gradient over free equality multipliers and sign-constrained active inequality and bound multipliers. The counts above use an absolute activity tolerance of 1e-6 and a 1e-5 threshold on both residuals. The saved results also include activity tolerances of 1e-7 and 1e-5. This is a first-order test.

- **Corroborated new passes** were ACOPR30, BT1, BT4, BT5, BT7, BT9 and CB2.
- **GIGOMEZ2** also changed to strict solver success. At the returned point near `(1,1,2)`, the objective is `z` and all three lower inequalities are active. The direction `(6,-4,-1)` decreases the objective and increases the three constraint functions to first order by 3, 3 and 19. The independent stationarity error is 0.286 while A4SQP reports a KKT error of 3e-13. With lower-inequality multipliers defined positive, the unique stationarity fit requires multipliers (0.5, 0.75, −0.25). The current KKT calculation tests both global multiplier signs and uses absolute values in the complementarity product. It can miss a wrong sign on an individual active row. DEMYMALO also fails the independent check for both builds. [KKT calculation](a4sqp_core.c)
- **BT12** went from strict success in 20 iterations to a limit exit with unscaled violation 8.34e-4. A larger budget recovered the same objective, 6.18811881, in 457 reported iterations.
- **DISC2** went from acceptable success in 31 iterations at objective 1.5625 to a feasible point at 2.74069 with stationarity error 0.0701. Even at 1,000 iterations the error was 0.0698.

## The four power-flow problems

The table gives unscaled quantities at the returned points, using the same 1e-6 activity tolerance throughout. Only ACOPR30 reached acceptable convergence with the candidate. The other three exhausted the budget with both builds, including the reruns at 1,000 iterations per attempt.

| Problem | Maximum violation, objective → Lagrangian BFGS | Stationarity, objective → Lagrangian BFGS | CUTEst Jacobian calls, objective → Lagrangian BFGS |
| --- | ---: | ---: | ---: |
| ACOPP14 | 2.40e-6 → 4.46e-6 | 0.288 → 0.105 | 41,632 → 64,144 |
| ACOPP30 | 9.35e-7 → 7.84e-6 | 0.109 → 5.83 | 20,340 → 13,482 |
| ACOPR14 | 1.85e-6 → 2.08e-7 | 0.332 → 3.05 | 27,918 → 16,948 |
| ACOPR30 | 3.19e-13 → 2.08e-13 | 0.0645 → 4.68e-6 | 27,752 → 17,172 |

ACOPR30 took 184 reported iterations and reached objective 576.89242577. The independent residual is stable across all three activity tolerances. For scale, NLopt SLSQP's saved run used 66 CUTEst Jacobian calls and stopped on objective tolerance at 576.89242723, with independent stationarity 6.40e-4. The earlier exact-Lagrangian A4SQP run reached acceptable convergence in 13 reported iterations. Learning constraint curvature closes part of the gap on this formulation.

At the candidate's ACOPP30 point the line-end flow row FN10 is 1.68e-6 below its upper bound. At the ACOPR14 point the bus voltage row VM6 is 1.34e-6 below its upper bound. Widening the activity tolerance to 1e-5 gives candidate stationarity errors of 0.0344 and 0.110 respectively. Neither meets the acceptable threshold. As a scaling control, recomputing the physical multiplier using each endpoint's own row scale caused all four cases to exhaust the budget, including ACOPR30 at stationarity 0.0384.

## Work and initial Hessian scaling

Across the 159 completed pairs, CUTEst Jacobian calls rose from 380,680 to 391,234. On the 19 nonlinear problems both builds passed, they rose from 2,768 to 20,698. BT2 alone went from 36 to 9,860. These are extra evaluations along the solve and its retries. Forming the secant itself needs no new callback.

The first usable secant can rescale the initial Hessian to `(yᵀy / sᵀy) I`. On DISC2 the objective is linear. The baseline starts with the identity, while constraint curvature gives the candidate an initial scale of 1,569 on the first attempt. Traces show negative curvature on the next step, triggering damping. Keeping the initial identity and applying the Lagrangian update recovered DISC2 in 93 reported iterations, with independent stationarity 2.29e-6. The same intervention lost ACOPR30 and BT2, and BT12 still exhausted 200 iterations. Initial scaling therefore explains a measurable part of the sensitivity. A universal switch to identity also carries regressions.

## Reproduction

The local kit in `~/Download/ascend-acop/bfgs-study/` contains the experimental patches, a build-and-run script, raw JSON endpoints, secant traces, the paired table, independent checks and checksums. The 160 SIF inputs are in the adjacent `broad160-sif/` directory. From a checkout at `4d2f855c`, run

```sh
bash ~/Download/ascend-acop/bfgs-study/replay-study.sh "$PWD"
```

Ubuntu 24.04 packages used for this study are `build-essential gfortran pkg-config meson ninja-build python3-scipy patch`. The saved CUTEst, SIFDecode and HiGHS source archives and HiGHS build instructions are in the parent kit. The extra SLSQP comparison uses `libnlopt-dev`. All BFGS changes in the kit are experimental.
