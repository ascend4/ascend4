# CANTILVR and automatic constraint scaling

CANTILVR minimizes the weight of a five-section cantilever. Its only constraint is already normalized to one. Starting with all five sizes equal to one violates the constraint by 124. The original CUTEst problem at revision `a0cf1e4a` returns that start with a line-search failure in all four A4SQP Hessian profiles. All four comparator columns in the 160-case report record a pass. [SIF](https://bitbucket.org/optrove/sif/src/HEAD/CANTILVR.SIF) · [Native model](../../models/test/a4sqp/cantilvr.a4c) · [Traffic-light matrix](CUTEST_PROGRESS_160.md#problem-outcomes)

## Why the step is rejected

At the published start, the constraint Jacobian has Euclidean norm 222.51. The first Lagrangian-BFGS attempt uses the AUTO row target of five, giving a row weight of 0.02247. The first full trial cuts the original violation to 58.04, but its Jacobian norm falls to 71.91, so its weight increases to 0.06953. With elastic penalty 100, the merit starts at 278.956. The trial merit is **130.787** using the QP's row weight and **403.939** using the trial point's weight. A4SQP evaluates the latter and rejects the step. The half and quarter steps are rejected too. On the final failed attempt HiGHS solves all 11 QPs and the line search rejects all 11 directions.

The exact-Hessian run also exposes the opposite error. On its first attempt it accepts two steps and puts the first section at its lower bound of 1e-6. At that point the original violation is **1.10e20** and the row weight is **2.33e-26**. Their product is only **2.56e-6**. Checking whether the iterate moved, or whether scaled feasibility improved, misses this failure.

## Retry and independent solution check

The solver now checks feasibility in original units before choosing the weights for its existing AUTO retry. If the line search exhausts its steps, all QPs succeeded, scaled feasibility still exceeds tolerance, and the maximum original violation is at least as large as at the infeasible start, it restarts with unit row weights. The mixed-scale variable-nominal retry still takes precedence when selected. Caller-supplied scales and explicit row-scaling modes retain their existing behavior. [Retry implementation](a4sqp_c.c)

The comparison uses the original SIF and start, 200 major iterations per attempt, 2,000 iterations per QP, strict tolerance 1e-7 and acceptable tolerance 1e-5 for five iterations. Iterations below refer to the successful attempt. Objective and violation use the original equations.

| Hessian profile | Termination | Iterations | Objective | Maximum violation | Signed stationarity |
|---|---|---:|---:|---:|---:|
| Exact Lagrangian | Strict | 11 | 1.3399563517 | 1.99e-8 | 2.73e-9 |
| Lagrangian BFGS | Acceptable | 90 | 1.3399563608 | 1.29e-12 | 2.63e-6 |
| Objective BFGS or exact objective | Acceptable | 183 | 1.3399563339 | 6.06e-8 | 3.55e-6 |

For an independent reference, let the five coefficients be `w = (61, 37, 19, 7, 1)` and `S = sum(w_i^(1/4))`. The active constraint and stationarity give `x_i = S^(1/3) w_i^(1/4)` and minimum weight `0.0624 S^(4/3) = 1.339956360599074`. Convexity on the positive domain makes this a global minimum. All five sizes are interior to their bounds. The table's stationarity values use the optimal nonnegative multiplier for the infinity norm of the original gradient. With `d_i = 3 w_i / x_i^4`, its residual is `0.0624 (max(d) - min(d)) / (max(d) + min(d))`.

The native ASCEND adapter supplies fixed presolve scales. The model now selects `scaleopt 'NONE'` for this already normalized constraint. With the same model equations and self-test, running `./a4 run models/test/a4sqp/cantilvr.a4c` gives all five analytical section sizes to within 9e-8. With the former `ROW_2NORM` and a 2,000-iteration QP cap, the native solve reached its 300-major-iteration limit.

## Alternatives and cost

Holding row weights fixed within each major iteration also solves CANTILVR. Applying that rule on every AUTO retry gained AIRPORT and BATCH as well as CANTILVR with Lagrangian BFGS, but lost the previously verified DISC2 pass. Restricting the fixed-weight experiment to a retry after an exhausted line search recovered DISC2 but left objective BFGS short of a CANTILVR solution after 200 iterations. A separate experiment selected unit row weights solely after failure to take a first step. It recovered CANTILVR for both BFGS profiles but missed the two exact-Hessian profiles, which had accepted steps towards the singularity.

The original-feasibility test also changes the trajectory on CRESC4, CRESC50 and CRESC100. Their retries can now consume the 200-iteration budget and still fail the stationarity audit. Backtracking with a fixed row norm addresses the initial merit comparison on these problems, but their final stationarity remains a separate issue. [Crescent-fit experiments](CUTEST_QO_OO.md#cresc4-cresc50-and-cresc100)

Across all 160 problems, the rebuilt solver adds CANTILVR in each profile and retains every previously verified case. The gains are 107 → 108 for objective BFGS, 120 → 121 for Lagrangian BFGS, 115 → 116 for exact objective and 130 → 131 for exact Lagrangian. For the three crescent fits combined, constraint-Jacobian calls rise from 2,916 to 38,390 with Lagrangian BFGS and from 4,638 to 70,988 with exact Lagrangian. Two existing failures also hit the 30-second cutoff in this run, ACOPP57 with exact objective and DALLASM with objective BFGS. The traffic lights retain those measured outcomes. A paired replay with a 90-second allowance returned identical vectors and constraint-Jacobian call counts for the previous and revised solvers on both cases. [Updated 160-case report](CUTEST_PROGRESS_160.md)

The replay bundle at `~/Download/ascend-acop/cantilvr-study.tar.gz` contains the baseline and rebuilt-solver audits, final vectors, matched driver settings, first-trial trace and matrix inputs. Extract it and run `bash cantilvr-study/replay.sh /path/to/ascend /path/to/decoded-toolkit` for CANTILVR, or set `FULL=1` to run the four profiles over all 160 cases.
