# A4SQP on the ten quadratic-objective, other-constraint CUTEst cases

Include active variable bounds in the existing stationarity correction. From the published starts, this takes the exact-Lagrangian profile from **3/10 to 6/10** verified QO passes and Lagrangian BFGS from **2/10 to 5/10**. Both gain ACOPP14, ACOPP30 and ACOPP57. Exact curvature also retains ACOPR30, DNIEPER and FLT. Historical IPOPT exact and SLSQP classified 8/10 and 7/10 respectively under their own stopping tests. [160-case ledger](CUTEST_PROGRESS_160.md)

## Why active bounds matter

Once a nearly feasible SQP iterate takes a small step but still has a stationarity residual, A4SQP can solve a linearized KKT system. The baseline assembled this system from the Hessian, equality rows and active inequality rows, then projected the trial point onto the variable bounds. This can destroy the linearized balance the correction just solved for. For example, if a balance requires two displacements to sum to zero, clipping one of the two leaves a balance error. Backtracking can then shorten a direction that was already unsuitable. The main HiGHS QP already includes variable bounds. The omission concerns the subsequent stationarity correction. [Correction in the C solver](a4sqp_c.c)

The prototype fixes the displacement of a variable at a lower bound when its Lagrangian gradient is nonnegative, or at an upper bound when that gradient is nonpositive. A fixed variable always qualifies. It uses the existing scaled feasibility tolerance to identify the bound. The prescribed displacement is the gap to the bound, including when that gap is small but nonzero. It substitutes this displacement in the other equations before solving for the free variables. A bound with the opposite gradient sign remains free to release. The existing convergence, backtracking and correction acceptance tests apply.

| Polar case | Exact-Hessian baseline | Exact-Hessian prototype | Objective | Max original violation | Signed stationarity |
| --- | --- | --- | ---: | ---: | ---: |
| ACOPP14 | Iteration limit | Acceptable, 26 iterations | 8081.52632195 | 7.1e-15 | 1.7e-10 |
| ACOPP30 | Iteration limit in matched rerun | Strict, 9 iterations | 576.89242601 | 6.8e-13 | 8.5e-10 |
| ACOPP57 | 30-second timeout | Acceptable, 38 iterations | 41737.78685002 | 7.8e-14 | 3.9e-10 |

Iterations cover the final attempt. CUTEst callback counts cover every scaling and Hessian retry. ACOPP30 used **26** constraint-Jacobian calls with the correction, down from **64,986**. ACOPP14 still needed 49,016, down from 88,664. ACOPP57 needed 11,494. With a 160-second allowance the ACOPP57 control completed in 62 seconds at the iteration limit. The original 30-second ledger also timed out on ACOPP30. On all three polar cases the prototype's exact-Hessian endpoint passes the signed check at activity tolerances from 1e-7 through 1e-5.

## Regression and cost checks

Each entry requires a solver success and an independent check in the original CUTEst units. The audit recomputes the constraints and derivatives and fits equality multipliers and sign-constrained inequality and bound multipliers to minimize infinity-norm stationarity. Maximum violation and stationarity must each be at most 1e-5, with activity tolerance 1e-6. The polar table reports the directly recomputed residual using a tighter LP feasibility tolerance of 1e-9.

| Hessian profile | Verified QO | Verified broad 160 | Jacobian calls on previously verified broad cases | Verified HS64–HS79 |
| --- | ---: | ---: | ---: | ---: |
| Objective BFGS | 1 → 1 | 102 → 107 | 8,772 → 5,920 | 9 → 9 |
| Lagrangian BFGS | 2 → 5 | 109 → 117 | 73,654 → 56,398 | 11 → 11 |
| Exact Lagrangian | 3 → 6 | 120 → 127 | 44,030 → 38,876 | 11 → 11 |

Every previously verified pass remained verified in each profile on both sets. Outside QO, the two BFGS profiles gained DUAL1, DUAL3, DUALC1, DUALC2 and DUALC5. The exact profile gained BATCH, DECONVC, DUAL3 and DUALC2. The corresponding broad **classified** counts were 103 → 108, 111 → 119 and 121 → 128. A fourth broad run with objective BFGS and KKT convergence disabled went from 82 to 84 verified passes, gaining DUAL4 and DUALC1 and retaining all 82. First-order verification permits different local endpoints. Objective BFGS returned a slightly higher objective on ALLINITA (33.28977 → 33.29329), and Lagrangian BFGS did so on ALLINITC (30.48722 → 30.49266).

