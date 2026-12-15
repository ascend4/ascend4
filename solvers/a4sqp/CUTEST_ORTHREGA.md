# ORTHREGA and curvature along the equality constraints

An experimental A4SQP build reached the same ORTHREGA minima as exact IPOPT at 133 and 517 variables. It also solved a native ASCEND formulation with explicit scaling and redundant equations. The follow-up below uses the solver's ordinary C callbacks. The standalone experiments later in this report establish the curvature diagnosis. Production comparisons use revision `88482d97`. ORTHREGA belongs to the December 2026 holdout, separate from the 160-case development set.

**Solver decision.** Keep the curvature-weighted startup retry as a research prototype. The native tests show that it can recover the same fit across several objective scales. The timeout at a multiplier of 1e8 and the limited evidence from independent models leave too little basis for a permanent solver option. If more equality-constrained problems benefit, the observed failure of the ordinary projection provides a trigger for a bounded internal retry.

## Follow-up through the A4SQP and ASCEND callbacks

An experimental C build of A4SQP recovered the lower minimum from the distributed starting values on both tested sizes. There were two useful occasions to try the method. The first was after an ordinary solve stalled near feasibility. The cheaper opportunity arose at the supplied start, where the objective gradient was zero and the equality equations were violated. All variables were free and the solver had an exact Lagrangian Hessian. The second trigger allowed the 517-variable case to finish within the original 30-second limit.

| CUTEst run | Stock exact A4SQP | C recovery at startup | Audited violation | Audited stationarity | Exact IPOPT batches |
| --- | --- | --- | ---: | ---: | ---: |
| 133 variables, 64 equations | 414.765587, failed after 12,968 batches | 350.300206, 1,948 batches | 7.89e−14 | 7.13e−8 | 1,080 |
| 517 variables, 256 equations | 30-second timeout | 1414.055887, 1,656 batches | 8.20e−14 | 3.63e−11 | 953 |

At 133 variables, waiting until the ordinary retries finished also succeeded, using 14,326 total batches. With a deliberately tiny allowance of three model views, the terminal recovery declined and returned the stock endpoint and status. At 517 variables neither the stock run nor the terminal-only variant completed within 30 seconds. The startup method still uses dense linear algebra. The similar batch counts at the two sizes hide the greater cost per factorisation.

### Native ASCEND formulation

The replay includes native ASCEND models built from the same 64 observed points. ASCEND supplied its own relation values, derivatives, Hessians and presolve scales. A separate evaluator differentiated the original relations and fitted signed multipliers. All four variants below reached 350.3002061 from the SIF starting values. The stock native exact run timed out on the standard formulation. The work column counts native relation calls under the holdout's 200,000-call limit.

| Native formulation | Audited violation | Audited stationarity | Native calls |
| --- | ---: | ---: | ---: |
| Standard conic equations | 6.24e−14 | 1.21e−7 | 39,596 |
| Equation multipliers cycling through 1e−4, 1 and 1e4 | 7.42e−10 | 7.32e−8 | 38,826 |
| One duplicated equality, numerical rank 64 of 65 | 6.28e−14 | 1.21e−7 | 40,153 |
| Explicit variable nominals of 0.1 for conic coefficients and 10 for point coordinates | 1.39e−13 | 6.37e−12 | 25,288 |

Three implementation details changed these results.

1. **Reuse the multiplier fit for convergence.** A row-equilibrated singular-value decomposition supplies both a tangent basis and equality multipliers. The multipliers must be converted back to the solver's row convention before computing KKT error. On the equation-rescaling test the original convergence refit rejected a point already at 350.300206. Supplying the reduced step's multipliers to the same KKT calculation passed both the solver check and the independent audit.
2. **Preserve a private copy of the incumbent.** The native adapter mirrors each trial into the same array that it passes to the C solve. A pointer to that array therefore cannot preserve a restart point across callbacks. Copying the coordinates before recovery fixed the explicit-nominal retry. A C callback test mimicking that alias checked the returned coordinates, objective, equations and callback cache after cancellation. [Native callback synchronisation](asc_a4sqp.c)
3. **Respect the variable nominals in the tangent step.** The ordinary least-norm feasibility projection struggled with the 100-fold difference in nominals. Increasing its sweep limit consumed the recovery budget. A successful variant first tries the ordinary projection, then, on failure, retries from the saved incumbent with an additional displacement cost based on the positive diagonal of the objective Hessian. This changes only the initial normal correction. The tangent step uses the original nominals.

