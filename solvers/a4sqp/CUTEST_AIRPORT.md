# AIRPORT and feasibility at an objective-stationary start

AIRPORT places 42 sites inside disks around Brazilian cities. Its SIF squares the horizontal and vertical separations for each unordered city pair. For city centre $c_i$, site $p_i$ and tabulated value $R_i$, the constraint is $\|p_i-c_i\|^2\le R_i$. All 84 coordinates have bounds $[-10,10]$ and start at zero. The native model uses one reusable site model per city and a table of the original data. [SIF](https://bitbucket.org/optrove/sif/src/HEAD/AIRPORT.SIF) · [ASCEND model](../../models/test/a4sqp/airport.a4c)

## Independent reference

Writing $N=42$ and $\mu=N^{-1}\sum_i p_i$ gives

$$
f=\sum_{i<j}\|p_i-p_j\|^2
=N\sum_i\|p_i\|^2-\left\|\sum_i p_i\right\|^2,
\qquad \nabla_{p_i} f=2N(p_i-\mu).
$$

The native objective uses the compact identity. Its self-test evaluates the original 861 pair terms and checks all 42 disks. CUTEst and the compact expression also agree at the origin, at the city centres, and at an interior point of the coordinate box chosen independently of the solution.

At optimality each site equals the projection of the common centroid onto its own disk. To reproduce the reference, start with the mean of the city centres, project it onto each disk, then take the mean of those projections and repeat. For a disk containing the centroid the projection is the centroid itself. For an exterior centroid it is $c_i+\sqrt{R_i}(\mu-c_i)/\|\mu-c_i\|$.

For these data the centroid settles at $(-0.19874627,\ 0.91590725)$ in 13 updates to a component tolerance of 1e−15. Every site is on its disk boundary, inside the coordinate box. The disk multipliers $\lambda_i=N(\|\mu-c_i\|/\sqrt{R_i}-1)$ range from 54.57 to 1,648.46 and satisfy stationarity to 2e−12. The objective and feasible set are convex, so these conditions certify the global minimum **47,952.7016798317**. This also resolves the small discrepancy with the commented value 47,952.695811 in the SIF. The reference is used only for verification.

## What went wrong

At the origin every site coincides. The objective and its gradient are zero, but the worst disk violation is **103.60**. Starting there on baseline `630b6410`, Lagrangian BFGS exhausts 200 iterations on its final attempt. The violation falls to 7.34e−9 while the independently fitted stationarity residual is still 197.77. The exact-objective profile returns a point 0.00411 outside feasibility. Its objective is 47,939.21, below the feasible minimum.

Constraint curvature is large here. The objective Hessian has two zero eigenvalues for common translations and curvature 84 on relative displacements. Each active disk contributes $2\lambda_i I_2$ to the Lagrangian Hessian. The baseline exact-Lagrangian profile uses this information and solves strictly in 20 iterations. The exact-objective profile omits the disk terms, and its previous objective-only BFGS restart also omits them.

## Solver change and controls

When restoration is enabled, A4SQP checks the scaled objective gradient and constraint violation on the first major iteration of an attempt. If every gradient component is within `feas_tol` and the scaled violation exceeds ten times that tolerance, A4SQP tries its existing nonlinear feasibility step. Each of at most five corrections respects variable bounds and the current trust radius, with backtracking against original-unit violation. The accepted step counts as one restoration iteration. On AIRPORT this takes the worst violation from 103.60 to 20.38 with the standard initial radius of one. The normal SQP iterations then use the objective again. If the exact-objective attempt still stalls after such a step, the existing BFGS restart includes constraint-gradient secants. [Solver](a4sqp_c.c) · [Restoration step](a4sqp_core.c)

| CUTEst profile | Result | Major iterations on final attempt | Maximum original violation | Audited stationarity | Constraint-Jacobian calls, all attempts, before → after |
| --- | --- | ---: | ---: | ---: | ---: |
| Lagrangian BFGS | Acceptable | 77 | 4.44e−16 | 2.24e−6 | 8,570 → 810 |
| Exact objective | Strict after Lagrangian BFGS fallback | 73 | 1.39e−15 | 7.95e−8 | 9,718 → 5,272 |
| Exact Lagrangian | Strict | 10 | 4.04e−14 | Below audit resolution | 78 → 34 |

All three endpoints agree with the projection reference to 5e−9 in every coordinate. Each run uses the published start, existing 200-iteration limit per attempt, 2,000 iterations per QP, strict tolerance 1e−7 and acceptable tolerance 1e−5. With the exact-objective profile and its Hessian restart disabled, the final attempt exhausts 200 iterations with violation 0.00408. The native model selects the exact Lagrangian Hessian. Separate native runs with restoration and five acceptable iterations enabled also pass the self-test under Lagrangian BFGS and the exact-objective profile.

Two alternatives exposed tradeoffs in the wider suite. Setting unit row weights explicitly on baseline AIRPORT solves with Lagrangian BFGS in 55 iterations. A blind retry that selected unit weights once initially downweighted rows all returned to unit weight gained AIRPORT but lost the verified BT11 solution in two profiles. Broadening the Lagrangian BFGS restart to all constrained exact-objective failures gained cases including ACOPP14, DEMBO7 and DISC2, but lost BT12. The change tested in the matrix uses that restart only after a successful initial feasibility step for the exact-objective profile. [Traffic-light matrix](CUTEST_PROGRESS_160.md) · [Endpoint audits](cutest/results/current_160.tsv)

A C API control starts at the minimum of $(x-1)^2$ subject to $x+x^2=12$. With one major iteration and an initial trust radius of one, restoration reaches $x=3$ without a QP solve. With restoration disabled, the regular step advances at most one unit. The baseline fails the restoration assertions. [Regression tests](../../ascend/solver/test/test_a4sqp.c)

```sh
./a4 run models/test/a4sqp/airport.a4c
./a4 cutest -- --on-error=fail solver_a4sqp
solvers/a4sqp/cutest/run_a4sqp_cutest.py AIRPORT \
  --a4sqp-hessian EXACT_OBJ --a4sqp-qp-iteration-limit 2000 \
  --try-lsq AUTO --restoration --reduced-gradient-polish-mode FALLBACK \
  --kkt-convergence --acceptable-iter 5 --acceptable-tol 1e-5 \
  --out /tmp/airport.jsonl --log-dir /tmp/airport-logs
```