These results justify taking the bound handling forward as a general change to the stationarity correction. It works with both approximate and exact curvature and adds no tuning parameter. Four separate exact-profile controls enabled the existing second-order correction, disabled Hessian fallback, disabled row scaling, or held the elastic penalty at 100. None added a verified QO pass over the baseline. Tightening the HiGHS tolerance floor alone also failed to recover the polar cases.

## Four remaining QO cases

- **ACOPR14 has a multiplier-estimation issue near the stopping threshold.** After the bound-aware Lagrangian-BFGS run, unscaled violation was 9.1e-15. A4SQP reported stationarity of 1.063e-5 at iteration 200. A sign-constrained infinity-norm fit at exactly that point gave 8.88e-6 at each of three activity tolerances. A terminal multiplier fit is worth testing with the existing acceptable threshold. As a modeling control, fixing the imaginary part of the reference-bus voltage to its starting value of zero let both exact profiles solve. Rechecking the prototype endpoint against the original free-reference model gave violation 3.1e-13 and signed stationarity 9.26e-6. The free-reference exact prototype itself stalled at 0.0398. The fixed-reference run is a separate formulation and contributes no ledger pass.
- **DEMBO7 responds to variable scaling, and the scaling rule matters.** Its 16 variables include fractions and flows in the hundreds. Supplying the finite bound widths as variable nominals to the current Lagrangian-BFGS solver recovered objective 174.787006 in 179 iterations, with original violation 1.1e-8 and signed stationarity 7.2e-9. With the bound-aware prototype, that same choice stalled. The prototype instead passed using nominal values equal to the larger of one and the absolute starting value, reaching objective 174.786999 in 68 iterations. In the exact profile, the starting-value rule produced a reported *strict* success in seven iterations whose original stationarity was 0.155. Engineering nominals merit testing here, with original-unit validation before counting successes.
- **FLETCHER needs a way out of a singular infeasible start.** Its nonlinear equality can be written as 1 − (x₁x₄ − x₂x₃)²/(x₁² + x₂²) = 0. At the all-ones start its residual is one and its entire gradient is zero. The solver moves toward (2, 2, 1, 1), where the same degeneracy persists. A first-order restoration step has no direction from this row. Of twelve single-coordinate perturbations (x₁ or x₃, both signs, magnitudes 1e-4, 0.01 and 0.1), only starting x₁ at 0.9 gave verified exact-profile convergence in either build. The current solver reached objective 11.656854 in 15 iterations there. At the stalled point, adding 0.1 to either x₁ or x₂ gave the same decrease in squared violation (1 to 0.9976). Restarting from the x₂ trial reached a verified solution, while the x₁ trial stalled. A curvature-based restoration step is worth testing, with both branches considered when the feasibility model cannot distinguish them. None of the perturbed starts is counted in the category result.
- **BURKEHAN is infeasible by construction.** Its row requires x² ≤ −1, so its violation is at least one for every real x. A useful improvement here would be a diagnosis of infeasibility. A successful optimization is impossible for the supplied SIF.

See the [FLETCHER study](CUTEST_FLETCHER.md) for the native triangle,
independent controls, IPOPT comparisons and experimental recovery.

## Reproduction

The prototype was built separately against commit `0a4236f8` and HiGHS 1.15.1. All broad comparisons used published starts, AUTO scaling, restoration, fallback reduced-gradient polish, 200 iterations per attempt, 2,000 per QP, and a 30-second guard per prebuilt problem. Strict and acceptable tolerances were 1e-7 and 1e-5 with five acceptable iterations. The three profiles were rerun with both libraries on the same 160 decoded problems.

The local bundle at `~/Download/ascend-acop/qo-study.tar.gz` contains the build and replay scripts, raw endpoints, audits and controls. After extracting it, run `bash qo-study/replay.sh /path/to/ascend`. A second argument can supply an existing decoded CUTEst toolkit. Set `QUICK=1` to exercise ACOPP30 and FLT in all three profiles. The build reuses the cached CUTEst and SIFDecode sources and the local HiGHS installation. Ubuntu supplies gcc, gfortran, meson, ninja-build, python3-numpy and python3-scipy for the build and audit. [Baseline setup](CUTEST_ZERO_STEP.md)

The rebuilt repository solver reproduced the audited final vectors, iteration counts and constraint-Jacobian call counts for ACOPP14, ACOPP30 and ACOPP57 with both exact Lagrangian curvature and Lagrangian BFGS. The A4SQP CUnit suite (`./a4 cutest solver_a4sqp`) reported 33 passes, zero failures and three existing skips. I could not confirm the polar gains through the native models on this build. The stock ACOPP14 port failed during table instantiation, and native trial copies of both cases stopped while resolving endpoint aliases before A4SQP ran. The polar results above come from the CUTEst drivers.