The displacement cost remains sensitive to objective units. With those explicit nominals, multiplying the objective by 1e4 gave the same fit in 24,900 native calls. Multiplying it by 1e−4 caused the projection to decline and the subsequent ordinary solve exhausted 200,000 calls. The mathematical minimiser is identical in those two controls. This is the main outstanding objection to enabling the startup heuristic by default.

### Independent control and regression checks

The C API control minimises $x^2+(y-4)^2+z^2$ subject to $y=x^2$, starting at $(0,4,0)$. Eliminating the equation gives $x^4-7x^2+16+z^2$. Stock exact A4SQP reported first-order success at the vertex with objective 16. The experimental build reached the analytical minimum 3.75, with $x^2=y=3.5$ and $z=0$. Duplicating the equation gave the same result. An inconsistent pair of equations failed. A variant whose Jacobian changes rank on the trial step declined the recovery. An injected Hessian callback failure returned control to ordinary SQP with a consistent incumbent.

The implementation checks all original equalities, holds the numerical rank fixed during each attempt, and accepts a recovered solution only after a KKT and reduced-curvature check. The experiment caps each attempt at 600 variables, 32 outer steps, the remaining iteration allowance for the current SQP attempt, and 160 full model views plus rollback. A full view can make several callbacks. These experimental bounds have been exercised on small dense systems. Larger sparse problems and a failed callback while restoring the incumbent remain outside the tested scope.

All 160 exact-Lagrangian development cases reproduced the baseline statuses and returned vectors, including the existing timeout with no vector. The verified score stays **143/160**, and the new route never activated on those cases. On the frozen holdout the changed exact profile would verify **12/13** of the fresh cases, up from **11/13**. ORTHREGA was the sole change, and it had already informed development. Of the 45 selected A4SQP CUnit tests, 42 passed and three had existing skips. The separate analytic and callback checks above ran against the experimental build.

The evidence supports offering bounded reduced-space recovery in the exact-Hessian equality solver. The stalled-iterate fallback has a narrower trigger and a higher observed cost. The startup path produced the larger gain and still warrants testing across objective units before becoming a default. The stock solver and published matrix remain the baselines. The C implementation, ablations, native models, control tests and replay are in `~/Download/a4sqp-holdout/a4sqp-orthrega-callback-study.tar.gz`. The command `bash replay.sh` builds an isolated shared library against revision `88482d97`. In addition to the earlier toolkit, the build uses the Ubuntu packages `libblas-dev` and `liblapack-dev`.

### Objective units in the startup projection

On A4SQP revision `63164f53`, an isolated rebuild reproduced the earlier failure with a small objective multiplier. The native model used nominals of 0.1 for conic coefficients and 10 for point coordinates throughout. The comparison varied only the objective multiplier and the experimental recovery method. The independent audit divided the returned objective and its gradient by the multiplier before checking stationarity, so every row below measures the same physical fit.

| Objective multiplier | Earlier projection, native calls | Relative curvature and Newton stopping check, native calls | Fit in original units | Stationarity in original units |
| ---: | ---: | ---: | ---: | ---: |
| 1e−8 | — | 24,900 | 350.3002061005 | 8.19e−12 |
| 1e−4 | 200,000-call cutoff | 24,900 | 350.3002061005 | 8.41e−12 |
| 1 | 25,288 | 24,900 | 350.3002061005 | 2.50e−12 |
| 1e4 | 24,900 | 24,900 | 350.3002061005 | 2.23e−11 |
| 1e8 | — | 30-second timeout | — | — |

Two changes contributed separately.

1. **Choosing the initial feasible point.** For a nominal-scaled move, let $d_i=s_i^2\max(0,H_{ii})$, where $s_i$ is the supplied variable nominal and $H$ is the objective Hessian at the starting point. The earlier retry weighted squared displacements by $1+d_i$. A positive multiplier on the objective therefore changed the relative price of moving a fitted point versus changing a conic coefficient. Using $1+d_i/\max_j d_j$ made the projection identical across the three original controls, but it failed in all three. Ordinary Jacobian column equilibration also failed. Giving the nominal term a smaller weight, $\sqrt{\epsilon}+d_i/\max_j d_j$, restored feasibility at all five objective multipliers. Here $\epsilon$ is double-precision machine epsilon. The implementation uses a proportional metric with unit nominal weight and falls back to nominal weights for a zero positive diagonal. This retry uses the existing Hessian callback and leaves the tangent step in the supplied nominal coordinates. A separate weighting based on the constraint Jacobian also passed the three original controls. The particular choice of floor remains experimental.
2. **Deciding when to stop.** At 1e−8 the improved projection alone still returned 352.4432785, with common-unit stationarity 0.359. The absolute KKT tolerance was satisfied in the small objective units. We added a requirement that the estimated Newton correction along the feasible directions be small relative to the current point in nominal coordinates, and checked reduced curvature relative to its spectral magnitude. Both use the existing reduced eigendecomposition. The original acceptance tests still apply. The four successful runs then took nine reduced iterations each, and their returned coordinates agreed to within 1.1e−14. At 1e8 the correction was already 2.47e−15 relative to the point, but the KKT residual stalled at 5.72e−5 against a 1e−7 target. Recovery declined, and the ordinary solve timed out. The objective at that intermediate iterate was consistent with the lower fit.

