# FLETCHER and singular infeasible starts

The [FLETCHER triangle](../../models/test/a4sqp/fletcher.a4c) has a feasible
minimum, but the contact equation gives no first-order direction towards
it at the published start. For a row `r(x) = 0`, SQP asks for a step `s`
satisfying `J(x)s = −r(x)`. If the row is violated and its gradient vanishes,
that equation has no solution. The nonlinear row can still improve at second
order. The experiment below tested a way to find such a step. **The curvature
probe is experimental and is absent from the stock solver.**

## Native examples

These are local ASCEND runs with the A4SQP code at `162e60c1` using
Lagrangian BFGS, and IPOPT 3.11.9 with exact Hessians. The FLETCHER
comparison sets IPOPT's relative tolerance to 1e−7. At its default tolerance
the original expression reached the same objective but IPOPT reported
acceptable convergence, which the native driver treated as failure.
The table uses each model's analytical self-test. These runs are separate
from the [CUTEst matrix](CUTEST_PROGRESS_160.md).

| Model | A4SQP at original start | IPOPT at original start | Both at separated start |
|---|---|---|---|
| FLETCHER, original SIF expression | Line search failed | Passed | Passed, objective 11.656854 |
| FLETCHER, squared determinant | Line search failed | Passed | Passed, objective 11.656854 |
| [Outward slides](../../models/test/a4sqp/crossed_slides.a4c) | Line search failed | Stationary at 2 J, failed energy check | Passed, 1 J |
| Bidirectional slides | QP limit | Local infeasibility | Passed, 0.845299 J |
| [Two roots](../../models/test/a4sqp/two_roots.a4c) | QP limit | Iteration limit | Passed, either root with t = 0 |

The slides show why solver status alone is insufficient. With outward
travel the equal displacements `u = v = 1 m` satisfy the link equation.
They **maximise** the energy on the feasible arc, since `u² + v² = 1 + uv`
in metre coordinates and `uv ≤ (u² + v²)/2`. The minimum is at either
end of the arc. The bidirectional and scalar controls put the singular
point inside the bounds, so pushing a starting point away from a bound
cannot by itself resolve the zero gradient.

From the repository root, omit `-r` for the deliberately difficult A4SQP
start. Use `-r ipopt` for IPOPT at that start. The two separated methods
change only the starting coordinates for the selected solver. FLETCHER
starts at (3, 3, 2, 1), the slides at (0, 0.8 m) and the scalar at v = 0.8.
Each still violates its nonlinear equality.

```sh
dir=models/test/a4sqp
./a4 run "$dir/fletcher.a4c" -r ipopt
./a4 run "$dir/fletcher.a4c" -m fletcher_square -r separated_start
./a4 run "$dir/crossed_slides.a4c" -r separated_start
./a4 run "$dir/crossed_slides.a4c" -m crossed_slides_bidirectional -r ipopt_separated
./a4 run "$dir/two_roots.a4c" -r separated_start
```

The [vessel](../../models/test/a4sqp/vessel_a4sqp.a4c) illustrates a different
difficulty. A tangent step exists but the resulting volume error can make
an otherwise productive step too expensive. Its A4SQP example enables
second-order correction and caps the penalty. Both the default method
and `-r ipopt` passed the geometry and cost checks.

## Historical curvature experiment

