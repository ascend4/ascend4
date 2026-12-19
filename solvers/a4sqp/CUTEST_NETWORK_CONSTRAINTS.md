# A4SQP on the five CUTEst network problems

The initial A4SQP run solved LSNNODOC, nearly minimized three other objectives, and had a substantial feasibility failure on WATER. Subsequent exact-Hessian runs solve all five network problems, including [SPANHYD](#spanhyd-terminal-newton-step) and [WATER](#water-feasibility-restart). The 1/5 A4SQP, 3/5 SLSQP and 5/5 exact-Hessian IPOPT counts measure different stopping criteria. In particular, SLSQP's three passes all have feasible flows and large first-order residuals. The most promising solver change from this study is narrowly defined. On a feasible problem, A4SQP sometimes replaces a useful QP step with a zero step because the predicted change is small compared with the **absolute merit value**. [160-case report](CUTEST_PROGRESS_160.md)

## Endpoints from the original SIF starts

Each cell gives the objective and the independently measured stationarity residual. The last column is A4SQP's maximum violation in the original flow units, including bounds. A lower objective on an infeasible point has no optimality significance.

| Problem | A4SQP objective BFGS, 2k QP | NLopt SLSQP | IPOPT exact | A4SQP violation |
| --- | ---: | ---: | ---: | ---: |
| DALLASS | −32,393.1920 / 0.0207 | +1,393,066.60 / 4,161 | −32,393.2243 / 9.9e−8 | 2.9e−12 |
| DALLASM | −48,194.2612 / 0.170 | +61,731,625.03 / 39,380 | −48,198.1882 / 8.7e−9 | 8.3e−12 |
| SPANHYD | 239.738000741 / 0.168 | 22,688,815,599 / 3.33e7 | 239.738000658 / 0.00131 | 4.5e−13 |
| WATER | −12,094.4105 / 3.87 | 37,041.0748 / 17.8 | 10,549.3795 / <1e−9 | 1,047 |
| LSNNODOC | 123.112449 / <1e−9 | 2,568.57276 / 868 | 123.112449 / <1e−9 | 0 |

I re-evaluated the returned primal vectors with CUTEst. For stationarity, a linear program minimizes the infinity norm of the objective gradient plus a linear combination of constraint and bound normals. Equality and fixed-variable multipliers are free. A lower or upper bound within 1e−6 of the returned value gets its corresponding signed multiplier. Reporting feasibility separately also exposes differences between scaled solver statistics and the original balances. This test is independent of multiplier choice on dependent rows.

Every constraint in these five SIFs is a linear equality. Each network Jacobian has one dependent row and deleting the final row preserves its rank. The ranks in table order are 30/31, 150/151, 32/33, 9/10 and 3/4. The constant Jacobians also mean that changing from objective to Lagrangian BFGS secants at fixed multipliers supplies the same curvature difference.

### DALLASS and DALLASM

Both Dallas cases minimize separable pipe energies, elliptic pump energies and linear supply costs over flow conservation and bounds. Their exact objective Hessians are diagonal. Both A4SQP BFGS runs keep the balances to about 1e−11 or better and finish their last attempt with 200 successful QPs and zero failed line searches.

- **DALLASS stops taking a useful step.** At the repeated endpoint the QP predicts a decrease of 0.0002951. The feasible null-step test admits any absolute QP value below about 0.0003239, computed as 1e−8 times the magnitude of the current merit. It records a zero step before the line search sees the direction. Doubling the iteration budget reproduces the same point. One concrete flow consequence is pipe 6 at 4.557 against IPOPT's 5.547. Changing only the early test to require a literally zero QP value makes BFGS reach acceptable convergence in 179 iterations, with an independently fitted residual of 1.0e−6. Tightening the HiGHS tolerance floor alone gives the original endpoint. [QP step acceptance](a4sqp_core.c)
- **DALLASM is still making progress at iteration 200.** At budgets of 100, 200 and 400, its BFGS stationarity residuals are 1.41, 0.170 and 0.0277. The instrumented 200-iteration run never takes the early null-step branch. Disabling that branch alone consequently gives the same BFGS result. Keeping exact curvature with fallback disabled reaches a residual of 3.14e−4 under the original test. On this better model the early test matters.
- **Exact curvature and retaining the small step work together.** With `EXACT_LAGRANGIAN`, `hess_fallback_ratio=0` and the experimental null-step test, DALLASS takes 18 iterations to strict convergence (audited residual 1.0e−9). DALLASM takes 22 to acceptable convergence (1.4e−7). The ordinary exact profile can restart with BFGS after a failed attempt and returned the BFGS endpoint on both cases. Merely releasing the redundant balance in A4SQP did not produce a pass. [Exact-Hessian fallback and restarts](a4sqp_c.c)

### SPANHYD

The Spanish hydroelectric scheduling objective gives an independent check stronger than comparing solvers. It sums three costs of the form `P1 + P2*PS + P3*PS²` with positive `P3`. Completing each square gives a global lower bound of **239.738000658319** by summing `P1 − P2²/(4*P3)`. A4SQP's feasible objective is only **8.28e−8** above that bound. IPOPT reaches it to displayed precision and returns acceptable status. Its unscaled stationarity residual is 0.00131 under the same endpoint check.

The gradient test is demanding here. The objective contains just three squared deviations in a 97-variable model, and the starting gradient infinity norm is 8.61e7. Very small objective gaps can coexist with measurable downhill derivatives. A4SQP records zero steps near the end. Retaining the small predicted step lowers the audited residual from 0.168 to 0.0839, but the last attempt then records 170 line-search failures and no accepted reduced-gradient polish. A second path in the core can accept a zero step after an unsuccessful line search when both the balances and QP elastic slacks are small. The early null-step change alone does not resolve this case. SLSQP returns the supplied feasible starting vector exactly. [SPANHYD SIF](https://github.com/ralna/SIF/blob/master/SPANHYD.SIF)

#### SPANHYD terminal Newton step

The standard exact-Lagrangian run reaches a nearly stationary point, fails to solve its next QP and eventually restarts from the supplied start with BFGS. That last attempt returns an objective of 617,210 and an original-unit violation of 23.2. Suppressing the BFGS restart exposes the earlier feasible endpoint. In a control with row scaling fixed at `ROW_2NORM_T5` and Hessian fallback disabled, the objective is 239.7380041223 and the signed stationarity residual is 0.447. The exact-objective profile also stalls, at 239.7380006792 with a residual of 0.0839.

At the fixed-scaling endpoint there are 23 independent directions that preserve the balance equations and hold the active bounds fixed. In those directions the three largest Hessian eigenvalues are approximately 62,100, 881,000 and 1,034,000. The next largest is 0.0000027. This agrees with the objective's three squared deviations. A diagnostic Newton step using only the three large eigenvalues reached the analytical lower bound to rounding precision. This experiment used the original callbacks and supplied no target generation levels to the solver.

The implementation reuses A4SQP's stationarity correction when ordinary polishing has exhausted its options on a feasible equality-constrained iterate. It tries one exact-curvature step with the active bounds held at their limits. The 33 rows have rank 32, so the ordinary Newton equations cannot determine a unique set of balance multipliers. In the scaled linear system the lower equation becomes `J p − ε Δλ = −(c − b)`, where `p` is the variable step, `Δλ` the multiplier step and `ε` double-precision machine epsilon. This gives the solver a pivot for the redundant multiplier. All 33 physical balances are evaluated again at the candidate. A terminal attempt refreshes the Hessian and evaluates at most one candidate. A rejected candidate also requires rebuilding the previous model values. The trial must improve stationarity, pass the solver's convergence check, satisfy the original rows to the strict feasibility tolerance and preserve or reduce the objective within rounding error. The existing `reduced_gradient_polish_mode=FALLBACK` selects this path. [Stationarity correction](a4sqp_c.c)

| SPANHYD profile, published start | Status | Major iterations in final attempt | Objective | Original violation | Signed stationarity |
| --- | --- | ---: | ---: | ---: | ---: |
| Lagrangian BFGS | Iteration limit | 200 | 617210.214254 | 23.2 | 382191 |
| Exact objective | Acceptable | 45 | 239.738000658319 | 2.27e−13 | 6.80e−7 |
| Exact Lagrangian | Acceptable | 45 | 239.738000658319 | 2.27e−13 | 6.80e−7 |

Both exact profiles reach the same point on the first scaling attempt. Each uses 93 CUTEst objective calls and 47 objective-gradient calls. The previous exact-Lagrangian run used 587 and 294, respectively, and the previous exact-objective run used 35,129 and 17,565. The run uses all 33 balances, the original bounds, a 200-iteration budget and the 1e−5 acceptable threshold. The CUTEst Hessian of every balance is zero. A native ASCEND regression isolates the same failure with two dependent balances and one major iteration. With the preceding solver it misses the solution assertion. With the terminal correction it passes both balances and the solution check. Run `./a4 cutest solver_a4sqp.a4sqp_dependent_balances` to repeat it. [Native regression](../../models/test/a4sqp/dependent_balances.a4c)

Three runs removed one part of the correction at a time. Restoring the old small-step trigger prevented the terminal attempt. Keeping the terminal trigger but removing the dual diagonal, or allowing bound releases according to the estimated multiplier signs, also lost the SPANHYD pass. Each run eventually returned the same stalled BFGS endpoint. Across all 160 problems, both exact profiles and Lagrangian BFGS retained every previously verified pass. [Per-case audits](cutest/results/terminal_correction_160.tsv)

With the CUTEst package hooks installed, the following command selects the exact-Lagrangian benchmark settings. The matrix times prebuilt executables separately from decoding. [Driver setup](cutest/README.md)

```sh
solvers/a4sqp/cutest/run_a4sqp_cutest.py SPANHYD \
  --a4sqp-hessian EXACT_LAGRANGIAN --a4sqp-qp-iteration-limit 2000 \
  --try-lsq AUTO --restoration --reduced-gradient-polish-mode FALLBACK \
  --kkt-convergence --acceptable-iter 5 --acceptable-tol 1e-5 \
  --out /tmp/spanhyd.jsonl --log-dir /tmp/spanhyd-logs
```

### WATER

All 31 variables start at a bound with a maximum balance error of 1,120. In the initial network study, A4SQP's last attempt spent 189 of 200 iterations in restoration. It reports 103 failed QPs, a final trust radius of 0.015625 and a scaled violation of 605. The physical error is 1,047. Tracing HiGHS identifies iteration-limit exits on the failing QPs. Raising the per-QP limit from 2,000 to 10,000 reproduces the same endpoint.

Two independent experiments localize the problem to obtaining a feasible start and then finishing stationarity.

| A4SQP experiment | Original violation | Signed stationarity | Outcome |
| --- | ---: | ---: | --- |
| BFGS, initial radius 100 and maximum 1,000 | 3.6e−13 | 6.98e−5 | Iteration limit, objective 10,549.379468 |
| Same radii, retain the small predicted step | 1.6e−13 | 1.11e−6 | Acceptable in 27 iterations |
| BFGS, start at a feasible point from a zero-cost bounded LP | 3.0e−8 | 2.51e−5 | Iteration limit, objective 10,549.379470 |
| Same LP start, exact curvature with fallback disabled | 2.3e−13 | 4.21e−6 | Acceptable |

The LP uses only the original bounds and balances. It requires no reference flows or nonlinear objective information. Increasing only the maximum radius left the original failure intact. Increasing only the initial radius still left a physical balance error above 100. This makes a bounded linear feasibility solve a specific candidate to investigate for linearly constrained problems with large starting violations.

#### WATER feasibility restart

At the published all-zero start the reservoir balance is `Q0102 + Q01_0 − Q0201 = 1120`. All three flows are nonnegative. With unit variable scales and a maximum trust radius of 100, a single step can supply at most 200. Reaching feasibility requires a largest displacement of **at least 560**. Solving a bounded linear program over all ten balances shows that 560 is attainable. Several shorter steps could in principle reach feasibility. In the baseline the elastic QPs and restoration instead return a physical violation of 1,047 with BFGS and exact Lagrangian curvature.

The eight nonlinear flow costs contain `Q^2.852`, whose Hessian is zero at the supplied start. The former `EXACT_OBJ` fallback tried to reconstruct that Hessian by differencing gradients. A direct CUTEst probe gives a finite gradient at zero and at +1e−6, and NaN at −1e−6, outside the flow bounds. This used to stop the first attempt with `hessian_gradient_probe`.

A4SQP now accepts the supplied zeros. In a matched replay against `0916c2be`, the first attempt reached `stalled_exact_model` after 25 iterations. The feasibility restart still converged in 14 iterations to the same point. The total objective-gradient count rose from 20 to 43 in this case. [Hessian callback contract](../../A4SQP_C_API.md)

In the earlier feasibility study, increasing the initial and maximum radii to 100 and 1,000 gave acceptable convergence in 17 iterations with the supplied zero Hessian. Those radii also worked for Lagrangian BFGS and the exact Lagrangian Hessian. The table below records that study.

The solver now tries a bounded LP on the existing AUTO scaling retry when restoration is enabled. At the original start of the retry it checks whether any equality's linearized target lies outside the largest scaled trust box, taking the direction and remaining room at each bound into account. Only equality-constrained models qualify. The LP minimizes `t` subject to `J d = b − c(x)`, the variable bounds, and `−t ≤ d[i] ≤ t`. The solver evaluates the candidate through the original callbacks and accepts it as a new start only if all original rows meet the strict feasibility tolerance. This matters for nonlinear equalities, where a linearized solution can still have a large physical residual. The LP uses the configured HiGHS time and iteration limits. The restart point can lie outside the SQP trust box. Subsequent SQP steps use the normal trust radii. Setting `restoration=OFF` skips the LP. [Restart and original-equation check](a4sqp_c.c) · [HiGHS LP](a4sqp_qp_highs.c)

| WATER from the SIF start | Status | SQP iterations on successful attempt | Objective | Maximum original violation | Signed stationarity | Objective-gradient calls across attempts |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Lagrangian BFGS | Strict | 26 | 10549.379466957 | 8.53e−14 | 3.46e−8 | 236 |
| Exact objective | Strict | 14 | 10549.379466957 | 1.14e−13 | 8.77e−8 | 22 |
| Exact Lagrangian | Strict | 14 | 10549.379466957 | 1.14e−13 | 8.77e−8 | 220 |

As an independent objective check, every feasible point lies above the tangent plane to this convex objective. Minimizing the tangent plane at the BFGS endpoint over the original box and all ten balances gives a numerical lower bound of 10,549.3794557, within 0.0000113 of the reported value.

An upfront version of the same LP also passed in all three profiles. It used 30, 18 and 18 objective-gradient calls respectively. Applying it on the retry lets the solver try the supplied operating point first, which matters when a nonlinear model has several solutions. A zero-cost LP was also sufficient, but the feasible vertex selected by SciPy/HiGHS needed 106 BFGS or 193 exact-Hessian iterations on the successful attempt. The minimum-displacement objective avoids an arbitrary choice of distant start and yielded faster convergence here.

This path uses the existing `scaleopt=AUTO` retry with solver-managed scaling. The native ASCEND adapter supplies explicit presolve scales and therefore bypasses this retry. The C API regression checks acceptance on a linear equality, rejection on a curved equality, recovery after a failed model callback and an infeasible bounded LP. Run `./a4 cutest solver_a4sqp.a4sqp_feasible_restart` for the regression. To repeat WATER through CUTEst, use the [SPANHYD runner command](#spanhyd-terminal-newton-step) with `WATER` as the problem name and select the desired Hessian profile. [C API regression](../../ascend/solver/test/test_a4sqp.c)

The matched 160-case replay changed only WATER in each profile. Both exact profiles now verify all five network cases. Lagrangian BFGS verifies DALLASS, LSNNODOC and WATER. [Traffic-light matrix](CUTEST_PROGRESS_160.md#problem-outcomes) · [480 audited outcomes](cutest/results/current_160.tsv)

### SLSQP and the dependent balance

The benchmark classifier counts a positive stopping status and violation at most 1e−6 as a constrained SLSQP pass. It checks projected gradient only for unconstrained problems. All three green network cases return `FTOL_REACHED`, which tests change in objective. This explains how SPANHYD can receive a green cell at its starting point. [Classifier](../slsqp/cutest/run_slsqp_cutest.py) · [NLopt stopping codes](https://nlopt.readthedocs.io/en/latest/NLopt_Reference/#successful-termination-positive-return-values)

Omitting just the final dependent equality **from SLSQP** changes its Dallas objectives to −32,393.22428 and −48,198.18547, and WATER to 10,549.37947. All original balances were checked afterwards. The signed stationarity residuals are still 0.00340, 0.00953 and 0.000133 respectively. LSNNODOC goes from roundoff at its starting point to the correct active-bound solution in four evaluations. SPANHYD still returns its start. Rank deficiency explains a substantial part of the SLSQP comparison. LSNNODOC is also a useful control for A4SQP, which solves the original redundant formulation in nine BFGS iterations.

## Native DALLASS model

The reusable model defines node balances from directed endpoints and sums pipe, pump and supply costs. The case file supplies the 46 arcs, 31 nodes, hydraulic data, bounds and SIF start, including reverse flows. It retains the dependent balance. IPOPT limited-memory is the native reference configuration. The self-test checks all 31 balances, the five pump flows and an interior pipe flow. [Network equations](../../models/test/a4sqp/dallas_water_network.a4l) · [DALLASS data and methods](../../models/test/a4sqp/dallass.a4c)

```sh
./a4 run models/test/a4sqp/dallass.a4c
./a4 run models/test/a4sqp/dallass.a4c -r use_a4sqp
./a4 cutest solver_a4sqp.a4sqp_lsnnodoc_solve
```

The first command passes from the SIF start. At the baseline commit the second hit the A4SQP iteration limit and failed the reference-flow check. It passes with the [zero-step change](CUTEST_ZERO_STEP.md). For parity I compared all starts and bounds, then evaluated the original start, CUTEst IPOPT point and a bounded perturbation. The largest absolute objective difference was 1.9e−9, the largest node residual difference was 1.6e−14, and all Jacobian entries matched. The native pipe term uses a 1e−12 flow scale around zero to keep ASCEND's fractional-power derivatives finite. Native gradients differentiate the energy expression, while the SIF supplies separately rounded derivatives. The largest component difference divided by `1 + abs(CUTEst gradient)` was 2.2e−7 across these checks.

## Reproduction and scope

The five-case replay used commit `3e8294d7`, HiGHS 1.15.1, NLopt 2.7.1 and IPOPT 3.11.9. It used predecoded cases, one BLAS thread, a 125-second process guard, the broad-suite 200 major iterations per A4SQP attempt, AUTO row scaling, strict/acceptable tolerances 1e−7/1e−5, and a 2,000-iteration QP limit. IPOPT used exact Hessians and 200 iterations. NLopt had a 200-evaluation budget and relative objective/step tolerances of 1e−8. AUTO scaling and exact-Hessian fallbacks can start a new A4SQP attempt. Iterations and QP/line-search counts here refer to the returned attempt unless stated otherwise. The category counts quoted above come from the historical report.

The local replay bundle is `~/Download/ascend-acop/network-study.tar.gz`. It includes primal vectors, original CUTEst evaluations, the signed-residual audit, file hashes, and a script to rebuild the drivers against the cached CUTEst and SIFDecode sources. After extracting it, run `python3 network-study/recheck.py` to repeat the endpoint audit or `bash network-study/replay.sh /path/to/ascend` to rerun the primary solver comparisons and small-step experiments. The native ASCEND run needs no CUTEst installation.

The Dallas experiments justify testing a stationarity-aware null-step rule across the broader suite. A useful regression would add a constant to an objective and check that A4SQP still takes the same descent step. The present threshold depends on that arbitrary constant. SPANHYD also exposes the separate line-search fallback, and WATER points to feasibility initialization. These five runs establish the effects on this category only.
