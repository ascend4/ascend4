# BA-L1SPLS and least-squares termination

BA-L1SPLS is a bundle-adjustment subproblem with 12 quadratic residuals, 57 free variables and no constraints. All three A4SQP profiles recognize its least-squares structure and take the same Levenberg–Marquardt steps using dense QR. Previously all three returned strict success with an original objective gradient above the audit threshold (🟠4L). Checking stationarity before returning lets each profile take one more step and earn a verified pass (🟢1L). [160-case matrix](CUTEST_PROGRESS_160.md)

## Matched runs

The runs below used the supplied start, double precision and the existing 160-case tolerances. A separate CUTEst process evaluated the original objective and gradient at each returned vector. For this unconstrained problem the stationarity residual is the infinity norm of that gradient.

| Solver and outcome | Objective | Stationarity |
| --- | ---: | ---: |
| Previous A4SQP, strict success at LSQ iteration 10 | 7.5433e−17 | 3.1355e−5 |
| Updated A4SQP, strict success at LSQ iteration 11 | 3.1133e−23 | 1.8153e−8 |
| IPOPT, exact Hessian, success | 2.1080e−23 | 6.2992e−9 |
| IPOPT, limited memory, success | 9.4570e−22 | 5.3050e−8 |
| NLopt SLSQP, 200-evaluation limit reached | 171.223 | 2.4541e4 |

The matrix also records a classified CONOPT pass. This study did not rerun CONOPT. As a separate control, raising SLSQP's evaluation cap to 2,000 let it stop on its variable-change tolerance after 390 evaluations. Its objective reached 1.68e−16, but its gradient was still 3.32e−5. The ordinary A4SQP exact SQP route with LSQ disabled returned acceptable convergence at 3.99e−6.

## Why one further LSQ step suffices

The previous LSQ core accepted either a gradient within tolerance or an objective at most half the squared gradient tolerance. At the configured tolerance of 1e−7 the objective cutoff is 5e−15. BA-L1SPLS crosses that cutoff at iteration 10. Its largest residual at that point is only 8.20e−9, yet for a sum of squares the gradient is twice the residual Jacobian transposed times the residual vector. At that iterate the Jacobian's 12 singular values range from 2,889 to 27,725. The small residuals therefore coexist with a gradient above both the strict tolerance and the independent 1e−5 audit threshold. The solver already computes the gradient at this point, so checking it requires no extra evaluation at the current iterate. [LSQ stopping condition](a4sqp_lsq.c)

After removing the small-objective shortcut, all three profiles took one more accepted LSQ iteration and passed the original audit. The largest residual fell to 5.25e−12 with the standard settings. A native ASCEND regression starts at an objective of 1e−16 with a gradient magnitude of 2e−5 and checks that the final gradient reaches 1e−7. [Native regression model](../../models/test/a4sqp/lsq_basic.a4c)

## Other cases and scope

Of the 480 saved profile endpoints, four problems in all three profiles showed a successful LSQ return with an objective below the shortcut and a reported gradient above 1e−7. We reran those twelve combinations. COOLHANSLS and DEVGLA1B each took one more iteration. Their independently measured gradients fell from 6.84e−7 to 1.83e−8 and from 1.47e−7 to 1.26e−10, respectively. Both already passed the audit. BA-L1LS retained its 3.32e−7 gradient and passed the independent audit through the existing small-step, acceptable-gradient path. In the ordinary CUTEst LSQ driver that path is labelled strict success, an additional reporting issue. [LSQ return handling](cutest/a4sqp_main.c)

The full replay ran all 160 problems in all three A4SQP profiles under the published limits. BA-L1SPLS was the only problem to change classification or verification in any profile. Verified totals rose from 127 to 128 for Lagrangian BFGS, from 129 to 130 for exact objective curvature, and from 143 to 144 for exact Lagrangian curvature. [Traffic-light matrix](CUTEST_PROGRESS_160.md#problem-outcomes) · [Endpoint audits](cutest/results/current_160.tsv)
