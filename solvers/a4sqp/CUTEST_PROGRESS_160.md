# CUTEst progress on 160 problems

A4SQP verifies **150/160 with the exact objective Hessian**, **148/160 with the exact Lagrangian Hessian** and **132/160 with Lagrangian BFGS**. The exact-objective profile now covers all 150 problems verified by any of the three profiles. [Jump to the traffic-light matrix](#problem-outcomes) · [Historical profiles](CUTEST_PROFILE_MATRIX_160.md#profile-summary)

The [shared least-squares pre-solve](../../A4SQP.md#least-squares-policy) now finishes AIRCRFTB, BIGGS3, BIGGS5, DECONVB, DEVGLA2B and FBRAIN2LS without an SQP handoff in all three profiles. The study uses `try_lsq=AUTO` to include bounded fits. BIGGS5 takes 16 LM steps, down from 200 plus the SQP solve. DEVGLA2B takes 85 LM steps, up from 36 plus six SQP steps in the exact profiles.

All six fits used less solver CPU time in local paired runs against the first unified pre-solve. For DEVGLA2B with the exact objective Hessian, the median fell from 4.43 ms to 0.55 ms despite the extra iterations. Across these six fits the sum of medians fell from 200 ms to 11 ms in that profile. Each comparison alternated builds, discarded one warm-up per build and used 11 measurements of `cutest_solve_time` per build, excluding setup. These timings cover only the six changed handoffs.

Ten of the 480 runs moved from acceptable to strict success. The verified sets are unchanged. BA-L1LS takes one more LM step and reaches the strict tolerance of 10⁻⁷. CERI651ALS, ENSOLS and GAUSS1LS still finish between 10⁻⁷ and 10⁻⁵ in all three profiles. Both exact runs of DMN37143LS exceeded the 30-second limit. With extra time they reproduced the previous iteration-limited points. The matrix retains the timeouts.

The [complementarity checks](benchmarks/README.md#phase-disappearance) preserved the verified sets in a replay of all 480 A4SQP runs against `84013e28`. DEMBO7 moved from strict to acceptable success in all three profiles. DIPIGRI did so with the objective Hessian alone. In that profile ELATTAR now reaches the iteration limit instead of reporting an unverified success. Both exact profiles still time out on DMN37143LS.

At `4ec9d041` the sets of classified and verified passes were unchanged in all three profiles. Six cells reflect the earlier change in `162e60c1` to return a better point after unsuccessful retries. In both Lagrangian profiles, ERRINBAR now reports an iteration limit with a stationarity residual above tolerance. SPANHYD with Lagrangian BFGS now reports a line-search failure. The `P` markers for AVION2, DNIEPER and ERRINBAR reflect polishing in the returned attempt. [How A4SQP selects a point](TERMINATION_DIAGNOSTICS.md#returning-an-earlier-point-after-unsuccessful-retries)

CRESC4, CRESC50 and CRESC100 reach verified strict success in all three A4SQP profiles. The default feasibility fallback activates after the first line search fails at an infeasible start. [Crescent recovery results](CUTEST_QO_OO.md#restricted-feasibility-recovery-after-a-failed-first-line-search) · [Per-case audit results](cutest/results/current_160.tsv)

## What derivative information does the solver use?

Accepting a supplied zero objective Hessian reduced `EXACT_OBJ` objective-gradient calls from 110,638 to 36,293 (67.2%) across 159 completed pairs against `0916c2be`. All returned the same status, primal vector and objective. Calls fell on 22 problems, including FEEDLOC (34,225 to 197), and rose only on [WATER](CUTEST_NETWORK_CONSTRAINTS.md#water-feasibility-restart). DMN37143LS timed out in both builds. DMN15103LS was repeated in isolation in both builds after a timeout under concurrent load. All three profiles retained their classified and verified outcomes. [Why the fallback existed and what it cost in ASCEND](benchmarks/README.md#cost-of-a-zero-objective-hessian)

Deferring trial derivatives in `4ec9d041` reduced CUTEst's reported objective gradient evaluations by 47.6% and constraint Jacobian evaluations by 17.8% across 464 paired runs against `162e60c1`. Each pair returned the same status, primal vector, objective and iteration count. The comparison covers all 160 Lagrangian BFGS runs and the 152 non-diffraction runs in each exact profile. The full replay also includes 16 exact-profile diffraction runs. Fourteen returned directly from least squares and both DMN37143LS runs timed out at 30 seconds.

All three A4SQP columns use analytical first derivatives and the same automatic least-squares policy (`--try-lsq AUTO`) on every problem. The columns differ in access to second derivatives. Both exact profiles can discover affine variables in eligible least-squares fits. The first-derivative profile can use the residual Jacobian and runs Levenberg–Marquardt without a Hessian probe. [CUTEst driver](cutest/a4sqp_main.c) · [Automatic discovery](CUTEST_DIAMON.md#blind-cutest-fallback-and-memory-limits)

| Hessian information used | A4SQP classified / verified | IPOPT classified |
| --- | ---: | ---: |
| First derivatives only, quasi-Newton curvature | 134 / **132** | **130** (limited-memory) |
| Objective and constraint Hessians available | 149 / **148** | **138** (exact) |
| Objective Hessian only | 151 / **150** | — |

SLSQP classified 96 passes and CONOPT 99. *Classified* means the benchmark accepted the solver’s outcome. *Verified* also requires original-unit violation and a sign-constrained stationarity residual both at most 1e-5, with activity tolerance 1e-6. The comparator runs have their own stopping rules and used a 30-second limit including setup. Current A4SQP runs allow 30 seconds per prebuilt problem, 200 major iterations per attempt and 2,000 iterations per QP. [Benchmark contract](CUTEST_PROFILE_MATRIX_160.md#benchmark-contract) · [Audit method](CUTEST_QO.md#regression-and-cost-checks)

## Do the same problems pass?

- **A4SQP, approximate versus exact.** Exact Lagrangian curvature adds 16 verified cases over Lagrangian BFGS, including SPANHYD and six CUTEst diffraction cases. [Network results](CUTEST_NETWORK_CONSTRAINTS.md#spanhyd-terminal-newton-step)
- **A4SQP, choice of approximation.** In the matched row-retry runs, objective BFGS verified 108, with 107 in common with Lagrangian BFGS. Switching to Lagrangian BFGS gained fourteen and lost BT12. All 84 verified passes with KKT convergence disabled also pass with it enabled in objective BFGS. [BFGS study](CUTEST_BFGS_SECANT_EXPERIMENT.md)
- **A4SQP, partial Hessian.** The two exact profiles share 148 verified passes. CSFI1 and DIXCHLNG also verify with the objective Hessian alone. Earlier constraint-curvature recovery added 16 verified passes to that profile, including all five ACOP cases. ELATTAR’s previous strict result violated MF51 by 198.87 in original units. With the complementarity check, the maximum violation falls to 3.62e-7. The signed stationarity residual of 0.57 still exceeds 1e-5. [Exact-objective recovery](cutest/README.md#constrained-exact-objective-recovery)
- **IPOPT.** The two modes share 124 classified passes. Exact adds fourteen. Only limited-memory passes CERI651BLS, CRESC4, DISCS, DJTL, ELATTAR and EQC. Together the modes cover 144 distinct problems. [Per-problem outcomes](CUTEST_PROFILE_MATRIX_160.md#problem-outcomes)

ELATTAR is the only problem with a classified pass in an earlier A4SQP profile and none in the three current profiles. The historical columns remain useful for tracing when a particular solver configuration gained or lost a case. [Profile history](CUTEST_PROFILE_MATRIX_160.md#profile-summary)

## Category Summary

Counts below are classified passes. For QO (quadratic objective, other constraints), Lagrangian BFGS passes 7/10 and the exact-Lagrangian profile adds DNIEPER for 8/10. Both gained ACOPR14 and DEMBO7 with the revised solver. [QO case study](CUTEST_QO.md) · [QO and OO convergence experiments](CUTEST_QO_OO.md)

CANTILVR passes in all three displayed profiles. Lagrangian BFGS and the exact Lagrangian Hessian each pass 11/14 in LO (linear objective, other constraints). [CANTILVR and row scaling](CUTEST_CANTILVR.md)

All three A4SQP profiles now pass WATER. Both exact profiles solve all five ON network problems, and Lagrangian BFGS solves three. The two exact profiles also verify six of the eight DIAMON/DMN names in SU, representing four distinct diffraction fits. [WATER feasibility restart](CUTEST_NETWORK_CONSTRAINTS.md#water-feasibility-restart) · [SPANHYD convergence](CUTEST_NETWORK_CONSTRAINTS.md#spanhyd-terminal-newton-step) · [Diffraction results](CUTEST_DIAMON.md#blind-cutest-fallback-and-memory-limits)

All three A4SQP profiles verify BROWNDEN and DJTL. Both exact profiles also gain CHWIRUT1LS and GAUSS2LS. BFGS gains ALLINIT with the bounded gradient fallback. [BROWNDEN line-search study](CUTEST_ZERO_STEP.md#brownden-at-objective-roundoff)

AIRPORT now verifies in all three profiles. Its infeasible start has zero objective gradient. An initial feasibility step lets BFGS reach the optimum and halves the iterations required with exact Lagrangian curvature. [AIRPORT study and native model](CUTEST_AIRPORT.md)

| Cat | Meaning | Problems | A4SQP Lag BFGS | A4SQP exact obj | A4SQP exact Lagr | IPOPT L-BFGS | IPOPT exact | SLSQP | CONOPT |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Total | All categories | 160 | 134/160 | 151/160 | 149/160 | 130/160 | 138/160 | 96/160 | 99/160 |
| SU | sum-of-squares objective; unconstrained | 51 | 39/51 | 48/51 | 48/51 | 34/51 | 39/51 | 21/51 | 37/51 |
| OU | other objective; unconstrained | 6 | 6/6 | 6/6 | 6/6 | 6/6 | 5/6 | 2/6 | 5/6 |
| SX | sum-of-squares objective; fixed variables only | 5 | 5/5 | 5/5 | 5/5 | 4/5 | 5/5 | 4/5 | 4/5 |
| OX | other objective; fixed variables only | 1 | 1/1 | 1/1 | 1/1 | 1/1 | 1/1 | 1/1 | 1/1 |
| SB | sum-of-squares objective; bound constraints only | 9 | 9/9 | 9/9 | 9/9 | 7/9 | 8/9 | 6/9 | 9/9 |
| OB | other objective; bound constraints only | 5 | 5/5 | 5/5 | 5/5 | 5/5 | 5/5 | 4/5 | 5/5 |
| QB | quadratic objective; bound constraints only | 3 | 3/3 | 3/3 | 3/3 | 3/3 | 3/3 | 2/3 | 3/3 |
| SL | sum-of-squares objective; linear constraints | 3 | 3/3 | 3/3 | 3/3 | 2/3 | 3/3 | 2/3 | 0/3 |
| OL | other objective; linear constraints | 4 | 3/4 | 3/4 | 3/4 | 3/4 | 2/4 | 2/4 | 1/4 |
| QL | quadratic objective; linear constraints | 12 | 12/12 | 12/12 | 12/12 | 11/12 | 12/12 | 6/12 | 7/12 |
| LL | linear objective; linear constraints | 4 | 4/4 | 4/4 | 4/4 | 4/4 | 4/4 | 4/4 | 2/4 |
| SQ | sum-of-squares objective; quadratic constraints | 2 | 1/2 | 2/2 | 2/2 | 1/2 | 2/2 | 1/2 | 0/2 |
| OQ | other objective; quadratic constraints | 1 | 1/1 | 1/1 | 1/1 | 1/1 | 1/1 | 1/1 | 0/1 |
| QQ | quadratic objective; quadratic constraints | 6 | 5/6 | 6/6 | 6/6 | 6/6 | 6/6 | 5/6 | 5/6 |
| LQ | linear objective; quadratic constraints | 7 | 6/7 | 6/7 | 6/7 | 7/7 | 6/7 | 4/7 | 5/7 |
| ON | other objective; network constraints | 5 | 3/5 | 5/5 | 5/5 | 4/5 | 5/5 | 3/5 | 1/5 |
| LN | linear objective; network constraints | 1 | 1/1 | 1/1 | 1/1 | 1/1 | 1/1 | 1/1 | 1/1 |
| SO | sum-of-squares objective; other constraints | 1 | 0/1 | 1/1 | 0/1 | 1/1 | 1/1 | 0/1 | 1/1 |
| OO | other objective; other constraints | 10 | 9/10 | 10/10 | 10/10 | 8/10 | 8/10 | 7/10 | 3/10 |
| QO | quadratic objective; other constraints | 10 | 7/10 | 8/10 | 8/10 | 7/10 | 8/10 | 7/10 | 0/10 |
| LO | linear objective; other constraints | 14 | 11/14 | 12/14 | 11/14 | 14/14 | 13/14 | 13/14 | 9/14 |

## Problem Outcomes

🟢 indicates a classified pass, 🟠 a near or suspect result, and 🔴 a failure or driver error. The number identifies the outcome. An `L` suffix marks use of the least-squares solver and `P` marks an accepted reduced-gradient polish step. Native ASCEND models are linked beside their SIFs where available. [Outcome key](#outcome-key) · [All profile columns](CUTEST_PROFILE_MATRIX_160.md#problem-outcomes)

| Problem | Cat | Class | n | m | A4SQP Lag BFGS | A4SQP exact obj | A4SQP exact Lagr | IPOPT L-BFGS | IPOPT exact | SLSQP | CONOPT |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| [BA-L1LS](https://github.com/ralna/SIF/blob/master/BA-L1LS.SIF) | SU | SUR2-MN-57-0 | 57 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🔴16 | 🟢1 |
| [BA-L1SPLS](https://github.com/ralna/SIF/blob/master/BA-L1SPLS.SIF) | SU | SUR2-MN-57-0 | 57 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🔴16 | 🟢1 |
| [BARD](https://github.com/ralna/SIF/blob/master/BARD.SIF) | SU | SUR2-AN-3-0 | 3 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BEALE](https://github.com/ralna/SIF/blob/master/BEALE.SIF) | SU | SUR2-AN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BENNETT5LS](https://github.com/ralna/SIF/blob/master/BENNETT5LS.SIF) | SU | SUR2-MN-3-0 | 3 | 0 | 🔴9 | 🟢1 | 🟢1 | 🟠3 | 🟠3 | 🟢1 | 🟢1 |
| [BIGGS6](https://github.com/ralna/SIF/blob/master/BIGGS6.SIF) | SU | SUR2-AN-6-0 | 6 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BOX3](https://github.com/ralna/SIF/blob/master/BOX3.SIF) | SU | SUR2-AN-3-0 | 3 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BOXBODLS](https://github.com/ralna/SIF/blob/master/BOXBODLS.SIF) | SU | SUR2-MN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BROWNBS](https://github.com/ralna/SIF/blob/master/BROWNBS.SIF) [(a4c)](../../models/test/a4sqp/brownbs.a4c) | SU | SUR2-AN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [BROWNDEN](https://github.com/ralna/SIF/blob/master/BROWNDEN.SIF) [(a4c)](../../models/test/a4sqp/brownden.a4c) | SU | SUR2-AN-4-0 | 4 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [CERI651ALS](https://github.com/ralna/SIF/blob/master/CERI651ALS.SIF) [(a4c)](../../models/test/a4sqp/ceri651als.a4c) | SU | SUR2-MN-7-0 | 7 | 0 | 🟢2L | 🟢2L | 🟢2L | 🔴15 | 🟠3 | 🟠6 | 🔴7 |
| [CERI651BLS](https://github.com/ralna/SIF/blob/master/CERI651BLS.SIF) | SU | SUR2-MN-7-0 | 7 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟠3 | 🟠6 | 🔴7 |
| [CERI651CLS](https://github.com/ralna/SIF/blob/master/CERI651CLS.SIF) | SU | SUR2-MN-7-0 | 7 | 0 | 🟢1L | 🟢1L | 🟢1L | 🔴15 | 🟢1 | 🟠6 | 🔴7 |
| [CERI651DLS](https://github.com/ralna/SIF/blob/master/CERI651DLS.SIF) | SU | SUR2-MN-7-0 | 7 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟠6 | 🔴7 |
| [CERI651ELS](https://github.com/ralna/SIF/blob/master/CERI651ELS.SIF) | SU | SUR2-MN-7-0 | 7 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟠6 | 🔴7 |
| [CHWIRUT1LS](https://github.com/ralna/SIF/blob/master/CHWIRUT1LS.SIF) | SU | SUR2-MN-3-0 | 3 | 0 | 🔴9 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [CHWIRUT2LS](https://github.com/ralna/SIF/blob/master/CHWIRUT2LS.SIF) | SU | SUR2-MN-3-0 | 3 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [CLUSTERLS](https://github.com/ralna/SIF/blob/master/CLUSTERLS.SIF) | SU | SUR2-AN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [COATING](https://github.com/ralna/SIF/blob/master/COATING.SIF) | SU | SUR2-MN-134-0 | 134 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟠3 | 🟢1 | 🔴16 | 🟢1 |
| [COOLHANSLS](https://github.com/ralna/SIF/blob/master/COOLHANSLS.SIF) | SU | SUR2-RN-9-0 | 9 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟠3 | 🟢1 | 🔴16 | 🟢1 |
| [CUBE](https://github.com/ralna/SIF/blob/master/CUBE.SIF) | SU | SUR2-AN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DANIWOODLS](https://github.com/ralna/SIF/blob/master/DANIWOODLS.SIF) | SU | SUR2-MN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DANWOODLS](https://github.com/ralna/SIF/blob/master/DANWOODLS.SIF) | SU | SUR2-MN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DENSCHNB](https://github.com/ralna/SIF/blob/master/DENSCHNB.SIF) | SU | SUR2-AN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DENSCHNC](https://github.com/ralna/SIF/blob/master/DENSCHNC.SIF) | SU | SUR2-AN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DENSCHND](https://github.com/ralna/SIF/blob/master/DENSCHND.SIF) | SU | SUR2-AN-3-0 | 3 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢2 | 🟢2 | 🔴16 | 🟢1 |
| [DENSCHNE](https://github.com/ralna/SIF/blob/master/DENSCHNE.SIF) | SU | SUR2-AN-3-0 | 3 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DENSCHNF](https://github.com/ralna/SIF/blob/master/DENSCHNF.SIF) | SU | SUR2-AY-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DEVGLA1](https://github.com/ralna/SIF/blob/master/DEVGLA1.SIF) | SU | SUR2-MN-4-0 | 4 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DEVGLA2](https://github.com/ralna/SIF/blob/master/DEVGLA2.SIF) | SU | SUR2-MN-5-0 | 5 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟠3 | 🟢1 | 🔴16 | 🟢1 |
| [DIAMON2DLS](https://github.com/ralna/SIF/blob/master/DIAMON2DLS.SIF) [(a4c)](../../models/test/a4sqp/diamon2dls.a4c) | SU | SUR2-MN-66-0 | 66 | 0 | 🔴7 | 🟢2L | 🟢2L | 🟠3 | 🔴12 | 🔴16 | 🔴12 |
| [DIAMON3DLS](https://github.com/ralna/SIF/blob/master/DIAMON3DLS.SIF) | SU | SUR2-MN-99-0 | 99 | 0 | 🔴7 | 🟢2L | 🟢2L | 🔴12 | 🔴12 | 🔴12 | 🔴12 |
| [DMN15102LS](https://github.com/ralna/SIF/blob/master/DMN15102LS.SIF) | SU | SUR2-MN-66-0 | 66 | 0 | 🔴7 | 🟢2L | 🟢2L | 🟠3 | 🔴12 | 🔴16 | 🔴12 |
| [DMN15103LS](https://github.com/ralna/SIF/blob/master/DMN15103LS.SIF) | SU | SUR2-MN-99-0 | 99 | 0 | 🔴7 | 🟢2L | 🟢2L | 🟠3 | 🔴12 | 🔴16 | 🔴12 |
| [DMN15332LS](https://github.com/ralna/SIF/blob/master/DMN15332LS.SIF) | SU | SUR2-MN-66-0 | 66 | 0 | 🔴7 | 🟢2L | 🟢2L | 🟠3 | 🔴12 | 🔴16 | 🔴12 |
| [DMN15333LS](https://github.com/ralna/SIF/blob/master/DMN15333LS.SIF) | SU | SUR2-MN-99-0 | 99 | 0 | 🔴7 | 🟢2L | 🟢2L | 🔴12 | 🔴12 | 🔴12 | 🔴12 |
| [DMN37142LS](https://github.com/ralna/SIF/blob/master/DMN37142LS.SIF) | SU | SUR2-MN-66-0 | 66 | 0 | 🔴7 | 🔴7L | 🔴7L | 🟠3 | 🔴12 | 🔴16 | 🔴12 |
| [DMN37143LS](https://github.com/ralna/SIF/blob/master/DMN37143LS.SIF) | SU | SUR2-MN-99-0 | 99 | 0 | 🔴7 | 🔴12 | 🔴12 | 🔴12 | 🔴12 | 🔴16 | 🔴12 |
| [ECKERLE4LS](https://github.com/ralna/SIF/blob/master/ECKERLE4LS.SIF) | SU | SUR2-MN-3-0 | 3 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [EGGCRATE](https://github.com/ralna/SIF/blob/master/EGGCRATE.SIF) | SU | SUR2-MN-4-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [ELATVIDU](https://github.com/ralna/SIF/blob/master/ELATVIDU.SIF) | SU | SUR2-MN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [ENGVAL2](https://github.com/ralna/SIF/blob/master/ENGVAL2.SIF) | SU | SUR2-AN-3-0 | 3 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [ENSOLS](https://github.com/ralna/SIF/blob/master/ENSOLS.SIF) | SU | SUR2-MN-9-0 | 9 | 0 | 🟢2L | 🟢2L | 🟢2L | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [EXP2](https://github.com/ralna/SIF/blob/master/EXP2.SIF) | SU | SUR2-MN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [EXPFIT](https://github.com/ralna/SIF/blob/master/EXPFIT.SIF) | SU | SUR2-AN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [FBRAIN3LS](https://github.com/ralna/SIF/blob/master/FBRAIN3LS.SIF) | SU | SUR2-AN-6-0 | 6 | 0 | 🔴7 | 🔴7 | 🔴7 | 🟠3 | 🟠3 | 🔴16 | 🔴7 |
| [GAUSS1LS](https://github.com/ralna/SIF/blob/master/GAUSS1LS.SIF) | SU | SUR2-MN-8-0 | 8 | 0 | 🟢2L | 🟢2L | 🟢2L | 🟠3 | 🟢1 | 🟠6 | 🟢1 |
| [GAUSS2LS](https://github.com/ralna/SIF/blob/master/GAUSS2LS.SIF) | SU | SUR2-MN-8-0 | 8 | 0 | 🔴9 | 🟢1 | 🟢1 | 🔴15 | 🟢1 | 🟠6 | 🟢1 |
| [GAUSS3LS](https://github.com/ralna/SIF/blob/master/GAUSS3LS.SIF) | SU | SUR2-MN-8-0 | 8 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [GAUSSIAN](https://github.com/ralna/SIF/blob/master/GAUSSIAN.SIF) | SU | SUR2-AN-3-0 | 3 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [GBRAINLS](https://github.com/ralna/SIF/blob/master/GBRAINLS.SIF) | SU | SUR2-MN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [AKIVA](https://github.com/ralna/SIF/blob/master/AKIVA.SIF) [(a4c)](../../models/test/a4sqp/akiva.a4c) | OU | OUR2-AN-2-0 | 2 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [ALLINITU](https://github.com/ralna/SIF/blob/master/ALLINITU.SIF) | OU | OUR2-AY-4-0 | 4 | 0 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [BRKMCC](https://github.com/ralna/SIF/blob/master/BRKMCC.SIF) | OU | OUR2-AN-2-0 | 2 | 0 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [CLIFF](https://github.com/ralna/SIF/blob/master/CLIFF.SIF) | OU | OUR2-AN-2-0 | 2 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢2 | 🟢1 | 🟠6 | 🟢1 |
| [DENSCHNA](https://github.com/ralna/SIF/blob/master/DENSCHNA.SIF) | OU | OUR2-AN-2-0 | 2 | 0 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DJTL](https://github.com/ralna/SIF/blob/master/DJTL.SIF) | OU | OUR2-AN-2-0 | 2 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟠3 | 🔴16 | 🔴7 |
| [AIRCRFTB](https://github.com/ralna/SIF/blob/master/AIRCRFTB.SIF) | SX | SXR2-RN-8-0 | 8 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BIGGS3](https://github.com/ralna/SIF/blob/master/BIGGS3.SIF) | SX | SXR2-AN-6-0 | 6 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BIGGS5](https://github.com/ralna/SIF/blob/master/BIGGS5.SIF) | SX | SXR2-AN-6-0 | 6 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BOX2](https://github.com/ralna/SIF/blob/master/BOX2.SIF) | SX | SXR2-AN-3-0 | 3 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DECONVU](https://github.com/ralna/SIF/blob/master/DECONVU.SIF) | SX | SXR2-MN-61-0 | 63 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟠3 | 🟢1 | 🔴16 | 🔴11 |
| [MINSURF](https://github.com/ralna/SIF/blob/master/MINSURF.SIF) | OX | OXR2-MY-64-0 | 64 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [3PK](https://github.com/ralna/SIF/blob/master/3PK.SIF) | SB | SBR2-MN-30-0 | 30 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟠3 | 🟢1 | 🟠6 | 🟢1 |
| [DECONVB](https://github.com/ralna/SIF/blob/master/DECONVB.SIF) | SB | SBR2-MN-61-0 | 63 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟠3 | 🟠3 | 🟢1 | 🟢1 |
| [DEVGLA1B](https://github.com/ralna/SIF/blob/master/DEVGLA1B.SIF) | SB | SBR2-MN-4-0 | 4 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DEVGLA2B](https://github.com/ralna/SIF/blob/master/DEVGLA2B.SIF) | SB | SBR2-MN-5-0 | 5 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [EGGCRATEB](https://github.com/ralna/SIF/blob/master/EGGCRATEB.SIF) | SB | SBR2-MN-4-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [ELATVIDUB](https://github.com/ralna/SIF/blob/master/ELATVIDUB.SIF) | SB | SBR2-MN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [EXP2B](https://github.com/ralna/SIF/blob/master/EXP2B.SIF) | SB | SBR2-MN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [FBRAIN2LS](https://github.com/ralna/SIF/blob/master/FBRAIN2LS.SIF) | SB | SBR2-AN-4-0 | 4 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [FBRAINLS](https://github.com/ralna/SIF/blob/master/FBRAINLS.SIF) | SB | SBR2-AN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [ALLINIT](https://github.com/ralna/SIF/blob/master/ALLINIT.SIF) | OB | OBR2-AY-4-0 | 4 | 0 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BRANIN](https://github.com/ralna/SIF/blob/master/BRANIN.SIF) | OB | OBR2-AN-2-0 | 2 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [CAMEL6](https://github.com/ralna/SIF/blob/master/CAMEL6.SIF) | OB | OBR2-AN-2-0 | 2 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DGOSPEC](https://github.com/ralna/SIF/blob/master/DGOSPEC.SIF) [(a4c)](../../models/test/a4sqp/dgospec.a4c) | OB | OBR2-AN-3-0 | 3 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [EG1](https://github.com/ralna/SIF/blob/master/EG1.SIF) | OB | OBR2-AY-3-0 | 3 | 0 | 🟢1 | 🟢2 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BQP1VAR](https://github.com/ralna/SIF/blob/master/BQP1VAR.SIF) [(a4c)](../../models/test/a4sqp/bqp1var.a4c) | QB | QBR2-AN-1-0 | 1 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BQPGABIM](https://github.com/ralna/SIF/blob/master/BQPGABIM.SIF) | QB | QBR2-AN-50-0 | 50 | 0 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [BQPGASIM](https://github.com/ralna/SIF/blob/master/BQPGASIM.SIF) | QB | QBR2-AN-50-0 | 50 | 0 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [ANTWERP](https://github.com/ralna/SIF/blob/master/ANTWERP.SIF) | SL | SLR2-RN-27-8 | 27 | 10 | 🟢2 | 🟢2 | 🟢2 | 🟠3 | 🟢2 | 🔴20 | 🔴11 |
| [BT3](https://github.com/ralna/SIF/blob/master/BT3.SIF) | SL | SLR2-AY-5-3 | 5 | 3 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [FCCU](https://github.com/ralna/SIF/blob/master/FCCU.SIF) | SL | SLR2-MN-19-8 | 19 | 8 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴8 |
| [AVION2](https://github.com/ralna/SIF/blob/master/AVION2.SIF) | OL | OLR2-RN-49-15 | 49 | 15 | 🔴7 | 🔴7P | 🔴7P | 🟠3 | 🟠3 | 🔴21 | 🔴8 |
| [EQC](https://github.com/ralna/SIF/blob/master/EQC.SIF) | OL | OLR2-MY-9-3 | 9 | 3 | 🟢1 | 🟢1 | 🟢1 | 🟢2 | 🔴15 | 🔴20 | 🟢1 |
| [EXPFITA](https://github.com/ralna/SIF/blob/master/EXPFITA.SIF) | OL | OLR2-AN-5-22 | 5 | 22 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴7 |
| [EXPFITB](https://github.com/ralna/SIF/blob/master/EXPFITB.SIF) | OL | OLR2-AN-5-102 | 5 | 102 | 🟢1P | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴7 |
| [AVGASA](https://github.com/ralna/SIF/blob/master/AVGASA.SIF) [(a4c)](../../models/test/a4sqp/avgasa.a4c) | QL | QLR2-AN-8-10 | 8 | 10 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴7 |
| [AVGASB](https://github.com/ralna/SIF/blob/master/AVGASB.SIF) [(a4c)](../../models/test/a4sqp/avgasb.a4c) | QL | QLR2-AN-8-10 | 8 | 10 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴7 |
| [BIGGSC4](https://github.com/ralna/SIF/blob/master/BIGGSC4.SIF) | QL | QLR2-AN-4-7 | 4 | 7 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴7 |
| [DUAL1](https://github.com/ralna/SIF/blob/master/DUAL1.SIF) | QL | QLR2-MN-85-1 | 85 | 1 | 🟢2 | 🟢1 | 🟢1 | 🟠3 | 🟢1 | 🔴16 | 🟢1 |
| [DUAL2](https://github.com/ralna/SIF/blob/master/DUAL2.SIF) | QL | QLR2-MN-96-1 | 96 | 1 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴16 | 🟢1 |
| [DUAL3](https://github.com/ralna/SIF/blob/master/DUAL3.SIF) | QL | QLR2-MN-111-1 | 111 | 1 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴16 | 🟢1 |
| [DUAL4](https://github.com/ralna/SIF/blob/master/DUAL4.SIF) | QL | QLR2-MN-75-1 | 75 | 1 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴16 | 🟢1 |
| [DUALC1](https://github.com/ralna/SIF/blob/master/DUALC1.SIF) | QL | QLR2-MN-9-215 | 9 | 215 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴18 | 🟢1 |
| [DUALC2](https://github.com/ralna/SIF/blob/master/DUALC2.SIF) | QL | QLR2-MN-7-229 | 7 | 229 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴18 | 🟢1 |
| [DUALC5](https://github.com/ralna/SIF/blob/master/DUALC5.SIF) | QL | QLR2-MN-8-278 | 8 | 278 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [GENHS28](https://github.com/ralna/SIF/blob/master/GENHS28.SIF) | QL | QLR2-AY-10-8 | 10 | 8 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴8 |
| [GMNCASE1](https://github.com/ralna/SIF/blob/master/GMNCASE1.SIF) | QL | QLR2-AN-175-300 | 175 | 300 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [DEGENLPA](https://github.com/ralna/SIF/blob/master/DEGENLPA.SIF) | LL | LLR2-AN-20-15 | 20 | 15 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [DEGENLPB](https://github.com/ralna/SIF/blob/master/DEGENLPB.SIF) [(a4c)](../../models/test/a4sqp/degenlpb.a4c) | LL | LLR2-AN-20-15 | 20 | 15 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [EXTRASIM](https://github.com/ralna/SIF/blob/master/EXTRASIM.SIF) | LL | LLR2-AN-2-1 | 2 | 1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [GOFFIN](https://github.com/ralna/SIF/blob/master/GOFFIN.SIF) | LL | LLR2-AN-51-50 | 51 | 50 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [AIRPORT](https://github.com/ralna/SIF/blob/master/AIRPORT.SIF) [(a4c)](../../models/test/a4sqp/airport.a4c) | SQ | SQR2-MN-84-42 | 84 | 42 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴16 | 🔴11 |
| [DECONVC](https://github.com/ralna/SIF/blob/master/DECONVC.SIF) | SQ | SQR2-MN-61-1 | 63 | 1 | 🔴7 | 🟢2 | 🟢2 | 🟠3 | 🟢1 | 🟢1 | 🔴11 |
| [BT7](https://github.com/ralna/SIF/blob/master/BT7.SIF) | OQ | OQR2-AN-5-3 | 5 | 3 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [BT1](https://github.com/ralna/SIF/blob/master/BT1.SIF) | QQ | QQR2-AN-2-1 | 2 | 1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴16 | 🟢1 |
| [BT12](https://github.com/ralna/SIF/blob/master/BT12.SIF) | QQ | QQR2-AN-5-3 | 5 | 3 | 🔴8 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [BT2](https://github.com/ralna/SIF/blob/master/BT2.SIF) [(a4c)](../../models/test/a4sqp/bt2.a4c) | QQ | QQR2-AY-3-1 | 3 | 1 | 🟢1P | 🟢1 | 🟢1P | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BT4](https://github.com/ralna/SIF/blob/master/BT4.SIF) [(a4c)](../../models/test/a4sqp/bt4.a4c) | QQ | QQR2-AN-3-2 | 3 | 2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BT5](https://github.com/ralna/SIF/blob/master/BT5.SIF) [(a4c)](../../models/test/a4sqp/bt5.a4c) | QQ | QQR2-AN-3-2 | 3 | 2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BT8](https://github.com/ralna/SIF/blob/master/BT8.SIF) [(a4c)](../../models/test/a4sqp/bt8.a4c) | QQ | QQR2-AN-5-2 | 5 | 2 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BT13](https://github.com/ralna/SIF/blob/master/BT13.SIF) [(a4c)](../../models/test/a4sqp/bt13.a4c) | LQ | LQR2-AY-5-1 | 5 | 1 | 🟢1 | 🟢1 | 🟢1 | 🟢2 | 🟢1 | 🔴21 | 🟢1 |
| [BYRDSPHR](https://github.com/ralna/SIF/blob/master/BYRDSPHR.SIF) | LQ | LQR2-AN-3-2 | 3 | 2 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴21 | 🟢1 |
| [CONGIGMZ](https://github.com/ralna/SIF/blob/master/CONGIGMZ.SIF) | LQ | LQR2-AN-3-5 | 3 | 5 | 🟢1P | 🟢1P | 🟢1P | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DEMYMALO](https://github.com/ralna/SIF/blob/master/DEMYMALO.SIF) | LQ | LQR2-AN-3-3 | 3 | 3 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DISC2](https://github.com/ralna/SIF/blob/master/DISC2.SIF) [(a4c)](../../models/test/a4sqp/disc2.a4c) | LQ | LQR2-MY-29-23 | 29 | 23 | 🟢2P | 🟢2P | 🟢2P | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [DISCS](https://github.com/ralna/SIF/blob/master/DISCS.SIF) | LQ | LQR2-MY-36-66 | 36 | 66 | 🔴9 | 🔴8 | 🔴9 | 🟢1 | 🔴8 | 🔴18 | 🔴8 |
| [GIGOMEZ1](https://github.com/ralna/SIF/blob/master/GIGOMEZ1.SIF) | LQ | LQR2-AN-3-3 | 3 | 3 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DALLASM](https://github.com/ralna/SIF/blob/master/DALLASM.SIF) | ON | ONR2-MN-196-151 | 196 | 151 | 🔴7 | 🟢1 | 🟢1 | 🟢2 | 🟢1 | 🔴21 | 🔴11 |
| [DALLASS](https://github.com/ralna/SIF/blob/master/DALLASS.SIF) [(a4c)](../../models/test/a4sqp/dallass.a4c) | ON | ONR2-MN-46-31 | 46 | 31 | 🟢1 | 🟢1 | 🟢1 | 🟠3 | 🟢1 | 🟢1 | 🔴8 |
| [LSNNODOC](https://github.com/ralna/SIF/blob/master/LSNNODOC.SIF) [(a4c)](../../models/test/a4sqp/lsnnodoc.a4c) | ON | ONR2-AY-5-4 | 5 | 4 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴18 | 🔴11 |
| [SPANHYD](https://github.com/ralna/SIF/blob/master/SPANHYD.SIF) | ON | ONR2-RN-97-33 | 97 | 33 | 🔴9 | 🟢2 | 🟢2 | 🟢2 | 🟢2 | 🟢1 | 🟢1 |
| [WATER](https://github.com/ralna/SIF/blob/master/WATER.SIF) | ON | ONR2-MN-31-10 | 31 | 10 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴8 |
| [LINSPANH](https://github.com/ralna/SIF/blob/master/LINSPANH.SIF) | LN | LNR2-MN-97-33 | 97 | 33 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DIXCHLNG](https://github.com/ralna/SIF/blob/master/DIXCHLNG.SIF) | SO | SOR2-AN-10-5 | 10 | 5 | 🔴9 | 🟢2P | 🔴9 | 🟢1 | 🟢1 | 🔴16 | 🟢1 |
| [ALLINITA](https://github.com/ralna/SIF/blob/master/ALLINITA.SIF) | OO | OOR2-AY-4-4 | 4 | 4 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [ALLINITC](https://github.com/ralna/SIF/blob/master/ALLINITC.SIF) | OO | OOR2-AY-4-1 | 4 | 1 | 🟢1 | 🟢1 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [ALSOTAME](https://github.com/ralna/SIF/blob/master/ALSOTAME.SIF) [(a4c)](../../models/test/a4sqp/alsotame.a4c) | OO | OOR2-AN-2-1 | 2 | 1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BATCH](https://github.com/ralna/SIF/blob/master/BATCH.SIF) | OO | OOR2-AN-46-73 | 48 | 73 | 🔴10 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴18 | 🔴8 |
| [BT11](https://github.com/ralna/SIF/blob/master/BT11.SIF) | OO | OOR2-AY-5-3 | 5 | 3 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴8 |
| [BT6](https://github.com/ralna/SIF/blob/master/BT6.SIF) | OO | OOR2-AY-5-2 | 5 | 2 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [CRESC100](https://github.com/ralna/SIF/blob/master/CRESC100.SIF) | OO | OOR2-MY-6-200 | 6 | 200 | 🟢1 | 🟢1 | 🟢1 | 🔴8 | 🟠3 | 🔴16 | 🔴11 |
| [CRESC4](https://github.com/ralna/SIF/blob/master/CRESC4.SIF) | OO | OOR2-MY-6-8 | 6 | 8 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟠3 | 🟢1 | 🔴7 |
| [CRESC50](https://github.com/ralna/SIF/blob/master/CRESC50.SIF) | OO | OOR2-MY-6-100 | 6 | 100 | 🟢1 | 🟢1 | 🟢1 | 🔴8 | 🟢1 | 🔴21 | 🔴11 |
| [DIPIGRI](https://github.com/ralna/SIF/blob/master/DIPIGRI.SIF) | OO | OOR2-AN-7-4 | 7 | 4 | 🟢1 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [ACOPP14](https://github.com/ralna/SIF/blob/master/ACOPP14.SIF) [(a4c)](../../models/test/a4sqp/acopp14.a4c) | QO | QOR2-AY-38-68 | 38 | 68 | 🟢2P | 🟢2P | 🟢2P | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [ACOPP30](https://github.com/ralna/SIF/blob/master/ACOPP30.SIF) [(a4c)](../../models/test/a4sqp/acopp30.a4c) | QO | QOR2-AY-72-142 | 72 | 142 | 🟢2 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [ACOPP57](https://github.com/ralna/SIF/blob/master/ACOPP57.SIF) | QO | QOR2-AY-128-274 | 128 | 274 | 🟢2 | 🟢2 | 🟢2P | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [ACOPR14](https://github.com/ralna/SIF/blob/master/ACOPR14.SIF) | QO | QOR2-AN-38-82 | 38 | 82 | 🟢2 | 🟢2P | 🟢2P | 🔴15 | 🟢1 | 🟢1 | 🔴8 |
| [ACOPR30](https://github.com/ralna/SIF/blob/master/ACOPR30.SIF) | QO | QOR2-AN-72-172 | 72 | 172 | 🟢2P | 🟢2P | 🟢2P | 🔴15 | 🔴8 | 🟢1 | 🔴11 |
| [BURKEHAN](https://github.com/ralna/SIF/blob/master/BURKEHAN.SIF) | QO | QOR2-AN-1-1 | 1 | 1 | 🔴9 | 🔴9 | 🔴9 | 🔴15 | 🔴15 | 🔴21 | 🔴11 |
| [DEMBO7](https://github.com/ralna/SIF/blob/master/DEMBO7.SIF) [(a4c)](../../models/test/a4sqp/dembo7.a4c) | QO | QOR2-MN-16-20 | 16 | 20 | 🟢2P | 🟢2P | 🟢2P | 🟢1 | 🟢1 | 🟢1 | 🔴8 |
| [DNIEPER](https://github.com/ralna/SIF/blob/master/DNIEPER.SIF) | QO | QOR2-MN-61-24 | 61 | 24 | 🔴7P | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴8 |
| [FLETCHER](https://github.com/ralna/SIF/blob/master/FLETCHER.SIF) | QO | QOR2-AN-4-4 | 4 | 4 | 🔴9 | 🔴9 | 🔴9 | 🟢1 | 🟢1 | 🔴18 | 🔴11 |
| [FLT](https://github.com/ralna/SIF/blob/master/FLT.SIF) | QO | QOR2-AN-2-2 | 2 | 2 | 🟢2P | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴21 | 🔴11 |
| [BT10](https://github.com/ralna/SIF/blob/master/BT10.SIF) [(a4c)](../../models/test/a4sqp/bt10.a4c) | LO | LOR2-AN-2-2 | 2 | 2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BT9](https://github.com/ralna/SIF/blob/master/BT9.SIF) | LO | LOR2-AN-4-2 | 4 | 2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [CANTILVR](https://github.com/ralna/SIF/blob/master/CANTILVR.SIF) [(a4c)](../../models/test/a4sqp/cantilvr.a4c) | LO | LOR2-MN-5-1 | 5 | 1 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [CB2](https://github.com/ralna/SIF/blob/master/CB2.SIF) [(a4c)](../../models/test/a4sqp/cb2.a4c) | LO | LOR2-AN-3-3 | 3 | 3 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [CB3](https://github.com/ralna/SIF/blob/master/CB3.SIF) [(a4c)](../../models/test/a4sqp/cb3.a4c) | LO | LOR2-AN-3-3 | 3 | 3 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [CHACONN1](https://github.com/ralna/SIF/blob/master/CHACONN1.SIF) | LO | LOR2-AY-3-3 | 3 | 3 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [CHACONN2](https://github.com/ralna/SIF/blob/master/CHACONN2.SIF) | LO | LOR2-AY-3-3 | 3 | 3 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [CSFI1](https://github.com/ralna/SIF/blob/master/CSFI1.SIF) | LO | LOR2-RN-5-4 | 5 | 4 | 🔴7 | 🟢1 | 🔴7 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [CSFI2](https://github.com/ralna/SIF/blob/master/CSFI2.SIF) | LO | LOR2-RN-5-4 | 5 | 4 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴8 |
| [ELATTAR](https://github.com/ralna/SIF/blob/master/ELATTAR.SIF) | LO | LOR2-AN-7-102 | 7 | 102 | 🔴9 | 🔴7P | 🔴9 | 🟢1 | 🔴8 | 🟢1 | 🟢1 |
| [ERRINBAR](https://github.com/ralna/SIF/blob/master/ERRINBAR.SIF) [(a4c)](../../models/test/a4sqp/errinbar.a4c) | LO | LOR2-MY-18-9 | 18 | 9 | 🔴7P | 🔴7P | 🔴7P | 🟢1 | 🟢1 | 🔴16 | 🔴8 |
| [FEEDLOC](https://github.com/ralna/SIF/blob/master/FEEDLOC.SIF) | LO | LOR2-AN-90-259 | 90 | 259 | 🟢1 | 🟢1 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [GIGOMEZ2](https://github.com/ralna/SIF/blob/master/GIGOMEZ2.SIF) | LO | LOR2-AY-3-3 | 3 | 3 | 🟢1P | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [GIGOMEZ3](https://github.com/ralna/SIF/blob/master/GIGOMEZ3.SIF) | LO | LOR2-AY-3-3 | 3 | 3 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |

## Outcome Key

| Code | Meaning |
| --- | --- |
| 🟢1 | strict success |
| 🟢2 | acceptable success |
| 🟠3 | near solved at iteration limit |
| 🟠4 | strict success but high KKT residual |
| 🟠5 | acceptable success but high KKT residual |
| 🟠6 | solver reported success but projected gradient is high |
| 🔴7 | iteration limit; stationarity residual too high |
| 🔴8 | iteration limit; infeasible or stalled |
| 🔴9 | line-search failure |
| 🔴10 | QP failure |
| 🔴11 | step computation failure |
| 🔴12 | driver timeout |
| 🔴15 | other solver failure |
| 🔴16 | NLopt/SLSQP maximum evaluations reached |
| 🔴18 | NLopt/SLSQP roundoff limited |
| 🔴20 | NLopt/SLSQP solver failure |
| 🔴21 | other NLopt/SLSQP status |

[Experimental and superseded profiles](CUTEST_PROFILE_MATRIX_160.md#profile-summary) · [Benchmark inputs and refresh instructions](cutest/README.md#track-progress)
