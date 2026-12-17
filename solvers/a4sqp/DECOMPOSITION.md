# Native A4SQP decomposition

Choose a mode in an ASCEND method. The optional progress log shows how
many equations are solved before, during and after optimisation.

```ascend
SOLVER A4SQP;
OPTION decomp 'CHECK';
OPTION progress_log TRUE;
SOLVE;
```

| Mode | Before SQP | After a successful SQP solve |
| --- | --- | --- |
| `OFF` (default) | Keep the full problem | No further solve |
| `PRE` | Solve equations determined by fixed inputs | No further solve |
| `QUICK` | Apply PRE and set aside unbounded downstream blocks | Solve and verify those blocks |
| `CHECK` | Apply PRE and set aside downstream blocks, including bounded outputs | Solve and verify those blocks, their bounds and associated inequalities |

## Choosing between QUICK and CHECK

Use `QUICK` when a downstream limit could change the design. SQP keeps
the finite bounds, active included inequalities and the equations needed
to calculate their values. Both bounds on a deferred variable must be
infinite under the native decomposition test. Common ASCEND limits such
as ±1e20 and ±1e50 keep a variable in OPT. If every output has such
bounds, `QUICK` gives the same reduction as `PRE`. This classification is
conservative. The numerical core separately treats bounds beyond its
`nlp_lower_bound_inf` and `nlp_upper_bound_inf` thresholds (default
−1e19 and 1e19, inclusive) as absent.

Use `CHECK` when you expect the downstream limits to be satisfied at
the optimum. An inequality involving a deferred output is checked after
optimisation, including when it also uses an optimisation variable.
Bounds and inequalities on retained variables alone stay in SQP.
If a deferred limit is violated, A4SQP reports the variable and its
allowed range or the inequality and its violation. It fails the solve.
Run again with `QUICK` to let those limits change the design.

Both modes can fail if QRSlv cannot solve a downstream equation. For
example, an unbounded variable in `z = sqrt(y - 10)` has no real solution
at `y = 4`. Use `PRE` or `OFF` to keep the downstream equations in SQP.
Failure at one design does not prove that the full problem is infeasible.

## How the partition works

1. **PRE.** At presolve, libascend's `slvDOF_eligible` identifies the part
   of the equality system that depends on free choices. QRSlv solves
   the square complement once. If this fails verification, A4SQP
   restores the starting values and uses the full problem.
2. **OPT.** A4SQP protects the selected objective and the design inputs.
   If a square QRSlv solve preceded the release of design variables, its
   assigned columns come first in the solver list. A4SQP keeps the
   newly released inputs in OPT. This matters when the objective is a
   calculated quantity such as cycle efficiency. Without a prior
   assignment, objective variables and the remaining structural
   degrees of freedom determine the split. Equations can be solved in
   either direction. To specify a particular design input, solve with
   it fixed in QRSlv, then free it on the same system before using A4SQP.
3. **POST.** A4SQP treats the protected variables as inputs in a private
   copy of the remaining equations. It uses `slvDOF_eligible` to keep
   underdetermined variables in OPT and `slvDOF_structsing` to keep the
   equations required by excess rows. QRSlv partitions and solves the
   remaining square subsystem after SQP. POST can exist even if PRE is
   empty.

Both QRSlv solves use private lists and incidence. They share model
values and external function caches. The parent's fixed flags and solver
indices are preserved. A square block can have multiple roots, so
starting values can affect the result.

A4SQP checks for finite values within the original variable bounds and
absolute equality residuals at most `feas_tol`. It also checks each
deferred inequality against `feas_tol` in the original relation units.
The variable bound check has no such tolerance. A failed POST solve or
check restores the deferred values and residuals and leaves the OPT
point available for diagnosis. There is no automatic repartitioning or
retry. A user interrupt stops the solve.

## Example

In [a4sqp_post](../../models/test/a4sqp/decomp_blackbox.a4c), `b = x + 1`
and `b <= 3` limit the best value of `x` to 2. With `QUICK`, QRSlv solves
four unbounded reporting equations in three blocks.

1. A blackbox calculates `y = 2*x`.
2. A square root gives `z = sqrt(y + 5)`.
3. The equations `u + v = z + 2` and `2*u - v = 1` jointly determine
   `u = 2` and `v = 3`. They form one coupled block.