Expressing both point coordinates in units 1,024 times smaller, with the same conversion applied to their nominals, gave identical returned coordinates after conversion and the same 24,900 calls. Combining the explicit nominals with rescaled equations or a duplicated equation also passed. An independent two-variable control minimized $(v-100)^2$ subject to $g v^2=1$, whose optimum is $v=100, g=10^{-4}$. The new retry reached that solution to the common audit tolerance at all three original multipliers in 200–206 native calls. The six earlier C callback controls passed. On the original CUTEst formulations the first projection succeeded without the weighted retry. The 133- and 517-variable fits still passed in 1,948 and 1,656 decoded batches.

This follow-up used isolated libraries and did not rerun the 160-case matrix. The replay, source variants, native models and measured endpoints are in `~/Download/a4sqp-holdout/a4sqp-orthrega-relative-study.tar.gz`. To repeat the native comparison, extract that archive and `a4sqp-orthrega-callback-study.tar.gz`, set `STUDY` to the absolute path of the extracted `orthrega-callback-study` directory and `ASCEND_SRC` to a built checkout at `63164f53`, then run `bash replay.sh` from the extracted `orthrega-relative-study` directory.

## What the solvers found

The holdout uses `LEVELS=3`, with 64 observations, 133 free variables and 64 nonlinear equalities. The objective is the sum of squared distances between observations and fitted points. Each fitted point must satisfy the same conic equation, $p^T H p - 2g^T p = 1$. The start puts all fitted points on the observations with $H=I$ and $g=0$. It has zero objective and violates the conic equations.

| Run from the supplied start | Objective | Max violation | Signed stationarity | Decoded batches |
| --- | ---: | ---: | ---: | ---: |
| A4SQP BFGS Lagrangian | 414.765587 | 1.35e−8 | 0.202 | 7,268 |
| A4SQP exact Lagrangian, including automatic retry | 414.765587 | 1.35e−8 | 0.202 | 12,968 |
| SLSQP, frozen holdout | 414.528966 | 2.06e−8 | 5.89e−4 | 142 |
| IPOPT limited-memory | 414.528969 | 5.69e−16 | 7.59e−8 | 284 |
| IPOPT exact | 350.300206 | 4.37e−16 | 6.03e−12 | 1,080 |
| Reduced-space exact prototype | 350.300206 | 7.81e−14 | 6.09e−8 | 963 |

Stationarity is the smallest infinity norm of the Lagrangian gradient found by the holdout's independent multiplier fit, in the original units. The existing acceptance threshold for feasibility and stationarity is 1e−5. Each batch is an entry to the decoded ELFUN or GROUP routine. Different requests can do different amounts of work.

The limited-memory IPOPT endpoint passes that first-order test, yet it is a saddle. The equality Jacobian has full row rank. On its null space the exact Lagrangian Hessian has two negative eigenvalues, −0.9304 and −0.1889. Moving 0.1 units in either sign of the first direction and restoring feasibility decreased the objective by 0.00465. The second direction gave a decrease of 0.000944 in both signs. All four trial points satisfied the equations to within 5e−16. At the lower objective the smallest tangent eigenvalue was +0.5170, consistent with a strict local minimum.

![Observed points and their fitted conics at the saddle and local minimum](cutest/results/orthrega-fits.png)

The SIF describes an ellipse fit and leaves all five conic coefficients free. At the lower objective the eigenvalues of the fitted two-dimensional coefficient matrix are approximately −1e−12 and 0.02081, and the linear coefficient along the first eigenvector is below 1e−12 in magnitude at the exact IPOPT endpoint. To numerical precision this conic is a pair of parallel lines. A physical model requiring a nondegenerate ellipse would need an additional restriction. The level-3 SIF comment gives 350.29936756, slightly below the local minimum found here. Global optimality remains open.

## Why the ordinary SQP step stalls

