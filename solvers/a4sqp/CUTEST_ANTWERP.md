# ANTWERP and constrained least squares

Two experimental A4SQP runs reached the same objective as exact IPOPT from the supplied start. Both passed the original feasibility and signed-stationarity audit. The faster route used the Jacobian of the 19 weighted residuals. A second route used the ordinary exact objective Hessian. Both used the original objective, bounds and ten constraints, the 30-second limit, 200 iterations per attempt, and the published tolerances. The stock baseline was `e5f7a684`. [Published matrix](CUTEST_PROGRESS_160.md#problem-outcomes) · [ANTWERP.SIF](https://bitbucket.org/optrove/sif/src/HEAD/ANTWERP.SIF)

| Run | Major iterations | Objective calls | Objective | Original violation | Signed stationarity |
| --- | ---: | ---: | ---: | ---: | ---: |
| Stock Lagrangian BFGS | 200 + 200 | 2,553 | 3,905.23509 | 7.28e−12 | 5.52e4 |
| Stock exact objective | 200 + 200 + 200 | 2,599 | 5,195.28877 | 1.46e−11 | 5.52e5 |
| Stock exact Lagrangian | 200 + 200 + 200 | 3,113 | 3,905.23509 | 7.28e−12 | 5.52e4 |
| Exact Lagrangian with balance-derived scales | 200 + 200 | 1,901 | 3,549.70299 | 1.00e−8 | 1.56e3 |
| Constrained Gauss–Newton with balance-derived scales | 30 | 391 | 3,245.24064234 | 4.16e−17 | 2.03e−6 |
| Exact Lagrangian with balance-derived scales and eigenvalue correction | 52 | 409 | 3,245.24064234 | 4.16e−17 | 5.62e−8 |
| IPOPT exact | — | 299 | 3,245.24064269 | 6.94e−17 | 2.63e−6 |

The iteration sums show successive attempts from the original start. The residuals in the table come from a separate CUTEst process evaluating each returned vector, with activity tolerance 1e−6 and audit threshold 1e−5. Both successful A4SQP variants and exact IPOPT returned acceptable convergence. The Gauss–Newton run also assembled 44 residual Jacobians, which the objective-call column excludes. The IPOPT driver did not record an iteration count.

## Why stock A4SQP stalls

The fit mixes probabilities between zero and one with household and population counts in the tens of thousands. Two counts, `NC2` and `NC3`, start at zero. Starting-value scaling gives them a nominal of one, even though their fitted values are around 31,000 and 16,000. Their linear balances give better scales immediately:

    NC2 + NA2 = 61929
    NC3 + NA3 = 32321

The experimental rule examines two-variable linear equalities. For a zero-start variable it transfers the other variable's starting magnitude using the ratio of the absolute coefficients, caps the estimate at any finite bound width and requires at least a hundredfold increase. It inferred exactly two nominals here. All other nominals came from the starting magnitudes with a floor of one. Where no balance qualified, the solver kept its ordinary scaling policy.

The fit also has a flat direction. Moving 100 children from age class 3 to class 2 and 100 adults in the opposite direction preserves both balances and the totals entering the objective. At the Gauss–Newton solution, the independent evaluator confirmed that moving 100 in either direction preserved feasibility, objective and stationarity. This accounts for different fitted age splits at effectively identical objective values.

Scaling alone left a curvature problem. With unit nominals and retries disabled, exact SQP ended its 200th iteration with a diagonal regularization of about 7,979 and audited stationarity 9.75. Extending that attempt to 2,000 iterations gave 9.73. Starting-value scales lowered stationarity to 0.00763, still well above the audit threshold. Dividing the objective by a million produced apparent successes that failed the original-unit audit.

## Two ways to form the QP

- **Constrained Gauss–Newton.** For an objective written as one half of the weighted sum of squared residuals, use `JᵀWJ` for the objective curvature. This positive-semidefinite matrix retains coupling between the residual variables. The QP still enforces the original linear constraints and bounds, and the line search and convergence checks evaluate the original objective and derivatives. The prototype used the existing CUTEst group recognizer, cached the positive weights and assembled the dense lower triangle directly from residual derivatives. It required no objective or constraint Hessian evaluation. With unit nominals the Gauss–Newton control still had audited stationarity 1.02 at iteration 200. [CUTEst residual and Jacobian access](cutest/a4sqp_cutest_lsq.F90)
- **Exact curvature with selective regularization.** When the ordinary equality-normal correction failed to produce a positive-definite QP, an isolated build equilibrated the exact Hessian by its diagonal magnitudes, factored it with LAPACK and lifted only eigenvalues below a small positive floor before undoing the equilibration. This preserves curvature in the other eigendirections. It reached the same fit through the ordinary Hessian callback, including with the BFGS restart disabled. The dense eigendecomposition costs cubic time in the number of variables. [Existing Hessian regularization](a4sqp_hessian.c) · [Equality-normal correction](a4sqp_c.c)

## Controls and integration decision

Of the 80 constrained problems in the broad 160, CUTEst reported 29 with exclusively linear rows. The residual recognizer accepted three. ANTWERP verified with the experimental Gauss–Newton path under all three requested profiles, which use the same residual-Jacobian steps once recognized. FCCU retained its seven-iteration exact-profile pass. On AVION2, the balance rule inferred no scales and stationarity improved from 1.10 to 0.0808, still a failure after 402 Gauss–Newton matrix evaluations across attempts. BT3's objective representation failed the residual probe and its ordinary exact solve retained its six-iteration pass.

Using every finite bound width as a nominal also solved ANTWERP, but caused CANTILVR to fail and left AVION2 with a violation of 598. The two-balance rule retained CANTILVR and DEMBO7 in the exact-profile controls.

A separate retry experiment shared a single 200-iteration budget. It allowed 60 ordinary exact iterations, then at most 140 Gauss–Newton iterations and 64 residual-Jacobian evaluations, with other restarts disabled. Restarting ANTWERP from the supplied point verified after **90 total iterations** and 44 Jacobians. Continuing from the feasible incumbent verified after **108 total iterations** and 64 Jacobians. On AVION2 both retries exhausted the Jacobian budget with worse stationarity than the incumbent. This favors retaining the incumbent and accepting a retry only after checking the original equations and stationarity. The fixed split tests cost and recovery; a runtime trigger still needs validation. The experiment screened the full set for eligibility and ran targeted solves. The follow-up below tests a failure-only implementation across all three profiles.

The replay archive is `~/Download/a4sqp-holdout/a4sqp-antwerp-study.tar.gz`. With `ASCEND_SRC` pointing to the built checkout and `CUTEST_KIT` to the existing double-precision CUTEst kit, run `bash replay.sh` in the extracted directory. It rebuilds both prototypes, runs ANTWERP, BT3, FCCU and AVION2, audits the original endpoints and checks the age-count perturbation.

## Failure-only recovery across the full 160

The CUTEst driver runs ordinary SQP first. The full replay used a single recovery policy across all three A4SQP profiles. On an iteration-limit or step-computation failure with AUTO scaling and AUTO least squares, it checked for a small linearly constrained least-squares fit and a zero-start variable whose scale could be inferred from a two-variable balance. It tried Gauss–Newton only when both checks passed. The original start and the incumbent endpoint were held separately. Replacing the incumbent required solver convergence, acceptable KKT error, an objective no higher than the incumbent's, and feasibility when the driver reevaluated the original rows and bounds.

| Verified problems | Stock | Failure-only recovery | Previously verified problems lost |
| --- | ---: | ---: | ---: |
| Lagrangian BFGS | 128 | 129 | 0 |
| Exact objective Hessian | 130 | 131 | 0 |
| Exact Lagrangian Hessian | 144 | 145 | 0 |
| Across all profiles | 146 | 147 | 0 |

All 480 combinations used the same driver. The independent endpoint audit used the published thresholds. Only the three ANTWERP endpoints changed. Every previously verified run reproduced its original point, SQP attempt history and CUTEst objective and constraint evaluation counts. Eight failed runs reached the structure check. AVION2, DALLASM and SPANHYD declined the retry. The exact-profile timeouts on DMN37143LS persisted.

On ANTWERP the retry took 30 additional iterations, 391 additional CUTEst objective calls and 44 residual-Jacobian evaluations per profile. All three returned 3,245.24064234 with original violation 4.16e−17 and signed stationarity 2.03e−6. The full BFGS run therefore took 430 major iterations across attempts, and the full exact runs took 630 each. The same 30-second guard covered the whole executable. This follow-up uses the published per-attempt iteration limit, a different experiment from the shared 200-iteration split above.

Disabling least squares or selecting MODEL variable scales reproduced the corresponding ordinary ANTWERP run. A two-iteration control forced an unsuccessful recovery and reproduced the ordinary endpoint, objective and termination history exactly. For native ASCEND use, the constrained recovery would need to be connected to the native residual-Jacobian interface.

The tested driver source, both sets of run records, the per-profile comparison and replay instructions are in `~/Download/a4sqp-holdout/a4sqp-antwerp-recovery-160.tar.gz`. With the same built checkout and decoded CUTEst kit, use `bash replay.sh ANTWERP` to rerun one problem or `bash replay.sh` for the entire comparison.