The log reports `decomp pre=1 pre_blocks=1 opt_vars=4 opt_rels=4 post=4 post_ineq=0`
and then `decomp post=4 post_blocks=3 post_ineq=0`.

Adding `z <= 2.8` as an upper bound puts the first two blocks back in OPT
at the next `QUICK` presolve and changes the optimum to `x = 1.42`. The
coupled block remains in POST. A finite bound on `u` instead keeps all
three blocks in OPT, even when that bound is loose.

The `check_limits` variant adds a direct constraint `x <= 2.5`. After
releasing `x` from the square assignment, `CHECK` reaches `x = 2.5`,
then reports violations of the bounds on `b` and `u` and the inequalities
`q_limit` and `mixed_limit`. Running with `QUICK` enforces those limits
and returns `x = 2`.

## The formulation affects the numerical problem

For example, minimise `(x-3)^2` over `0 ≤ x ≤ 10` from `x = 1`, with
`y = 1` initially if present. These formulations have the same solution
at `x = 2`. In a native test with `generic_real` variables, both AUTO and
BFGS gave the following iteration counts. They illustrate the effect of
the formulation on this problem only.

| Limit | Variables | Constraint rows | Iterations with OFF or QUICK | CHECK |
| --- | ---: | ---: | ---: | --- |
| `y = x^2`, upper bound 4 on `y` | 2 | 1 | 26 | Rejected `y = 9` at `x = 3` |
| `y = x^2`, `y <= 4` | 2 | 2 | 26 | Rejected `y = 9` at `x = 3` |
| `x^2 <= 4` | 1 | 1 | 8 | Converged at `x = 2` |
| Upper bound 2 on `x` | 1 | 0 | 1 | Converged at `x = 2` |

The [ASCEND adapter](asc_a4sqp_view.c) maps a relation to its left
side minus its right side, with a lower or upper limit of zero for an
inequality. The numerical problem treats strict inequalities as
non-strict. The [CUTEst adapter](cutest/a4sqp_main.c) receives separate
limits on variables and constraint values, including two-sided rows.
For example, CUTEst's DEMBO7 row C0 enforces `0 ≤ throughput − 50 ≤ 200`.
The [ASCEND port](../../models/test/a4sqp/dembo7.a4c) defines a score
equal to throughput and bounds that variable between 50 and 250.
This adds a variable and an equality. Compare the original objective
and feasibility at a common point when checking a translation.

## Transferring a bound to OPT

Bound substitution (policy 4) is a separate idea. Neither POST mode
does it automatically. When a bounded output depends on a single design
variable through an affine equation, a model can impose the equivalent
bound directly and leave the output in POST.

For example, the [Brayton model](../../models/test/a4sqp/brayton.a4c)
uses the [pump equation](../../models/johnpye/fprops/rankine_fprops.a4c)
`inlet.p + dp = outlet.p`. The inlet is fixed at 7.4 MPa. Suppose the
pressure rise must be at most 20 MPa. These two assignments after the
`pressure` method impose the limit and transfer it to the design variable.

```ascend
PU.dp.upper_bound := 20 {MPa};
PU.outlet.p.upper_bound := PU.inlet.p + PU.dp.upper_bound;
```

The new pressure limit of 27.4 MPa tightens the model's 60 MPa upper
bound. In general, intersect the implied bounds with the existing ones.
With the [pressure benchmark settings](benchmarks/README.md#native-regenerative-co₂-cycle)
the following three runs used the same QRSlv starting point.

| Mode | Upper limits imposed | OPT equations | Result |
| --- | --- | ---: | --- |
| `CHECK` | Pressure rise only | 16 | Failed the check at a pressure rise of 22.494 MPa |
| `QUICK` | Pressure rise only | 48 | 27.4 MPa discharge, 20 MPa rise, 4 iterations |
| `CHECK` | Pressure rise and implied discharge limit | 16 | 27.4 MPa discharge, 20 MPa rise, 4 iterations |

For a general explicit output `y = f(x)` with `L ≤ y ≤ U`, SQP could
keep a bounded row instead. If ASCEND's residual is `r = y - f(x)`,
holding `y` at a reference value `y₀` gives the equivalent constraint
`y₀ - U ≤ r(x,y₀) ≤ y₀ - L`. This would reuse the model residual and
its derivatives with respect to `x`. It would still evaluate `f` during
SQP. This shortcut requires the inputs to be available in OPT or PRE
and the output to have no other retained uses.
