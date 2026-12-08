# CUTEst progress on 160 problems

A4SQP verifies **128/160 with Lagrangian BFGS**, **130/160 with the exact objective Hessian** and **144/160 with the exact Lagrangian Hessian**. The last profile covers all 128 BFGS passes. The exact objective Hessian also solves CSFI1 and DIXCHLNG, bringing verified coverage across profiles to **146/160**. [Jump to the traffic-light matrix](#problem-outcomes) · [Historical profiles](CUTEST_PROFILE_MATRIX_160.md#profile-summary)

BA-L1SPLS gained a verified pass in all three profiles. One further least-squares iteration brought its original objective gradient below the strict tolerance. The other 159 problems kept their previous classifications and verification results in every profile. [BA-L1SPLS study](CUTEST_BA_L1SPLS.md) · [Per-case audit results](cutest/results/current_160.tsv)

## What derivative information does the solver use?

All three A4SQP columns use analytical first derivatives and the same automatic least-squares policy (`--try-lsq AUTO`) on every problem. The columns differ in access to second derivatives. Both exact profiles can discover affine variables in eligible least-squares fits. The first-derivative profile can use the residual Jacobian and runs Levenberg–Marquardt without a Hessian probe. [CUTEst driver](cutest/a4sqp_main.c) · [Automatic discovery](CUTEST_DIAMON.md#blind-cutest-fallback-and-memory-limits)

| Hessian information used | A4SQP classified / verified | IPOPT classified |
| --- | ---: | ---: |
| First derivatives only, quasi-Newton curvature | 130 / **128** | **130** (limited-memory) |
| Objective and constraint Hessians available | 145 / **144** | **138** (exact) |
| Objective Hessian only | 132 / **130** | — |

SLSQP classified 96 passes and CONOPT 99. *Classified* means the benchmark accepted the solver’s outcome. *Verified* also requires original-unit violation and a sign-constrained stationarity residual both at most 1e-5, with activity tolerance 1e-6. The comparator runs have their own stopping rules and used a 30-second limit including setup. Current A4SQP runs allow 30 seconds per prebuilt problem, 200 major iterations per attempt and 2,000 iterations per QP. [Benchmark contract](CUTEST_PROFILE_MATRIX_160.md#benchmark-contract) · [Audit method](CUTEST_QO.md#regression-and-cost-checks)

## Do the same problems pass?

- **A4SQP, approximate versus exact.** Exact Lagrangian curvature adds 16 verified cases over Lagrangian BFGS, including SPANHYD and six CUTEst diffraction cases. [Network results](CUTEST_NETWORK_CONSTRAINTS.md#spanhyd-terminal-newton-step)
- **A4SQP, choice of approximation.** In the matched row-retry runs, objective BFGS verified 108, with 107 in common with Lagrangian BFGS. Switching to Lagrangian BFGS gained fourteen and lost BT12. All 84 verified passes with KKT convergence disabled also pass with it enabled in objective BFGS. [BFGS study](CUTEST_BFGS_SECANT_EXPERIMENT.md)
- **A4SQP, partial Hessian.** The two exact profiles share 128 verified passes. Two pass only with the objective Hessian and 16 only with the Lagrangian Hessian. ELATTAR reports strict success with exact objective curvature, but its returned point violates the original MF51 constraint by 198.87.
- **IPOPT.** The two modes share 124 classified passes. Exact adds fourteen. Only limited-memory passes CERI651BLS, CRESC4, DISCS, DJTL, ELATTAR and EQC. Together the modes cover 144 distinct problems. [Per-problem outcomes](CUTEST_PROFILE_MATRIX_160.md#problem-outcomes)

Every problem with a classified pass in an earlier A4SQP profile also has a classified pass in at least one current profile. The historical columns remain useful for tracing when a particular solver configuration gained or lost a case. [Profile history](CUTEST_PROFILE_MATRIX_160.md#profile-summary)

## Category Summary

Counts below are classified passes. For QO (quadratic objective, other constraints), Lagrangian BFGS passes 7/10 and the exact-Lagrangian profile adds DNIEPER for 8/10. Both gained ACOPR14 and DEMBO7 with the revised solver. [QO case study](CUTEST_QO.md) · [QO and OO convergence experiments](CUTEST_QO_OO.md)

CANTILVR passes in all three displayed profiles. Lagrangian BFGS and the exact Lagrangian Hessian each pass 11/14 in LO (linear objective, other constraints). [CANTILVR and row scaling](CUTEST_CANTILVR.md)

All three A4SQP profiles now pass WATER. Both exact profiles solve all five ON network problems, and Lagrangian BFGS solves three. The two exact profiles also verify six of the eight DIAMON/DMN names in SU, representing four distinct diffraction fits. [WATER feasibility restart](CUTEST_NETWORK_CONSTRAINTS.md#water-feasibility-restart) · [SPANHYD convergence](CUTEST_NETWORK_CONSTRAINTS.md#spanhyd-terminal-newton-step) · [Diffraction results](CUTEST_DIAMON.md#blind-cutest-fallback-and-memory-limits)

All three A4SQP profiles verify BROWNDEN and DJTL. Both exact profiles also gain CHWIRUT1LS and GAUSS2LS. BFGS gains ALLINIT and DEVGLA2B with the bounded gradient fallback. [BROWNDEN line-search study](CUTEST_ZERO_STEP.md#brownden-at-objective-roundoff)

AIRPORT now verifies in all three profiles. Its infeasible start has zero objective gradient. An initial feasibility step lets BFGS reach the optimum and halves the iterations required with exact Lagrangian curvature. [AIRPORT study and native model](CUTEST_AIRPORT.md)

| Cat | Meaning | Problems | A4SQP Lag BFGS | A4SQP exact obj | A4SQP exact Lagr | IPOPT L-BFGS | IPOPT exact | SLSQP | CONOPT |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Total | All categories | 160 | 130/160 | 132/160 | 145/160 | 130/160 | 138/160 | 96/160 | 99/160 |
| SU | sum-of-squares objective; unconstrained | 51 | 39/51 | 48/51 | 48/51 | 34/51 | 39/51 | 21/51 | 37/51 |
| OU | other objective; unconstrained | 6 | 6/6 | 6/6 | 6/6 | 6/6 | 5/6 | 2/6 | 5/6 |
| SX | sum-of-squares objective; fixed variables only | 5 | 5/5 | 5/5 | 5/5 | 4/5 | 5/5 | 4/5 | 4/5 |
| OX | other objective; fixed variables only | 1 | 1/1 | 1/1 | 1/1 | 1/1 | 1/1 | 1/1 | 1/1 |
| SB | sum-of-squares objective; bound constraints only | 9 | 9/9 | 9/9 | 9/9 | 7/9 | 8/9 | 6/9 | 9/9 |
| OB | other objective; bound constraints only | 5 | 5/5 | 5/5 | 5/5 | 5/5 | 5/5 | 4/5 | 5/5 |
| QB | quadratic objective; bound constraints only | 3 | 3/3 | 3/3 | 3/3 | 3/3 | 3/3 | 2/3 | 3/3 |
| SL | sum-of-squares objective; linear constraints | 3 | 2/3 | 2/3 | 2/3 | 2/3 | 3/3 | 2/3 | 0/3 |
| OL | other objective; linear constraints | 4 | 3/4 | 3/4 | 3/4 | 3/4 | 2/4 | 2/4 | 1/4 |
| QL | quadratic objective; linear constraints | 12 | 12/12 | 12/12 | 12/12 | 11/12 | 12/12 | 6/12 | 7/12 |
| LL | linear objective; linear constraints | 4 | 4/4 | 4/4 | 4/4 | 4/4 | 4/4 | 4/4 | 2/4 |
| SQ | sum-of-squares objective; quadratic constraints | 2 | 1/2 | 2/2 | 2/2 | 1/2 | 2/2 | 1/2 | 0/2 |
| OQ | other objective; quadratic constraints | 1 | 1/1 | 0/1 | 1/1 | 1/1 | 1/1 | 1/1 | 0/1 |
| QQ | quadratic objective; quadratic constraints | 6 | 5/6 | 3/6 | 6/6 | 6/6 | 6/6 | 5/6 | 5/6 |
| LQ | linear objective; quadratic constraints | 7 | 6/7 | 4/7 | 6/7 | 7/7 | 6/7 | 4/7 | 5/7 |
| ON | other objective; network constraints | 5 | 3/5 | 5/5 | 5/5 | 4/5 | 5/5 | 3/5 | 1/5 |
| LN | linear objective; network constraints | 1 | 1/1 | 1/1 | 1/1 | 1/1 | 1/1 | 1/1 | 1/1 |
| SO | sum-of-squares objective; other constraints | 1 | 0/1 | 1/1 | 0/1 | 1/1 | 1/1 | 0/1 | 1/1 |
| OO | other objective; other constraints | 10 | 6/10 | 7/10 | 7/10 | 8/10 | 8/10 | 7/10 | 3/10 |
| QO | quadratic objective; other constraints | 10 | 7/10 | 2/10 | 8/10 | 7/10 | 8/10 | 7/10 | 0/10 |
| LO | linear objective; other constraints | 14 | 11/14 | 9/14 | 11/14 | 14/14 | 13/14 | 13/14 | 9/14 |

## Problem Outcomes

🟢 indicates a classified pass, 🟠 a near or suspect result, and 🔴 a failure or driver error. The number identifies the outcome. An `L` suffix marks use of the least-squares solver and `P` marks an accepted reduced-gradient polish step. Native ASCEND models are linked beside their SIFs where available. [Outcome key](#outcome-key) · [All profile columns](CUTEST_PROFILE_MATRIX_160.md#problem-outcomes)

| Problem | Cat | Class | n | m | A4SQP Lag BFGS | A4SQP exact obj | A4SQP exact Lagr | IPOPT L-BFGS | IPOPT exact | SLSQP | CONOPT |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| [BA-L1LS](https://bitbucket.org/optrove/sif/src/HEAD/BA-L1LS.SIF) | SU | SUR2-MN-57-0 | 57 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🔴16 | 🟢1 |
| [BA-L1SPLS](https://bitbucket.org/optrove/sif/src/HEAD/BA-L1SPLS.SIF) | SU | SUR2-MN-57-0 | 57 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🔴16 | 🟢1 |
| [BARD](https://bitbucket.org/optrove/sif/src/HEAD/BARD.SIF) | SU | SUR2-AN-3-0 | 3 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BEALE](https://bitbucket.org/optrove/sif/src/HEAD/BEALE.SIF) | SU | SUR2-AN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BENNETT5LS](https://bitbucket.org/optrove/sif/src/HEAD/BENNETT5LS.SIF) | SU | SUR2-MN-3-0 | 3 | 0 | 🔴9 | 🟢1 | 🟢1 | 🟠3 | 🟠3 | 🟢1 | 🟢1 |
| [BIGGS6](https://bitbucket.org/optrove/sif/src/HEAD/BIGGS6.SIF) | SU | SUR2-AN-6-0 | 6 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BOX3](https://bitbucket.org/optrove/sif/src/HEAD/BOX3.SIF) | SU | SUR2-AN-3-0 | 3 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BOXBODLS](https://bitbucket.org/optrove/sif/src/HEAD/BOXBODLS.SIF) | SU | SUR2-MN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BROWNBS](https://bitbucket.org/optrove/sif/src/HEAD/BROWNBS.SIF) [(a4c)](../../models/test/a4sqp/brownbs.a4c) | SU | SUR2-AN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [BROWNDEN](https://bitbucket.org/optrove/sif/src/HEAD/BROWNDEN.SIF) [(a4c)](../../models/test/a4sqp/brownden.a4c) | SU | SUR2-AN-4-0 | 4 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [CERI651ALS](https://bitbucket.org/optrove/sif/src/HEAD/CERI651ALS.SIF) [(a4c)](../../models/test/a4sqp/ceri651als.a4c) | SU | SUR2-MN-7-0 | 7 | 0 | 🟢1L | 🟢1L | 🟢1L | 🔴15 | 🟠3 | 🟠6 | 🔴7 |
| [CERI651BLS](https://bitbucket.org/optrove/sif/src/HEAD/CERI651BLS.SIF) | SU | SUR2-MN-7-0 | 7 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟠3 | 🟠6 | 🔴7 |
| [CERI651CLS](https://bitbucket.org/optrove/sif/src/HEAD/CERI651CLS.SIF) | SU | SUR2-MN-7-0 | 7 | 0 | 🟢1L | 🟢1L | 🟢1L | 🔴15 | 🟢1 | 🟠6 | 🔴7 |
| [CERI651DLS](https://bitbucket.org/optrove/sif/src/HEAD/CERI651DLS.SIF) | SU | SUR2-MN-7-0 | 7 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟠6 | 🔴7 |
| [CERI651ELS](https://bitbucket.org/optrove/sif/src/HEAD/CERI651ELS.SIF) | SU | SUR2-MN-7-0 | 7 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟠6 | 🔴7 |
| [CHWIRUT1LS](https://bitbucket.org/optrove/sif/src/HEAD/CHWIRUT1LS.SIF) | SU | SUR2-MN-3-0 | 3 | 0 | 🔴9 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [CHWIRUT2LS](https://bitbucket.org/optrove/sif/src/HEAD/CHWIRUT2LS.SIF) | SU | SUR2-MN-3-0 | 3 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [CLUSTERLS](https://bitbucket.org/optrove/sif/src/HEAD/CLUSTERLS.SIF) | SU | SUR2-AN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [COATING](https://bitbucket.org/optrove/sif/src/HEAD/COATING.SIF) | SU | SUR2-MN-134-0 | 134 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟠3 | 🟢1 | 🔴16 | 🟢1 |
| [COOLHANSLS](https://bitbucket.org/optrove/sif/src/HEAD/COOLHANSLS.SIF) | SU | SUR2-RN-9-0 | 9 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟠3 | 🟢1 | 🔴16 | 🟢1 |
| [CUBE](https://bitbucket.org/optrove/sif/src/HEAD/CUBE.SIF) | SU | SUR2-AN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DANIWOODLS](https://bitbucket.org/optrove/sif/src/HEAD/DANIWOODLS.SIF) | SU | SUR2-MN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DANWOODLS](https://bitbucket.org/optrove/sif/src/HEAD/DANWOODLS.SIF) | SU | SUR2-MN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DENSCHNB](https://bitbucket.org/optrove/sif/src/HEAD/DENSCHNB.SIF) | SU | SUR2-AN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DENSCHNC](https://bitbucket.org/optrove/sif/src/HEAD/DENSCHNC.SIF) | SU | SUR2-AN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DENSCHND](https://bitbucket.org/optrove/sif/src/HEAD/DENSCHND.SIF) | SU | SUR2-AN-3-0 | 3 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢2 | 🟢2 | 🔴16 | 🟢1 |
| [DENSCHNE](https://bitbucket.org/optrove/sif/src/HEAD/DENSCHNE.SIF) | SU | SUR2-AN-3-0 | 3 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DENSCHNF](https://bitbucket.org/optrove/sif/src/HEAD/DENSCHNF.SIF) | SU | SUR2-AY-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DEVGLA1](https://bitbucket.org/optrove/sif/src/HEAD/DEVGLA1.SIF) | SU | SUR2-MN-4-0 | 4 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DEVGLA2](https://bitbucket.org/optrove/sif/src/HEAD/DEVGLA2.SIF) | SU | SUR2-MN-5-0 | 5 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟠3 | 🟢1 | 🔴16 | 🟢1 |
| [DIAMON2DLS](https://bitbucket.org/optrove/sif/src/HEAD/DIAMON2DLS.SIF) [(a4c)](../../models/test/a4sqp/diamon2dls.a4c) | SU | SUR2-MN-66-0 | 66 | 0 | 🔴7 | 🟢2L | 🟢2L | 🟠3 | 🔴12 | 🔴16 | 🔴12 |
| [DIAMON3DLS](https://bitbucket.org/optrove/sif/src/HEAD/DIAMON3DLS.SIF) | SU | SUR2-MN-99-0 | 99 | 0 | 🔴7 | 🟢2L | 🟢2L | 🔴12 | 🔴12 | 🔴12 | 🔴12 |
| [DMN15102LS](https://bitbucket.org/optrove/sif/src/HEAD/DMN15102LS.SIF) | SU | SUR2-MN-66-0 | 66 | 0 | 🔴7 | 🟢2L | 🟢2L | 🟠3 | 🔴12 | 🔴16 | 🔴12 |
| [DMN15103LS](https://bitbucket.org/optrove/sif/src/HEAD/DMN15103LS.SIF) | SU | SUR2-MN-99-0 | 99 | 0 | 🔴7 | 🟢2L | 🟢2L | 🟠3 | 🔴12 | 🔴16 | 🔴12 |
| [DMN15332LS](https://bitbucket.org/optrove/sif/src/HEAD/DMN15332LS.SIF) | SU | SUR2-MN-66-0 | 66 | 0 | 🔴7 | 🟢2L | 🟢2L | 🟠3 | 🔴12 | 🔴16 | 🔴12 |
| [DMN15333LS](https://bitbucket.org/optrove/sif/src/HEAD/DMN15333LS.SIF) | SU | SUR2-MN-99-0 | 99 | 0 | 🔴7 | 🟢2L | 🟢2L | 🔴12 | 🔴12 | 🔴12 | 🔴12 |
| [DMN37142LS](https://bitbucket.org/optrove/sif/src/HEAD/DMN37142LS.SIF) | SU | SUR2-MN-66-0 | 66 | 0 | 🔴7 | 🔴7L | 🔴7L | 🟠3 | 🔴12 | 🔴16 | 🔴12 |
| [DMN37143LS](https://bitbucket.org/optrove/sif/src/HEAD/DMN37143LS.SIF) | SU | SUR2-MN-99-0 | 99 | 0 | 🔴7 | 🔴12 | 🔴12 | 🔴12 | 🔴12 | 🔴16 | 🔴12 |
| [ECKERLE4LS](https://bitbucket.org/optrove/sif/src/HEAD/ECKERLE4LS.SIF) | SU | SUR2-MN-3-0 | 3 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [EGGCRATE](https://bitbucket.org/optrove/sif/src/HEAD/EGGCRATE.SIF) | SU | SUR2-MN-4-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [ELATVIDU](https://bitbucket.org/optrove/sif/src/HEAD/ELATVIDU.SIF) | SU | SUR2-MN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [ENGVAL2](https://bitbucket.org/optrove/sif/src/HEAD/ENGVAL2.SIF) | SU | SUR2-AN-3-0 | 3 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [ENSOLS](https://bitbucket.org/optrove/sif/src/HEAD/ENSOLS.SIF) | SU | SUR2-MN-9-0 | 9 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [EXP2](https://bitbucket.org/optrove/sif/src/HEAD/EXP2.SIF) | SU | SUR2-MN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [EXPFIT](https://bitbucket.org/optrove/sif/src/HEAD/EXPFIT.SIF) | SU | SUR2-AN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [FBRAIN3LS](https://bitbucket.org/optrove/sif/src/HEAD/FBRAIN3LS.SIF) | SU | SUR2-AN-6-0 | 6 | 0 | 🔴7 | 🔴7 | 🔴7 | 🟠3 | 🟠3 | 🔴16 | 🔴7 |
| [GAUSS1LS](https://bitbucket.org/optrove/sif/src/HEAD/GAUSS1LS.SIF) | SU | SUR2-MN-8-0 | 8 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟠3 | 🟢1 | 🟠6 | 🟢1 |
| [GAUSS2LS](https://bitbucket.org/optrove/sif/src/HEAD/GAUSS2LS.SIF) | SU | SUR2-MN-8-0 | 8 | 0 | 🔴9 | 🟢1 | 🟢1 | 🔴15 | 🟢1 | 🟠6 | 🟢1 |
| [GAUSS3LS](https://bitbucket.org/optrove/sif/src/HEAD/GAUSS3LS.SIF) | SU | SUR2-MN-8-0 | 8 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [GAUSSIAN](https://bitbucket.org/optrove/sif/src/HEAD/GAUSSIAN.SIF) | SU | SUR2-AN-3-0 | 3 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [GBRAINLS](https://bitbucket.org/optrove/sif/src/HEAD/GBRAINLS.SIF) | SU | SUR2-MN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [AKIVA](https://bitbucket.org/optrove/sif/src/HEAD/AKIVA.SIF) [(a4c)](../../models/test/a4sqp/akiva.a4c) | OU | OUR2-AN-2-0 | 2 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [ALLINITU](https://bitbucket.org/optrove/sif/src/HEAD/ALLINITU.SIF) | OU | OUR2-AY-4-0 | 4 | 0 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [BRKMCC](https://bitbucket.org/optrove/sif/src/HEAD/BRKMCC.SIF) | OU | OUR2-AN-2-0 | 2 | 0 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [CLIFF](https://bitbucket.org/optrove/sif/src/HEAD/CLIFF.SIF) | OU | OUR2-AN-2-0 | 2 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢2 | 🟢1 | 🟠6 | 🟢1 |
| [DENSCHNA](https://bitbucket.org/optrove/sif/src/HEAD/DENSCHNA.SIF) | OU | OUR2-AN-2-0 | 2 | 0 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DJTL](https://bitbucket.org/optrove/sif/src/HEAD/DJTL.SIF) | OU | OUR2-AN-2-0 | 2 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟠3 | 🔴16 | 🔴7 |
| [AIRCRFTB](https://bitbucket.org/optrove/sif/src/HEAD/AIRCRFTB.SIF) | SX | SXR2-RN-8-0 | 8 | 0 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BIGGS3](https://bitbucket.org/optrove/sif/src/HEAD/BIGGS3.SIF) | SX | SXR2-AN-6-0 | 6 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BIGGS5](https://bitbucket.org/optrove/sif/src/HEAD/BIGGS5.SIF) | SX | SXR2-AN-6-0 | 6 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BOX2](https://bitbucket.org/optrove/sif/src/HEAD/BOX2.SIF) | SX | SXR2-AN-3-0 | 3 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DECONVU](https://bitbucket.org/optrove/sif/src/HEAD/DECONVU.SIF) | SX | SXR2-MN-61-0 | 63 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟠3 | 🟢1 | 🔴16 | 🔴11 |
| [MINSURF](https://bitbucket.org/optrove/sif/src/HEAD/MINSURF.SIF) | OX | OXR2-MY-64-0 | 64 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [3PK](https://bitbucket.org/optrove/sif/src/HEAD/3PK.SIF) | SB | SBR2-MN-30-0 | 30 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟠3 | 🟢1 | 🟠6 | 🟢1 |
| [DECONVB](https://bitbucket.org/optrove/sif/src/HEAD/DECONVB.SIF) | SB | SBR2-MN-61-0 | 63 | 0 | 🟢2 | 🟢2 | 🟢2 | 🟠3 | 🟠3 | 🟢1 | 🟢1 |
| [DEVGLA1B](https://bitbucket.org/optrove/sif/src/HEAD/DEVGLA1B.SIF) | SB | SBR2-MN-4-0 | 4 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DEVGLA2B](https://bitbucket.org/optrove/sif/src/HEAD/DEVGLA2B.SIF) | SB | SBR2-MN-5-0 | 5 | 0 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [EGGCRATEB](https://bitbucket.org/optrove/sif/src/HEAD/EGGCRATEB.SIF) | SB | SBR2-MN-4-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [ELATVIDUB](https://bitbucket.org/optrove/sif/src/HEAD/ELATVIDUB.SIF) | SB | SBR2-MN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [EXP2B](https://bitbucket.org/optrove/sif/src/HEAD/EXP2B.SIF) | SB | SBR2-MN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [FBRAIN2LS](https://bitbucket.org/optrove/sif/src/HEAD/FBRAIN2LS.SIF) | SB | SBR2-AN-4-0 | 4 | 0 | 🟢1 | 🟢2 | 🟢2 | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [FBRAINLS](https://bitbucket.org/optrove/sif/src/HEAD/FBRAINLS.SIF) | SB | SBR2-AN-2-0 | 2 | 0 | 🟢1L | 🟢1L | 🟢1L | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [ALLINIT](https://bitbucket.org/optrove/sif/src/HEAD/ALLINIT.SIF) | OB | OBR2-AY-4-0 | 4 | 0 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BRANIN](https://bitbucket.org/optrove/sif/src/HEAD/BRANIN.SIF) | OB | OBR2-AN-2-0 | 2 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [CAMEL6](https://bitbucket.org/optrove/sif/src/HEAD/CAMEL6.SIF) | OB | OBR2-AN-2-0 | 2 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DGOSPEC](https://bitbucket.org/optrove/sif/src/HEAD/DGOSPEC.SIF) [(a4c)](../../models/test/a4sqp/dgospec.a4c) | OB | OBR2-AN-3-0 | 3 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [EG1](https://bitbucket.org/optrove/sif/src/HEAD/EG1.SIF) | OB | OBR2-AY-3-0 | 3 | 0 | 🟢1 | 🟢2 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BQP1VAR](https://bitbucket.org/optrove/sif/src/HEAD/BQP1VAR.SIF) [(a4c)](../../models/test/a4sqp/bqp1var.a4c) | QB | QBR2-AN-1-0 | 1 | 0 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BQPGABIM](https://bitbucket.org/optrove/sif/src/HEAD/BQPGABIM.SIF) | QB | QBR2-AN-50-0 | 50 | 0 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟠6 | 🟢1 |
| [BQPGASIM](https://bitbucket.org/optrove/sif/src/HEAD/BQPGASIM.SIF) | QB | QBR2-AN-50-0 | 50 | 0 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [ANTWERP](https://bitbucket.org/optrove/sif/src/HEAD/ANTWERP.SIF) | SL | SLR2-RN-27-8 | 27 | 10 | 🔴7 | 🔴7 | 🔴7 | 🟠3 | 🟢2 | 🔴20 | 🔴11 |
| [BT3](https://bitbucket.org/optrove/sif/src/HEAD/BT3.SIF) | SL | SLR2-AY-5-3 | 5 | 3 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [FCCU](https://bitbucket.org/optrove/sif/src/HEAD/FCCU.SIF) | SL | SLR2-MN-19-8 | 19 | 8 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴8 |
| [AVION2](https://bitbucket.org/optrove/sif/src/HEAD/AVION2.SIF) | OL | OLR2-RN-49-15 | 49 | 15 | 🔴7 | 🔴7 | 🔴7 | 🟠3 | 🟠3 | 🔴21 | 🔴8 |
| [EQC](https://bitbucket.org/optrove/sif/src/HEAD/EQC.SIF) | OL | OLR2-MY-9-3 | 9 | 3 | 🟢1 | 🟢1 | 🟢1 | 🟢2 | 🔴15 | 🔴20 | 🟢1 |
| [EXPFITA](https://bitbucket.org/optrove/sif/src/HEAD/EXPFITA.SIF) | OL | OLR2-AN-5-22 | 5 | 22 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴7 |
| [EXPFITB](https://bitbucket.org/optrove/sif/src/HEAD/EXPFITB.SIF) | OL | OLR2-AN-5-102 | 5 | 102 | 🟢1P | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴7 |
| [AVGASA](https://bitbucket.org/optrove/sif/src/HEAD/AVGASA.SIF) [(a4c)](../../models/test/a4sqp/avgasa.a4c) | QL | QLR2-AN-8-10 | 8 | 10 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴7 |
| [AVGASB](https://bitbucket.org/optrove/sif/src/HEAD/AVGASB.SIF) [(a4c)](../../models/test/a4sqp/avgasb.a4c) | QL | QLR2-AN-8-10 | 8 | 10 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴7 |
| [BIGGSC4](https://bitbucket.org/optrove/sif/src/HEAD/BIGGSC4.SIF) | QL | QLR2-AN-4-7 | 4 | 7 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴7 |
| [DUAL1](https://bitbucket.org/optrove/sif/src/HEAD/DUAL1.SIF) | QL | QLR2-MN-85-1 | 85 | 1 | 🟢2 | 🟢1 | 🟢1 | 🟠3 | 🟢1 | 🔴16 | 🟢1 |
| [DUAL2](https://bitbucket.org/optrove/sif/src/HEAD/DUAL2.SIF) | QL | QLR2-MN-96-1 | 96 | 1 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴16 | 🟢1 |
| [DUAL3](https://bitbucket.org/optrove/sif/src/HEAD/DUAL3.SIF) | QL | QLR2-MN-111-1 | 111 | 1 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴16 | 🟢1 |
| [DUAL4](https://bitbucket.org/optrove/sif/src/HEAD/DUAL4.SIF) | QL | QLR2-MN-75-1 | 75 | 1 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴16 | 🟢1 |
| [DUALC1](https://bitbucket.org/optrove/sif/src/HEAD/DUALC1.SIF) | QL | QLR2-MN-9-215 | 9 | 215 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴18 | 🟢1 |
| [DUALC2](https://bitbucket.org/optrove/sif/src/HEAD/DUALC2.SIF) | QL | QLR2-MN-7-229 | 7 | 229 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴18 | 🟢1 |
| [DUALC5](https://bitbucket.org/optrove/sif/src/HEAD/DUALC5.SIF) | QL | QLR2-MN-8-278 | 8 | 278 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [GENHS28](https://bitbucket.org/optrove/sif/src/HEAD/GENHS28.SIF) | QL | QLR2-AY-10-8 | 10 | 8 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴8 |
| [GMNCASE1](https://bitbucket.org/optrove/sif/src/HEAD/GMNCASE1.SIF) | QL | QLR2-AN-175-300 | 175 | 300 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [DEGENLPA](https://bitbucket.org/optrove/sif/src/HEAD/DEGENLPA.SIF) | LL | LLR2-AN-20-15 | 20 | 15 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [DEGENLPB](https://bitbucket.org/optrove/sif/src/HEAD/DEGENLPB.SIF) [(a4c)](../../models/test/a4sqp/degenlpb.a4c) | LL | LLR2-AN-20-15 | 20 | 15 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [EXTRASIM](https://bitbucket.org/optrove/sif/src/HEAD/EXTRASIM.SIF) | LL | LLR2-AN-2-1 | 2 | 1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [GOFFIN](https://bitbucket.org/optrove/sif/src/HEAD/GOFFIN.SIF) | LL | LLR2-AN-51-50 | 51 | 50 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [AIRPORT](https://bitbucket.org/optrove/sif/src/HEAD/AIRPORT.SIF) [(a4c)](../../models/test/a4sqp/airport.a4c) | SQ | SQR2-MN-84-42 | 84 | 42 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴16 | 🔴11 |
| [DECONVC](https://bitbucket.org/optrove/sif/src/HEAD/DECONVC.SIF) | SQ | SQR2-MN-61-1 | 63 | 1 | 🔴7 | 🟢2 | 🟢2 | 🟠3 | 🟢1 | 🟢1 | 🔴11 |
| [BT7](https://bitbucket.org/optrove/sif/src/HEAD/BT7.SIF) | OQ | OQR2-AN-5-3 | 5 | 3 | 🟢1 | 🔴8 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [BT1](https://bitbucket.org/optrove/sif/src/HEAD/BT1.SIF) | QQ | QQR2-AN-2-1 | 2 | 1 | 🟢1 | 🔴7P | 🟢1 | 🟢1 | 🟢1 | 🔴16 | 🟢1 |
| [BT12](https://bitbucket.org/optrove/sif/src/HEAD/BT12.SIF) | QQ | QQR2-AN-5-3 | 5 | 3 | 🔴8 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [BT2](https://bitbucket.org/optrove/sif/src/HEAD/BT2.SIF) [(a4c)](../../models/test/a4sqp/bt2.a4c) | QQ | QQR2-AY-3-1 | 3 | 1 | 🟢1P | 🟢1 | 🟢1P | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BT4](https://bitbucket.org/optrove/sif/src/HEAD/BT4.SIF) [(a4c)](../../models/test/a4sqp/bt4.a4c) | QQ | QQR2-AN-3-2 | 3 | 2 | 🟢1 | 🔴8 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BT5](https://bitbucket.org/optrove/sif/src/HEAD/BT5.SIF) [(a4c)](../../models/test/a4sqp/bt5.a4c) | QQ | QQR2-AN-3-2 | 3 | 2 | 🟢1 | 🔴8 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BT8](https://bitbucket.org/optrove/sif/src/HEAD/BT8.SIF) [(a4c)](../../models/test/a4sqp/bt8.a4c) | QQ | QQR2-AN-5-2 | 5 | 2 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BT13](https://bitbucket.org/optrove/sif/src/HEAD/BT13.SIF) [(a4c)](../../models/test/a4sqp/bt13.a4c) | LQ | LQR2-AY-5-1 | 5 | 1 | 🟢1 | 🔴7P | 🟢1 | 🟢2 | 🟢1 | 🔴21 | 🟢1 |
| [BYRDSPHR](https://bitbucket.org/optrove/sif/src/HEAD/BYRDSPHR.SIF) | LQ | LQR2-AN-3-2 | 3 | 2 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴21 | 🟢1 |
| [CONGIGMZ](https://bitbucket.org/optrove/sif/src/HEAD/CONGIGMZ.SIF) | LQ | LQR2-AN-3-5 | 3 | 5 | 🟢1P | 🟢1 | 🟢1P | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DEMYMALO](https://bitbucket.org/optrove/sif/src/HEAD/DEMYMALO.SIF) | LQ | LQR2-AN-3-3 | 3 | 3 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DISC2](https://bitbucket.org/optrove/sif/src/HEAD/DISC2.SIF) [(a4c)](../../models/test/a4sqp/disc2.a4c) | LQ | LQR2-MY-29-23 | 29 | 23 | 🟢2P | 🔴7P | 🟢2P | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [DISCS](https://bitbucket.org/optrove/sif/src/HEAD/DISCS.SIF) | LQ | LQR2-MY-36-66 | 36 | 66 | 🔴9 | 🔴7 | 🔴9 | 🟢1 | 🔴8 | 🔴18 | 🔴8 |
| [GIGOMEZ1](https://bitbucket.org/optrove/sif/src/HEAD/GIGOMEZ1.SIF) | LQ | LQR2-AN-3-3 | 3 | 3 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DALLASM](https://bitbucket.org/optrove/sif/src/HEAD/DALLASM.SIF) | ON | ONR2-MN-196-151 | 196 | 151 | 🔴7 | 🟢1 | 🟢1 | 🟢2 | 🟢1 | 🔴21 | 🔴11 |
| [DALLASS](https://bitbucket.org/optrove/sif/src/HEAD/DALLASS.SIF) [(a4c)](../../models/test/a4sqp/dallass.a4c) | ON | ONR2-MN-46-31 | 46 | 31 | 🟢1 | 🟢1 | 🟢1 | 🟠3 | 🟢1 | 🟢1 | 🔴8 |
| [LSNNODOC](https://bitbucket.org/optrove/sif/src/HEAD/LSNNODOC.SIF) [(a4c)](../../models/test/a4sqp/lsnnodoc.a4c) | ON | ONR2-AY-5-4 | 5 | 4 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴18 | 🔴11 |
| [SPANHYD](https://bitbucket.org/optrove/sif/src/HEAD/SPANHYD.SIF) | ON | ONR2-RN-97-33 | 97 | 33 | 🔴8 | 🟢2 | 🟢2 | 🟢2 | 🟢2 | 🟢1 | 🟢1 |
| [WATER](https://bitbucket.org/optrove/sif/src/HEAD/WATER.SIF) | ON | ONR2-MN-31-10 | 31 | 10 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴8 |
| [LINSPANH](https://bitbucket.org/optrove/sif/src/HEAD/LINSPANH.SIF) | LN | LNR2-MN-97-33 | 97 | 33 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [DIXCHLNG](https://bitbucket.org/optrove/sif/src/HEAD/DIXCHLNG.SIF) | SO | SOR2-AN-10-5 | 10 | 5 | 🔴9 | 🟢2P | 🔴9 | 🟢1 | 🟢1 | 🔴16 | 🟢1 |
| [ALLINITA](https://bitbucket.org/optrove/sif/src/HEAD/ALLINITA.SIF) | OO | OOR2-AY-4-4 | 4 | 4 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [ALLINITC](https://bitbucket.org/optrove/sif/src/HEAD/ALLINITC.SIF) | OO | OOR2-AY-4-1 | 4 | 1 | 🟢1 | 🟢1 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [ALSOTAME](https://bitbucket.org/optrove/sif/src/HEAD/ALSOTAME.SIF) [(a4c)](../../models/test/a4sqp/alsotame.a4c) | OO | OOR2-AN-2-1 | 2 | 1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BATCH](https://bitbucket.org/optrove/sif/src/HEAD/BATCH.SIF) | OO | OOR2-AN-46-73 | 48 | 73 | 🔴10 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴18 | 🔴8 |
| [BT11](https://bitbucket.org/optrove/sif/src/HEAD/BT11.SIF) | OO | OOR2-AY-5-3 | 5 | 3 | 🟢1 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴8 |
| [BT6](https://bitbucket.org/optrove/sif/src/HEAD/BT6.SIF) | OO | OOR2-AY-5-2 | 5 | 2 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [CRESC100](https://bitbucket.org/optrove/sif/src/HEAD/CRESC100.SIF) | OO | OOR2-MY-6-200 | 6 | 200 | 🔴7P | 🔴7P | 🔴7P | 🔴8 | 🟠3 | 🔴16 | 🔴11 |
| [CRESC4](https://bitbucket.org/optrove/sif/src/HEAD/CRESC4.SIF) | OO | OOR2-MY-6-8 | 6 | 8 | 🔴7P | 🔴8 | 🔴7P | 🟢1 | 🟠3 | 🟢1 | 🔴7 |
| [CRESC50](https://bitbucket.org/optrove/sif/src/HEAD/CRESC50.SIF) | OO | OOR2-MY-6-100 | 6 | 100 | 🔴7P | 🔴8 | 🔴7P | 🔴8 | 🟢1 | 🔴21 | 🔴11 |
| [DIPIGRI](https://bitbucket.org/optrove/sif/src/HEAD/DIPIGRI.SIF) | OO | OOR2-AN-7-4 | 7 | 4 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [ACOPP14](https://bitbucket.org/optrove/sif/src/HEAD/ACOPP14.SIF) [(a4c)](../../models/test/a4sqp/acopp14.a4c) | QO | QOR2-AY-38-68 | 38 | 68 | 🟢2P | 🔴7P | 🟢2P | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [ACOPP30](https://bitbucket.org/optrove/sif/src/HEAD/ACOPP30.SIF) [(a4c)](../../models/test/a4sqp/acopp30.a4c) | QO | QOR2-AY-72-142 | 72 | 142 | 🟢2 | 🔴7P | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [ACOPP57](https://bitbucket.org/optrove/sif/src/HEAD/ACOPP57.SIF) | QO | QOR2-AY-128-274 | 128 | 274 | 🟢2 | 🔴7P | 🟢2P | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [ACOPR14](https://bitbucket.org/optrove/sif/src/HEAD/ACOPR14.SIF) | QO | QOR2-AN-38-82 | 38 | 82 | 🟢2 | 🔴7P | 🟢2P | 🔴15 | 🟢1 | 🟢1 | 🔴8 |
| [ACOPR30](https://bitbucket.org/optrove/sif/src/HEAD/ACOPR30.SIF) | QO | QOR2-AN-72-172 | 72 | 172 | 🟢2P | 🔴7P | 🟢2P | 🔴15 | 🔴8 | 🟢1 | 🔴11 |
| [BURKEHAN](https://bitbucket.org/optrove/sif/src/HEAD/BURKEHAN.SIF) | QO | QOR2-AN-1-1 | 1 | 1 | 🔴9 | 🔴9 | 🔴9 | 🔴15 | 🔴15 | 🔴21 | 🔴11 |
| [DEMBO7](https://bitbucket.org/optrove/sif/src/HEAD/DEMBO7.SIF) [(a4c)](../../models/test/a4sqp/dembo7.a4c) | QO | QOR2-MN-16-20 | 16 | 20 | 🟢1P | 🔴7P | 🟢1P | 🟢1 | 🟢1 | 🟢1 | 🔴8 |
| [DNIEPER](https://bitbucket.org/optrove/sif/src/HEAD/DNIEPER.SIF) | QO | QOR2-MN-61-24 | 61 | 24 | 🔴7 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴8 |
| [FLETCHER](https://bitbucket.org/optrove/sif/src/HEAD/FLETCHER.SIF) | QO | QOR2-AN-4-4 | 4 | 4 | 🔴9 | 🔴9 | 🔴9 | 🟢1 | 🟢1 | 🔴18 | 🔴11 |
| [FLT](https://bitbucket.org/optrove/sif/src/HEAD/FLT.SIF) | QO | QOR2-AN-2-2 | 2 | 2 | 🟢2P | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴21 | 🔴11 |
| [BT10](https://bitbucket.org/optrove/sif/src/HEAD/BT10.SIF) [(a4c)](../../models/test/a4sqp/bt10.a4c) | LO | LOR2-AN-2-2 | 2 | 2 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [BT9](https://bitbucket.org/optrove/sif/src/HEAD/BT9.SIF) | LO | LOR2-AN-4-2 | 4 | 2 | 🟢1 | 🔴8 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [CANTILVR](https://bitbucket.org/optrove/sif/src/HEAD/CANTILVR.SIF) [(a4c)](../../models/test/a4sqp/cantilvr.a4c) | LO | LOR2-MN-5-1 | 5 | 1 | 🟢2 | 🟢2P | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [CB2](https://bitbucket.org/optrove/sif/src/HEAD/CB2.SIF) [(a4c)](../../models/test/a4sqp/cb2.a4c) | LO | LOR2-AN-3-3 | 3 | 3 | 🟢1 | 🔴8 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [CB3](https://bitbucket.org/optrove/sif/src/HEAD/CB3.SIF) [(a4c)](../../models/test/a4sqp/cb3.a4c) | LO | LOR2-AN-3-3 | 3 | 3 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [CHACONN1](https://bitbucket.org/optrove/sif/src/HEAD/CHACONN1.SIF) | LO | LOR2-AY-3-3 | 3 | 3 | 🟢1 | 🔴8 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [CHACONN2](https://bitbucket.org/optrove/sif/src/HEAD/CHACONN2.SIF) | LO | LOR2-AY-3-3 | 3 | 3 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [CSFI1](https://bitbucket.org/optrove/sif/src/HEAD/CSFI1.SIF) | LO | LOR2-RN-5-4 | 5 | 4 | 🔴7 | 🟢1 | 🔴7 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [CSFI2](https://bitbucket.org/optrove/sif/src/HEAD/CSFI2.SIF) | LO | LOR2-RN-5-4 | 5 | 4 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🔴8 |
| [ELATTAR](https://bitbucket.org/optrove/sif/src/HEAD/ELATTAR.SIF) | LO | LOR2-AN-7-102 | 7 | 102 | 🔴9 | 🟢1 | 🔴9 | 🟢1 | 🔴8 | 🟢1 | 🟢1 |
| [ERRINBAR](https://bitbucket.org/optrove/sif/src/HEAD/ERRINBAR.SIF) [(a4c)](../../models/test/a4sqp/errinbar.a4c) | LO | LOR2-MY-18-9 | 18 | 9 | 🔴8 | 🔴8 | 🔴8 | 🟢1 | 🟢1 | 🔴16 | 🔴8 |
| [FEEDLOC](https://bitbucket.org/optrove/sif/src/HEAD/FEEDLOC.SIF) | LO | LOR2-AN-90-259 | 90 | 259 | 🟢1 | 🟢1 | 🟢2 | 🟢1 | 🟢1 | 🟢1 | 🔴11 |
| [GIGOMEZ2](https://bitbucket.org/optrove/sif/src/HEAD/GIGOMEZ2.SIF) | LO | LOR2-AY-3-3 | 3 | 3 | 🟢1P | 🔴8 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |
| [GIGOMEZ3](https://bitbucket.org/optrove/sif/src/HEAD/GIGOMEZ3.SIF) | LO | LOR2-AY-3-3 | 3 | 3 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 | 🟢1 |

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