Both A4SQP runs returned a nearly feasible point, ten failed QPs in the final attempt and a trust radius at its lower limit. The original Jacobian still had rank 64. The stationarity residual was four orders of magnitude above the audit threshold. Fitting multipliers there gave a minimum full Hessian eigenvalue around −6,980, while the reduced eigenvalues ranged from −0.994 to +5.00.

The exact SQP path requires a convex Hessian for its regular QP. It first tries adding curvature in the constraint normals. A term of the form $J^T J$ vanishes on each direction $d$ satisfying $Jd=0$, so it cannot remove a negative tangent eigenvalue. The general diagonal shift can make the QP convex but then also alters curvature along feasible directions. This gives a mechanism for losing a productive direction. The endpoint measurements alone cannot attribute each QP failure to that mechanism. [Hessian preparation](a4sqp_c.c)

I tested the following alternatives using the same start, wall limit and 20,000-batch cap.

- Increasing the QP iteration limit from 2,000 to 10,000 reproduced both endpoints and counts. Varying the initial trust radius by a factor of ten in either direction also failed.
- Enabling the existing second-order feasibility correction left exact A4SQP at 414.7662 with stationarity 0.202. BFGS reached the evaluation cap. That correction can repair a trial's feasibility, while this case also needs a productive tangential step.
- Disabling scaling got exact A4SQP closer to the saddle, at 414.52906 and stationarity 0.00446. It still failed the audit.
- Giving both stock profiles the prototype's feasible starting point, at a cost of 68 batches for the initial projection, left both at 440.6533 with stationarity 1.34. Improving the start alone did not reproduce the recovery.

## What made the prototype work

The prototype restores feasibility with least-norm Newton corrections, then constructs an orthonormal basis $Z$ for directions satisfying $Jd=0$. With multipliers fitted to the current gradient it forms $Z^T \nabla^2 L Z$ and minimises that quadratic model inside a trust radius. Negative eigenvalues can produce a bounded downhill step even when the tangent gradient is very small. It projects the trial back onto the nonlinear equalities and uses the actual objective decrease to adjust the radius. Near floating-point resolution it also checks improvement in stationarity before accepting a trial.

| Controlled experiment, level 3 | Outcome |
| --- | --- |
| Exact prototype from the failed A4SQP endpoint | Objective 350.300206, feasibility 4.46e−15, audited stationarity 2.18e−11. Including the earlier exact A4SQP run gives 13,618 batches in two processes. |
| Exact prototype from the stationary IPOPT saddle | Escaped to 350.300206 in 611 batches. Clipping negative eigenvalues and stopping at first-order stationarity left it at 414.528969. |
| Clip negative curvature from the supplied start | Also reached 350.300206 in 784 batches. Explicit saddle escape matters at a saddle. Its necessity on every trajectory is not established. |
| Identity tangent Hessian from the supplied start | Ended near the 414.529 saddle. The same projected-gradient method from A4SQP's failed endpoint reached 350.300206 in 4,713 batches. The iteration uses only first derivatives. |

With the same prototype settings at `LEVELS=4` (517 variables and 256 equalities), the objective was 1414.0558867, feasibility 7.98e−14 and audited stationarity 4.97e−8 in 923 batches. Exact IPOPT matched the objective in 953. Limited-memory IPOPT reached another stationary saddle at 1664.80095. The same prototype solved the unrelated two-variable MARATOS equality problem in 62 batches. The distributed active `LEVELS=6` setting has 8,197 variables and was outside this dense experiment.

## Conclusion of the standalone experiment

The strongest candidate for integration is a bounded recovery attempt after an **exact-Hessian, equality-only solve stalls near feasibility**. That trigger targets the actual failure here. It could use the existing derivative callbacks and respect the user's derivative profile and remaining work budget. A production implementation would need rank handling, a size or workspace limit, and a clean return to the incumbent on an unsuccessful trial. Further tests should include redundant equations and badly scaled native equalities before choosing any default. The dense prototype runs outside A4SQP. The holdout and 160-case scores still describe the shipping solver.

The reproducible experiment is saved as `~/Download/a4sqp-holdout/a4sqp-orthrega-study.tar.gz` alongside the existing holdout replay and the original SIFs. Its `reproduce.sh` builds the instrumented CUTEst oracle and independent probe, decodes both ORTHREGA sizes, and reruns the comparisons from the saved endpoints. The prototype uses the Ubuntu packages `gcc`, `gfortran`, `python3-numpy` and `python3-scipy`. Regenerating the figure also uses `python3-matplotlib`. CUTEst and SIFDecode use the same kit as the frozen holdout.