At `7bd6d156` all three stock A4SQP profiles took six iterations on each ordinary FLETCHER attempt and stopped at the same point, approximately (2.000122, 2.000122, 1, 1). The nonlinear equality is still violated by one. Writing its residual as `1 − (x₁x₄ − x₂x₃)²/(x₁² + x₂²)` shows why. The determinant vanishes both at the all-ones start and at the stall. Its square has zero gradient there, so the linearized equality demands a reduction of one from a row of zeros. Switching on second-order correction gives the same stalled endpoints. Forcing the CRESC feasibility repair first also fails its handoff test in the exact-objective profile. [Original FLETCHER SIF](https://github.com/ralna/SIF/blob/master/FLETCHER.SIF)

**A recovery using constraint curvature.** An isolated solver build waits for terminal line-search failure, exactly one violated equality with negligible scaled Jacobian, and the other rows within tolerance. It estimates the Hessian of the signed row residual by differencing Jacobians, then tries both signs of its most negative eigenvector. Each trial is projected onto the variable bounds and the other linearized constraints. At the stalled point the lowest eigenvalue is about −2.50. The two projected trials reduce the norm of the actual constraint violations from 1 to 0.9780 and 0.9913. The larger reduction selects the first point. The selection uses only model callbacks and works with first derivatives.

| Solve from the published start | Returned SIF objective | Maximum violation | Signed stationarity | Outcome |
|---|---:|---:|---:|---|
| Stock, all three profiles | 4.00048830 | 1 | 2.00012 | Line-search failure |
| Experimental, all three profiles | 11.65685424949 | 0 | 9.29e-8 | Strict success |

Each successful run used nine Jacobian callbacks for the curvature estimate, two projection QPs, two constraint evaluations to choose the trial, and nine more SQP iterations using Lagrangian BFGS. A native ASCEND translation of the SIF expression reproduced both the stock stall and the recovery. A second translation using the algebraically simplified squared determinant did too. Their recovered endpoints had maximum violation below 9e-16 when re-evaluated by CUTEst.

There is an independent check on objective quality. Write `a,b,c,d` for the four coordinates and `p=ab`. The bounds and linear rows imply `a,b ≥ 2`, `1 ≤ d ≤ b−1` and `d ≤ c ≤ a−1`. Thus `bc−ad ≤ ab−a−b`. For the opposite sign, `ad−bc ≤ (a−b)d`, which is nonpositive when `a ≤ b` and otherwise at most `(a−b)(b−1) ≤ ab−a−b`. The equality gives `|ad−bc| = sqrt(a²+b²)`. Hence `p ≥ a+b+sqrt(a²+b²) ≥ (2+sqrt(2))sqrt(p)`. The lower bound `p ≥ (2+sqrt(2))²` is attained at `a=b=2+sqrt(2), c=1+sqrt(2), d=1`, matching the recovered point. Arbitrarily increasing the first coordinate by one at the stall instead led BFGS to another verified stationary point with objective 19.52537.

### Comparison with photovoltaic maximum power

The native model also optimizes a product, through the equality `P_pv = V_pv I_pv`. Its nine-by-ten equality Jacobian has rank nine at the supplied start and at the failed exact-Lagrangian endpoint. The following paired runs used the original native start, supplied scales, 200 major iterations per attempt and a 200,000-call allowance. The reference maximum from the diode law is 87.7630706 W. Counts include presolve and exclude the independent audit. [Native PV model](../../models/johnpye/pv_mppt.a4c)

| Native PV profile | Correction off | Correction on |
|---|---|---|
| Lagrangian BFGS | Verified, 870 calls | Verified, 870 calls |
| Exact objective | Verified, 192,934 calls | Verified, 192,934 calls |
| Exact Lagrangian | Iteration limit, 190,333 calls, violation 0.761 | Verified, 12,611 calls, violation 1.79e-7 |

### Scope and controls

Screening the 480 saved development outcomes and replaying the six size- and status-eligible cases triggered probes only on FLETCHER, once for each profile. BURKEHAN retained its failure and its callback counts. An independent native control with `v²=1` at zero stops on a QP iteration limit. Allowing that terminal status too recovered a root, while `v²=−1` had no improving curvature and `v⁴=1` was too flat for the test. The sample supports a bounded singular-row fallback for small models. It gives no estimate of its success rate on larger models or with several violated rows. The local archive `~/Download/ascend-acop/fletcher-study.tar.gz` contains the isolated solver source, replay script, native controls and measurements. The published matrix describes the stock solver.

### Independent native examples

Two spring-loaded slides on guides 60 degrees apart carry a one-metre rigid link. Their squared separation is `u² − uv + v²`. Starting both slides at the intersection gives a length-squared residual of −1 m² and a zero Jacobian. With identical springs and outward-only travel, the energy in joules is `u² + v² = 1 + uv ≥ 1` for feasible coordinates expressed in metres. Either axis attains this lower bound. The scalar control from the earlier archive also has a runnable model and checks both the root and the objective. [Crossed slides](../../models/test/a4sqp/crossed_slides.a4c), [scalar control](../../models/test/a4sqp/two_roots.a4c)

| Model and start | Stock A4SQP | FLETCHER line-search recovery | Recovery also enabled at a QP iteration limit |
|---|---|---|---|
| Outward slides, both at zero | Line-search failure, violation 1 | Four Jacobian probes and four SQP retry iterations, 1 J | Same |
| Outward slides, second pin at 0.8 m | Verified 1 J | Verified 1 J, no probe | Same |
| Bidirectional slides, second spring twice as stiff, both at zero | QP iteration limit | Same | Violation falls to 5.12e−5 on the probe, retry reaches its 50-iteration limit |
| Scalar control, `v² = 1` at zero | QP iteration limit | Same | Five Jacobian probes and one retry iteration, `v ≈ −1`, `t = 0` |

All four comparisons used Lagrangian BFGS. The outward-slide recovery returned `u = 0`, `v = 1.0000000014 m`. The squared-length residual and energy error were both below 3e−9 in SI units. For the bidirectional case, a separate diagnostic build changed only the retry cap from 50 to the model's allowance of 200. It converged after 92 retry iterations and passed the analytical energy check of `2 − 2/√3 ≈ 0.845299 J`. These purpose-built models exercise the recovery independently of the CUTEst matrix.

### Replaying the historical prototype

The commands below require the local study archive and the example files above copied into the old checkout. From the built Linux checkout at `7bd6d156`, the following Bash commands reproduce the native runs using the archived experimental source, the existing LAPACK-enabled solver objects and the local HiGHS library. Each successful run executes the model's `self_test`.

```bash
src=solvers/a4sqp
builddir=$(mktemp -d)
tar -xOf ~/Download/ascend-acop/fletcher-study.tar.gz fletcher-study/a4sqp_c.c > "$builddir/a4sqp_c.c"
gcc -O2 -fPIC -fvisibility=hidden -DA4SQP_WITH_LAPACK -I. -I"$src" \
    -c "$builddir/a4sqp_c.c" -o "$builddir/core.o"
gcc -shared "$builddir/core.o" "$src"/a4sqp_{core,hessian,lsq,lsq_continuation,qp_highs,scale,trust,view}.os \
    -L"$HOME/.local/lib" -lhighs -llapack -lblas -lm -o "$builddir/liba4sqp.so"
export LD_LIBRARY_PATH="$HOME/.local/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
slides=models/test/a4sqp/crossed_slides.a4c
./a4 run "$slides"                       # stock, expected line-search failure
./a4 run "$slides" -r separated_start    # stock control, expected success
LD_PRELOAD="$builddir/liba4sqp.so" ./a4 run "$slides"
LD_PRELOAD="$builddir/liba4sqp.so" ./a4 run models/test/a4sqp/two_roots.a4c
LD_PRELOAD="$builddir/liba4sqp.so" ./a4 run "$slides" -m crossed_slides_bidirectional  # capped retry
```
