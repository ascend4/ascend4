# A4SQP banded Hessian benchmark

This Linux benchmark isolates the cost of solving a problem with a narrow
positive definite Hessian through the C callback API. Each variable has
bounds of ±10. With `d[i] = x[i] - 1`, the objective is

    sum(i=0..n-1, d[i]^2/2 + d[i]^4/4)
      + sum(i=1..n-1, (x[i] - x[i-1])^2/2).

The unique minimizer is the all-ones vector. The callback splits the
off-diagonal coefficients between the two triangles to exercise duplicate
handling. The default start repeats 0, 0.1, 0.2. The optional `stationary`
argument starts at the solution to isolate setup and convergence checks.

## Running it

From the repository root with HiGHS available, build the core and driver.
Adjust the library paths if HiGHS is installed elsewhere.

```sh
export LD_LIBRARY_PATH="$PWD/solvers/a4sqp:$HOME/.local/lib:${LD_LIBRARY_PATH:-}"
export OPENBLAS_NUM_THREADS=1
scons -j4 HIGHS_PREFIX="$HOME/.local" solvers/a4sqp/liba4sqp.so
gcc -O2 -Wall -Wextra solvers/a4sqp/benchmarks/chain.c \
    -Lsolvers/a4sqp -la4sqp -lm -o /tmp/a4sqp-chain
(
    ulimit -v 512000
    /tmp/a4sqp-chain 4096 stationary
    for n in 1024 2048 16384 50000; do
        /tmp/a4sqp-chain "$n"
    done
)
```

The driver uses `EXACT_OBJ` and `kkt_convergence=1`, leaving recovery
enabled. Each process reports CPU time inside `A4SqpSolve` and its own peak
resident memory. For comparisons, run the same binary with the other core
library directory first on `LD_LIBRARY_PATH`. Use only the first three
sizes in the table with the old library to avoid large dense allocations.

## Local measurements

Single runs with GCC -O2, Linux x86-64. Times depend on machine load.
The 4,096-variable stationary runs took zero iterations. All other runs
took four iterations and reached a KKT residual of 6.22e-8. Both versions
returned identical hexadecimal objectives for every common case.

| Variables and start | CPU seconds at 586aad50 | Banded CPU seconds | Peak KiB at 586aad50 | Banded peak KiB |
|---|---:|---:|---:|---:|
| 4,096 stationary | 0.093 | 0.00039 | 268,416 | 6,272 |
| 1,024 | 2.49 | 0.00085 | 38,512 | 6,144 |
| 2,048 | 23.53 | 0.00165 | 100,476 | 6,528 |
| 16,384 | — | 0.016 | — | 11,584 |
| 50,000 | — | 0.055 | — | 24,264 |

## Scope

The solver estimates bandwidth from the scaled entries at every evaluation.
It uses the compact representation when the lower bandwidth including the
diagonal is at most one quarter of the dimension and unshifted Cholesky
passes the usual pivot test. For width `w`, factorization uses O(nw) space
and O(nw²) arithmetic. This chain has width two and its Newton steps fit
the bounds, so it also exercises the direct QP shortcut.

Each deferred backup BFGS update costs two n-vectors. If a backup is needed
or the next pair would exceed half a dense matrix, A4SQP replays the pairs
in order into a dense model. Wide or indefinite Hessians, some curvature
corrections and ordinary BFGS still use dense storage. Constraint projection
can also fill in. Variable ordering matters. A sparse matrix with distant
couplings can have a large bandwidth.

The CUnit cases `solver_a4sqp.a4sqp_banded_exact` and
`solver_a4sqp.a4sqp_projection_basis` check numerical behavior separately
from timing. The first case also forces an indefinite step and checks the
replayed secant slope before exact Newton resumes.

## Native ASCEND comparison

[The native chain](native_chain.a4c) uses the same objective with a uniform
start of 0.1. Run it from the repository root after building both ASCEND and
the solver. Change `n` in the model to try another dimension.

```sh
./a4 run solvers/a4sqp/benchmarks/native_chain.a4c
./a4 cutest compiler_relation.hessian_vector solver_a4sqp.a4sqp_native_sparse_hessian solver_a4sqp.a4sqp_sparse_hessian_assembly
```

The [native structure pass](../asc_a4sqp_hessian.c) reads the compiled
postfix expressions once per solve. Addition preserves pairs already
identified inside its operands. Multiplication adds cross pairs, division
also couples denominator variables, and functions and powers conservatively
couple their inputs. All diagonals remain present, including for linear
terms. The solver never uses numerical zeros to eliminate structural entries.
Unsupported patterns and nearly full triangles use dense packing. The
pattern cannot make second derivatives available for unsupported relations.

The adapter builds one reverse AD tape per contributing relation at each
Hessian evaluation. It reuses the tape for successive directions and
releases it before returning. With one direction per row, storage on
this chain grows linearly but differentiation work remains quadratic.

### Local checks against 091fca40

Elapsed seconds from presolve to solver return, with the least-squares
presolve disabled. These are single local runs of the native model using
ascpy. To separate allocation tracing overhead from differentiation cost,
the reverse AD translation unit used the ordinary allocator in all three
builds. The rest of this ASCEND build had memory debugging enabled. The
middle column of timings includes caching the variable column map per
relation evaluation. All three builds took four steps with matching
nonzero Hessian entries and final values.

| Variables | Full entries | Sparse entries | Baseline (s) | Sparse and mapped (s) | With tape reuse (s) |
|---|---:|---:|---:|---:|---:|
| 512 | 131,328 | 1,023 | 1.51 | 1.00 | 0.27 |
| 1,024 | 524,800 | 2,047 | 7.95 | 4.07 | 1.08 |

A separate regression comparison ran both exact modes on 32 native
models with `try_lsq=OFF`. All 64 runs matched on solver convergence
status, final model audit and the sequence of hashes of nonzero Hessian
coordinates and values across 5,766 evaluations. Both versions reported
convergence on 50 runs. The table shows how many entries the callback
declared per evaluation, including potential zeros.

| Model | Full lower triangle | Exact objective | Exact Lagrangian |
|---|---:|---:|---:|
| CONT6_QQ | 8,001 | 175 | 175 |
| AIRPORT | 3,570 | 1,806 | 1,806 |
| DALLASS | 1,081 | 46 | 46 |
| DISC2 | 406 | 28 | 48 |
| DEMBO7 | 153 | 17 | 36 |

The checked-in ACOPP14 and ACOPP30 models failed to instantiate on this
build and are excluded. Separate tests with expanded topology used the
same 15-iteration limit per attempt for both builds. The objective and
Lagrangian patterns respectively used 38 and 132 entries out of 741 on
ACOPP14, and 72 and 266 out of 2,628 on ACOPP30. These checks compare
derivatives and endpoints independently of whether an optimum was reached.

### Hessian colouring experiment against 354da451

The native adapter greedily colours the symmetric sparsity graph once per
solve. Columns that share a structural row must have different colours.
For each colour, seed its variables with one and the rest with zero.
Each component of the resulting Hessian-vector product then contains at
most one contribution. On the chain, columns 1, 4, 7, … can share a seed,
as can 2, 5, 8, … and 3, 6, 9, …. Three sweeps recover the entire matrix.
The compiler supplies the product on a retained tape. The solver handles
colouring, fixed variables and assembly.

The prototype uses the combined pattern for the selected Hessian mode.
It skips small or dense graphs and bounds the work of visiting neighbours
of neighbours. Each relation needs at least eight incidences and at least
twice as many incidences as colours. Small relations can therefore still
use individual rows within a coloured Lagrangian. Products are buffered
until recovery succeeds so a failed sweep can retry with individual rows.
Correct recovery relies on the symbolic pattern including every possible
nonzero. A missing pair could alias another entry of the same colour.

Local medians of three runs per build, in milliseconds from presolve
through solver return. The last two columns time just the Hessian value
callbacks summed over a solve. Both builds used the allocator settings
described above, `EXACT_OBJ` and `try_lsq=OFF`. Timings include the cost
of setting up the graph in the solve columns. Each chain solve evaluated
four Hessians and DALLASS evaluated 18.

| Model | Sweeps per Hessian | Solve, rows | Solve, colours | Hessian, rows | Hessian, colours |
|---|---:|---:|---:|---:|---:|
| Chain 128 | 128 → 3 | 16.9 | 2.55 | 14.8 | 0.71 |
| Chain 512 | 512 → 3 | 257 | 9.26 | 251 | 3.14 |
| Chain 1,024 | 1,024 → 3 | 1,067 | 17.5 | 1,055 | 6.12 |
| Chain 2,048 | 2,048 → 3 | 4,502 | 36.4 | 4,474 | 13.1 |
| DALLASS | 46 → 1 | 59.4 | 44.0 | 11.2 | 0.91 |

The chain favours this method because one long, sparse objective dominates
the solve. Across the same 64 native runs as above, 12 used colouring.
The total dropped from 122,546 row sweeps to 77,198 row sweeps and 1,876
products. Sweep costs vary with expression length. CONT6_QQ in exact
objective mode alone accounted for 37,440 of the 43,472 sweeps saved.
In a separate CONT6_QQ run limited to ten iterations per attempt,
Hessian time fell from 4.74 ms to 0.49 ms, while total time stayed near
1.25 seconds. Other work dominated.

All 5,766 Hessian callback hashes, final audits and convergence flags
matched. Additional 64-variable checks took one sweep for a diagonal
objective and seven for an 8 by 8 grid. A star, a dense objective and
the two expanded ACOPP models retained individual rows. Twelve generated
32-variable models with shuffled incidence order, fixed coefficients
and mixed nonlinear terms matched in both exact modes over five iterations
per attempt. These short runs checked derivative recovery and endpoints.

## Native regenerative CO₂ cycle

From a built ASCEND tree with ascpy, QRSlv, A4SQP, extpy, matplotlib and
the FPROPS external functions available, run the following from the root.
Use the Python interpreter used to build ascpy.

```sh
export LD_LIBRARY_PATH="$PWD:$PWD/solvers/a4sqp:$HOME/.local/lib:${LD_LIBRARY_PATH:-}"
export ASCENDSOLVERS="$PWD/solvers/qrslv:$PWD/solvers/a4sqp"
export ASCENDLIBRARY="$PWD/models"
export PYTHONPATH="$PWD/ascxx:$PWD/pygtk:$PWD/models/johnpye/fprops/python"
export OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1 MPLBACKEND=Agg
python3 solvers/a4sqp/benchmarks/brayton.py
python3 solvers/a4sqp/benchmarks/brayton.py --decomp OFF
python3 solvers/a4sqp/benchmarks/brayton.py --decomp QUICK
python3 solvers/a4sqp/benchmarks/brayton.py --decomp CHECK
python3 solvers/a4sqp/benchmarks/brayton.py --decomp EXPAND
python3 solvers/a4sqp/benchmarks/brayton.py --decomp EXPAND --case pressure_limit
```

The benchmark defaults to `PRE`. A4SQP itself defaults to `OFF`.
Each case starts from a fresh QRSlv solution at 50 MPa and 10 K
(48.7779% efficiency). The script checks convergence, efficiency,
design point and energy balance. Times cover the A4SQP call including
its presolve and POST checks. Use `--case pressure`, `--case pinch` or
`--case pressure_limit` to run a single case.

| Free specification | Range | PRE rows of 53 | Expected optimum | Efficiency |
|---|---|---:|---:|---:|
| Compressor discharge pressure | 10–60 MPa | 5 | 29.895 MPa | 49.7922% |
| Regenerator minimum approach | 5–50 K | 31 | 5 K | 49.3919% |

The pressure optimum agrees with a separate fixed-pressure QRSlv sweep.
The pinch optimum is a bound on an efficiency problem without a cost model.
Both use AUTO with first derivatives and BFGS. The pressure case uses
start-value scales because the initial pressure changes are 42.6 MPa
with nominal magnitudes near 0.1 MPa. With default scaling the original
solve took zero steps despite a nonzero efficiency slope. Scaling alone
still gave short steps as the penalty for nonlinear infeasibility grew.
The script enables feasibility corrections and limits penalty growth for
this case. It requires two consecutive acceptable iterates at 1e-6.
These settings are local to the benchmark.

### A downstream pressure limit

The optional `pressure_limit` case caps the pressure rise at 20 MPa.
The 7.4 MPa inlet makes the best feasible discharge pressure 27.4 MPa.
`CHECK` rejects the original optimum, which requires a 22.494 MPa rise.
Running `--decomp CHECK --case pressure_limit` therefore exits with an error.
`EXPAND` adds only `PU.dp` and its defining equation to OPT, leaving
31 equations in POST. The first solve took 18 iterations and the retry
took three. `QUICK` enforced the bound from the start and took four
iterations. Both reached about 49.7595% efficiency. The default two
cases have no violated POST limits, so `EXPAND` follows the same path as
`CHECK` for them.

### Regenerator cost sensitivity

The separate [cost example](../../../models/test/a4sqp/brayton_cost.a4c)
keeps heat input at 353 kW and compressor discharge pressure at 50 MPa.
It varies the regenerator pinch from 5 to 50 K. The original model
supplies no equipment prices, so the example varies the regenerator's
share $s$ of annual cost at the 10 K reference design.

Assume equal operating hours, all other annual costs constant and
annualised exchanger cost proportional to conductance. For net power
$W$, relative cost per unit of electricity is

$$
  J = (1-s+s\,UA/UA_0)\,W_0/W .
$$

QRSlv supplies $W_0$ and $UA_0$ at 10 K. Going from 10 to 5 K gains
1.26% in net power and requires about 25% more conductance. Those two
designs break even near a 5% cost share. The optimum can lie between
them. Compare costs **within** each scenario, where 1 is the reference.

| Assumed share | Optimum pinch (K) | UA (kW/K) | Net power (kW) | Relative unit cost |
|---:|---:|---:|---:|---:|
| 0% | 5.00 | 12.243 | 174.35 | 0.98757 |
| 5% | 7.25 | 10.933 | 173.37 | 0.99904 |
| 10% | 15.56 | 8.163 | 169.84 | 0.99708 |
| 20% | 33.50 | 5.396 | 162.71 | 0.96346 |
| 30% | 50.00 | 4.051 | 156.66 | 0.90602 |

The model integrates $dQ/(T_h-T_c)$ at eight pairs of FPROPS states.
An independent one-dimensional search used recovered heat per kilogram
as the decision variable. At fixed turbine and compressor states, the
boiler duty divided by its specific enthalpy rise gives mass flow and
hence net power. Integrating the same temperature profiles with 32 points
gave optimal pinches within 0.002 K of the eight-point model.

Run the following with the Brayton environment above. The native model
uses 10% and the driver checks all five illustrative shares.

```sh
./a4 run models/test/a4sqp/brayton_cost.a4c -m a4sqp_brayton_cost -r self_test -p DT_RE ua Wdot eta
python3 solvers/a4sqp/benchmarks/brayton.py --case cost --decomp PRE
python3 solvers/a4sqp/benchmarks/brayton.py --case cost --decomp EXPAND
```

All five partition modes passed the five scenarios locally. At 10%,
OFF took 12 iterations with 135 variables, PRE and QUICK took 11 with
104, and CHECK and EXPAND took 15 with 42. The latter two defer 62
outputs, but the hot and cold temperatures still require the FPROPS
calculations in OPT. PRE and QUICK were faster at that share.

### Where the cycle spends its evaluations

These local times are medians of three Python runs per mode with
`MALLOC_DEBUG=0` and analytical callbacks. The equation counts always
sum to 53. `QUICK` retains the same problem as `PRE` because of the
model's finite bounds. See [decomposition details](../DECOMPOSITION.md).

| Case | Mode | PRE | OPT | POST | SQP iterations | Seconds | Stream (p,h) calls | Exchanger profiles |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| Pinch | OFF | 0 | 53 | 0 | 22 | 0.399 | 267 | 65 |
| Pinch | PRE | 31 | 22 | 0 | 22 | 0.269 | 136 | 65 |
| Pinch | QUICK | 31 | 22 | 0 | 22 | 0.270 | 136 | 65 |
| Pinch | CHECK | 31 | 8 | 14 | 8 | 0.031 | 8 | 9 |
| Pressure | OFF | 0 | 53 | 0 | 9 | 4.891 | 5,151 | 678 |
| Pressure | PRE | 5 | 48 | 0 | 9 | 3.897 | 3,966 | 576 |
| Pressure | QUICK | 5 | 48 | 0 | 9 | 3.890 | 3,966 | 576 |
| Pressure | CHECK | 5 | 16 | 32 | 18 | 3.767 | 2,616 | 877 |

For pinch, `CHECK` cut both the iteration count and the number of property
calculations per iteration. For pressure, the smaller problem took twice
as many iterations. The increased number of exchanger profiles offset
much of the reduction in stream evaluations.

Pinch reached strict convergence. Pressure reached the configured
acceptable tolerance. The `CHECK` pressure result was 29.8944 MPa with
a 0.0397 W energy imbalance (benchmark limit 0.1 W). At each returned
`CHECK` design a separate fixed-input QRSlv solve reproduced the
efficiency within 2e-8 in absolute terms. Re-evaluating all 53 equations
with cleared caches also reproduced the stored residuals in both cases.

A separate C probe counted calls to the registered value functions after
clearing the blackbox caches at the QRSlv warm start. The counts include
PRE and POST and exclude the independent verification. The probe used a
local workaround for extpy shutdown. The Python benchmark above uses
the normal extpy module.

For the derivative comparison below, the probe used `PRE` and switched
both derivative pointers between NULL (compiler finite differences)
and the analytical callbacks. Both runs used the corrected Helmholtz
equation of state.

| Case | First derivatives | Iterations | Stream (p,h) calls | Exchanger profiles |
|---|---|---:|---:|---:|
| Pinch | Finite differences | 22 | 228 | 226 |
| Pinch | Analytical | 22 | 136 | 65 |
| Pressure | Finite differences | 11 | 12,237 | 3,611 |
| Pressure | Analytical | 9 | 3,966 | 576 |

Each analytical pinch Jacobian reuses the two limiting fluid states.
In the pinch case, 23 Jacobians saved 23 × 7 whole profiles at the same
iteration count. In the pressure case the line search and iteration
count also changed. Counts are for this run and exclude the cheaper
derivative calls. A stream call can supply four residual rows.

The stream derivatives cover smooth single-phase Helmholtz states and
the incompressible enthalpy model. Unsupported states, including the
two-phase region, request bounded numerical differences. A tied minimum
also uses differences, which may give a directional slope at a kink.
The callbacks provide no second derivatives.

## Native distillation columns

[column.a4c](../../../models/test/a4sqp/column.a4c) extends the four
`solver_column` examples in [column.a4l](../../../models/column.a4l).
Each starts with the original QRSlv mass balance, full thermodynamics
and adiabatic solves and runs the original self-test. The optimisation
varies the reflux ratio from 1 to 1.6, starting at 1.3, with reboil ratio
fixed at 1. It minimises reboiler duty subject to a lower bound on the
light component's mole fraction in the distillate. The simple column
and the C5–C7 demo describe the same separation.

From a built tree with ascpy, QRSlv, A4SQP and HiGHS, use the Python
interpreter used to build ascpy. The default case is `mw` with `EXPAND`.

```sh
export LD_LIBRARY_PATH="$PWD:$PWD/solvers/a4sqp:$HOME/.local/lib:${LD_LIBRARY_PATH:-}"
export ASCENDSOLVERS="$PWD/solvers/qrslv:$PWD/solvers/a4sqp"
export ASCENDLIBRARY="$PWD/models"
export PYTHONPATH="$PWD/ascxx:$PWD/pygtk"
export OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1
python3 solvers/a4sqp/benchmarks/column.py --case mw
python3 solvers/a4sqp/benchmarks/column.py --case mw --allow-disappearance
python3 solvers/a4sqp/benchmarks/column.py --case abc --reference
python3 solvers/a4sqp/benchmarks/column.py --case c567 --decomp QUICK --presolve
```

The progress log on stderr gives the partition. The ascpy instance check
also reports unassigned triple-point constants (`Tt`) in the original
demos. These constants do not enter the active equations.

### What EXPAND brings back

The duty depends on the column balances. The distillate mole fraction
is a downstream calculation. In every case the first solve takes reflux
to 1 and misses the purity specification. `CHECK` reports the violation
and fails, as expected. `EXPAND` adds just the purity variable and its
defining equation, then solves once more. The table counts equations.
Each OPT problem has one more variable than equations.

| Case | OFF | PRE equations removed | OPT with PRE or QUICK | OPT with CHECK | OPT after EXPAND | Remaining POST |
|---|---:|---:|---:|---:|---:|---:|
| Methanol–water (`mw`) | 1,198 | 123 | 1,075 | 627 | 628 | 447 |
| C5–C7 (`c567`, `simple`) | 1,509 | 150 | 1,359 | 809 | 810 | 549 |
| Acetone–benzene–chloroform (`abc`) | 1,573 | 154 | 1,419 | 865 | 866 | 553 |

These counts use the default two-phase simplification. With
`--allow-disappearance`, add 26 equations to OFF and to each OPT block.
PRE and POST counts stay the same. `QUICK` keeps all the bounded
downstream outputs here.

The solver settings are local to the benchmark. The linear objective
uses `EXACT_OBJ`, regularisation
of 1e-6, second-order corrections, a 12,000-iteration QP limit and a
scaled feasibility tolerance of 5e-6. The acetone case uses
`ROW_2NORM_T5` to avoid short steps after expansion.

### Independent checks

In a separate simulation QRSlv fixes the purity at the target and solves
for reflux. Fixed-reflux solves 0.001 either side check that duty and
purity both increase locally. QRSlv also replays the A4SQP reflux with
the original phase equations. The benchmark checks the design against
the reference within 1e-4 in reflux, 1e-5 in purity and 5 W in duty.
It allows at most 1e-7 purity shortfall, 1e-5 mol/s component imbalance
and 1 W energy imbalance. The CSV includes the SQP and replayed duties at
the returned reflux. `delta_W` compares the SQP duty with the duty at the
QRSlv purity limit.

Both formulations gave the same EXPAND results to the precision shown.
The iteration counts separate the steps before and after expansion.

| Case | Minimum purity | QRSlv reflux | QRSlv duty (kW) | EXPAND duty (kW) | Difference (W) | SQP iterations |
|---|---:|---:|---:|---:|---:|---:|
| `mw` | 0.965 methanol | 1.112549 | 124.106320 | 124.106319 | −0.001 | 4 + 3 |
| `c567` | 0.700 n-pentane | 1.204010 | 149.960495 | 149.960784 | +0.289 | 3 + 3 |
| `simple` | 0.700 n-pentane | 1.204010 | 149.960495 | 149.960784 | +0.289 | 3 + 3 |
| `abc` | 0.530 acetone | 1.148743 | 150.912192 | 150.912203 | +0.011 | 3 + 2 |

With all phase equations on methanol–water, `PRE` and `OFF` each took
three iterations and returned 124.106324 kW. The smaller `EXPAND`
problems were quicker overall despite taking seven iterations.

### Cost of stationarity checks

The methanol–water `EXPAND` run visits nine complete points across the
two OPT problems. Convergence tests and statistics used to request 23
multiplier fits and 23 gradient projections. Reusing both results at
the same point and activity tolerance reduced each count to nine.

Indexing the active Jacobian by column also made each fit cheaper.
The first fit on the full problem with phase disappearance took 31.0
CPU seconds at `35206a41` and 1.73 after the change. The fitted
multipliers matched on all 19 saved evaluations from the two `EXPAND`
runs and the first full evaluation.

These are single local runs of `column.py --case mw` with
`MALLOC_DEBUG=0` and one BLAS thread. CPU time includes A4SQP presolve,
expansion and POST checks. It excludes initialisation and the independent
QRSlv checks. Reflux, purity, duty and iteration counts matched in each
pair.

| Decomposition | Phase disappearance | Iterations | CPU s at `35206a41` | CPU s after changes |
|---|---|---:|---:|---:|
| EXPAND | Disabled | 7 | 7.85 | 4.04 |
| EXPAND | Enabled | 7 | 31.04 | 5.61 |
| PRE | Enabled | 3 | 215.56 | 12.25 |
| OFF | Enabled | 3 | 315.20 | 17.08 |

### Cost of a zero objective Hessian

The gradient fallback once recovered missing curvature. In a replay of
`b682454a`, ASCEND returned a zero Hessian for Rosenbrock at `(-1.2, 1)`.
Differencing gradients recovered the diagonal entries 1,330 and 200.
Disabling the fallback broke that test. Applying just the integer-power
reverse AD fix from `2224c4b2` let all 18 active tests from that revision
pass with the fallback disabled. The current [Rosenbrock
test](../../../ascend/solver/test/test_a4sqp.c) checks the derivatives
directly.

The column objective is a single SQP variable divided by 100 kW. Its
gradient is constant, so its Hessian is exactly zero. Duty varies
nonlinearly with reflux through the column equations. Differencing the
objective gradient alone cannot recover that constraint curvature.

The [native adapter](../asc_a4sqp_hessian.c) supplies
explicit zeros on the diagonal because an empty pattern asks the core
for the identity matrix. At `0916c2be`, when every supplied entry had
magnitude at most 1e-18, `EXACT_OBJ` would build a dense Hessian by
differencing gradients in **every** coordinate, then extract the requested
sparse entries. Each perturbation caused ASCEND to recalculate all the
retained residuals and their Jacobian.
For methanol–water, four steps with 628 variables and two with 629
account for `4 × (2 × 628 + 1) + 2 × (2 × 629 + 1) = 7,546` extra
gradient calls, including the calls to restore the original points.

These timings predate the [phase corrections](#phase-disappearance).
At `84013e28`, the simplified methanol–water model took 37 steps with
`PRE` or `QUICK` and six with `EXPAND`. In a local instrumented `EXPAND` run, calls to
[`a4sqp_view_capture_derivatives`](../asc_a4sqp_view.c) fell from
7,594 to 48 and CPU time from 31.1 to 11.0 seconds.
All four cases returned identical designs and iteration counts with
the supplied Hessian. The times below are single runs with
`MALLOC_DEBUG=0`, including SQP presolve, expansion and POST verification.
Initialisation and independent QRSlv checks are excluded.

| Case | Mode | Previous CPU s | CPU s with supplied zeros |
|---|---|---:|---:|
| `mw` | QUICK | 483.7 | 227.2 |
| `mw` | EXPAND | 28.2 | 9.6 |
| `c567` | EXPAND | 65.8 | 31.3 |
| `simple` | EXPAND | 73.1 | 41.6 |
| `abc` | EXPAND | 70.7 | 34.4 |

The full `OFF` problem was much slower. Before the change it completed
six iterations in a 12-minute trial. In a separate one-step run after
the change, fitting multipliers took 121 CPU seconds and HiGHS took
5 seconds. That measurement predates the [stationarity changes](#cost-of-stationarity-checks).

### Phase disappearance

The benchmark requires both phases on the 13 equilibrium stages,
including the reboiler. It fixes the two phase-disappearance slacks per
stage at zero and excludes their product equations together, as described
in [thermodynamics.a4l](../../../models/thermodynamics.a4l). The feed
is unchanged. In QRSlv sweeps from 1 to 1.6 in steps of 0.1 the smaller
phase fraction on every stage exceeded 0.328. Recheck this assumption
before applying the simplification to a different operating range.

`--allow-disappearance` retains all 26 slacks and their product equations.
At `84013e28`, A4SQP reported convergence on methanol–water after one
iteration at 128.590 kW. QRSlv found 124.106 kW at the purity limit.
The QP left the tray 2 vapour slack at zero. A second-order correction
then moved it about 1.10e-7 from its bound in scaled coordinates.
The implied multiplier was about 1.82e7, giving a complementarity error
of 2.00 against a tolerance of 5e-6. The old test reported zero.

The [small regression](../../../models/test/a4sqp/phase_slack.a4c)
reproduces the false stop with decomposition off. Minimise `x` subject
to `s*(2-x) = 0`, `1 <= x <= 1.8` and `0 <= s <= 1`. At `x = 1.5`,
`s = 3e-8`, the equality residual is 1.5e-8. An equality multiplier of
`1/s` cancels the objective gradient in `x`. The remaining gradient
in `s` is `0.5/s`, which the active lower bound can absorb. Multiplying
by the actual bound gap gives 0.5 for **any** positive starting slack
at this value of `x`.

A4SQP now includes the absolute multiplier times the gap in the KKT
test for both variable bounds and explicit inequalities. When this is
the only test still failing, the QP keeps the small gaps and the line
search evaluates even a step below the usual step tolerance. The
second-order correction retains satisfied equalities with a zero
right-hand side so that fixing another balance respects their
linearisation. The small example reaches `x = 1`, `s = 0`.

When both factors are close to zero, even the multiplier products
can be small. A tiny gradient can still hide a descent direction.
Near convergence A4SQP screens two-variable equalities whose multipliers
contribute to stationarity. For a product of distances to bounds, each
partial derivative times its own signed distance equals the residual.
If both distances are small and both identities hold, A4SQP tries the
exact bounds. It checks that the row and both derivatives vanish, all
constraints remain feasible and the objective has no significant increase.
It then rechecks stationarity. A failed trial restores the original point.

The C5–C7 case exposed a separate problem with the elastic QP. After
expansion, HiGHS reached the 12,000-iteration limit. With second-order
corrections enabled and at most as many rows as step variables, A4SQP
first tries the QP with all model rows and variable bounds, fixing the
artificial violation variables at zero. This took 22 and 26 HiGHS
iterations in isolated replays of the initial and expanded QPs. The
two omitted variables for a row have reduced costs `penalty ± row_dual`.
If either is negative, the step is infeasible, or the solve fails,
A4SQP runs the full elastic QP. Restoration always uses the full QP.

### Crossing a phase boundary

Both phases remain present at the column optima. The
[ethanol–water flash](../../../models/test/a4sqp/phase_flash.a4c)
uses the original thermodynamics equations at one atmosphere. QRSlv
provides an initial state. A4SQP then minimises the squared temperature
error. At 350 K the vapour disappears and its slack reaches 0.12897149.
At 360 K the liquid disappears and its slack reaches 0.09235965. Both
agree with independent fixed-temperature QRSlv solves.

The two-phase start is at 354.3901 K with 50% vapour. With the old
defaults both fits reached the 200-step limit near their starting
temperature. Selecting only `EXACT_OBJ` also exhausted that limit.
The [native defaults](../../../A4SQP.md#native-complementarity-models)
now recognise the phase-fraction times slack equations and enable up
to eight second-order corrections. The one-variable quadratic target
also selects `EXACT_OBJ`. Each of the following cases passed six
consecutive solves on the same simulation.

| Model | Initial state | Target (K) | Explicit A4SQP options | Steps |
|---|---|---:|---|---:|
| `a4sqp_cool_flash` | Two phases | 350 | `decomp='PRE'` | 10 |
| `a4sqp_heat_flash` | Two phases | 360 | `decomp='PRE'` | 8 |
| `a4sqp_heat_from_liquid` | Liquid at 350 K | 360 | None | 17 |
| `a4sqp_cool_from_vapour` | Vapour at 360 K | 350 | None | 18 |
| `a4sqp_cool_bfgs` | Vapour at 360 K | 350 | `hessian='BFGS'` | 44 |

The two fits from the two-phase state also took 10 and 8 steps with
`decomp='OFF'`. Two other effects matter when crossing both boundaries.

- At 350 K the liquid molar volume is just 4.16e-5 m³/mol. Using this
  as the step scale left the heating run at 354.56 K after 200 steps.
  The overall volume occurs in one balance and its scaled derivative
  is about 0.17% of the largest in that row. Automatic scaling increases
  its step scale by a factor of 100 and leaves the model nominal intact.
  Enable `progress_log` to see this adjustment.
- With BFGS, cooling from vapour used to stall near 353.50 K. Rounding
  small residuals to zero led to repeated zero steps with a nonzero
  stationarity error. With second-order corrections and KKT checks
  enabled, a zero step at a feasible, nonstationary point now causes
  the next QP to retain the actual gaps. The usual convergence tests
  still apply.

The single-phase starts also illustrate why POST bounds matter. With
`CHECK`, the first OPT problem contains just temperature. The POST solve
follows the original phase branch to a negative slack and the check
fails. With `EXPAND`, the same violation brings 31 variables and their
equations back into OPT, leaving 28 outputs in POST. Heating then takes
six steps in total and cooling takes 13. To reproduce either run, set
`OPTION decomp 'EXPAND';` after selecting A4SQP in the starting method.

The setup method discards any previously built equation list before
enabling equilibrium. This lets QRSlv see the two equations selected
by the `equilibrated` WHEN even if a solver was selected before loading
the starting values.

To inspect the two phase transitions and run the regression tests from
a built tree, use the following commands. The original component data
also produce the `Tt` messages described above.

```sh
./a4 run models/test/a4sqp/phase_flash.a4c -m a4sqp_cool_from_vapour \
    -r self_test --progress -p state.T "state.phase_fraction['vapor']"
./a4 run models/test/a4sqp/phase_flash.a4c -m a4sqp_heat_from_liquid \
    -r self_test --progress -p state.T "state.phase_fraction['vapor']"
./a4 cutest -- --list-failures solver_a4sqp.a4sqp_phase_slack \
    solver_a4sqp.a4sqp_product_corner solver_a4sqp.a4sqp_phase_flash
```

## Native pressure swing adsorption

[psa.a4c](../../../models/test/a4sqp/psa.a4c) varies the high pressure in
the [physical PSA cycle](../../../models/psa/psa_part1_physical.md).
It uses the adiabatic zero-equalisation case with the nonlinear purge
closure. QRSlv first closes the cycle at 225 psia, giving 88.4677% H₂
recovery. The bed geometry, 31.1 mol/s feed (95% H₂) and 15 psia low
pressure stay fixed. The illustrative 150–625 psia range brackets a
recovery maximum while keeping the purge sweep positive. It is a study
range, with no assessment of equipment pressure ratings.

* **Maximise recovery.** The maximum is about **91.13567% at 591.56 psia**,
  giving 26.9260 mol/s net H₂. The peak is flat. The pressures returned
  by A4SQP differ by less than 0.02 psi from the QRSlv reference, with
  recovery fractions agreeing within 3 × 10⁻¹¹.
* **Minimise pressure.** Use the reported 90% recovery as a lower bound
  on the calculated recovery. The first crossing is **309.07682 psia**
  with 26.5905 mol/s net H₂. The target is a design requirement here,
  independent of the recovery implied by the published flow table.

Both cases use the original component and energy balances. The cycle
assumes pure H₂ product and complete regeneration. The period accounts
for throughput. Scheduling, compression costs and equipment economics
are outside this comparison.

### Reproducing the pressure study

From a built tree with ascpy, QRSlv, A4SQP and HiGHS, run

```sh
./a4 script solvers/a4sqp/benchmarks/psa.py
./a4 script solvers/a4sqp/benchmarks/psa.py --reference
./a4 script solvers/a4sqp/benchmarks/psa.py --case pressure --decomp EXPAND --progress
./a4 run models/test/a4sqp/psa.a4c -m a4sqp_psa_recovery -r self_test -p PH recovery Fproduct
./a4 run models/test/a4sqp/psa.a4c -m a4sqp_psa_pressure -r self_test -p PH recovery Fproduct
./a4 cutest -- --list-failures solver_a4sqp.a4sqp_psa
./a4 pytest -q models/psa/test/test_psa_part1_physical.py
```

The [driver](psa.py) runs both designs in all five modes by default.
It samples the original square model at 25 psi intervals with QRSlv,
refines the sampled peak and solves for pressure at fixed recovery on
the rising branch. It then replays every returned pressure in that model.
The Python regression also checks the designs by independent scalar
cycle marching and samples either side of the maximum.

### Effect of the partition

The native examples select `EXPAND` locally and enable second-order
correction. Both use nominal values of 2 MPa for high-side pressures,
1500 mol for the large feed and product amounts and 20 J/(mol K) for
blowdown gas heat capacity. The recovery case allows eight correction
iterations. The pressure case sets both feasibility and step tolerances
to 10⁻⁹. Each mode starts from a fresh simulation.
These are median CPU times from five local runs with one
BLAS thread. They include A4SQP presolve, progress reporting, retries
and POST checks. Initialisation and QRSlv reference solves are excluded.

| Design | Mode | PRE | Final OPT vars × equations | POST | Iterations | CPU (s) |
|---|---|---:|---:|---:|---:|---:|
| Recovery | OFF | 0 | 94 × 93 | 0 | 11 | 0.319 |
| | PRE | 13 | 81 × 80 | 0 | 11 | 0.280 |
| | QUICK | 13 | 81 × 80 | 0 | 11 | 0.281 |
| | CHECK | 13 | 60 × 59 | 21 | 17 | 0.338 |
| | EXPAND | 13 | 60 × 59 | 21 | 17 | 0.338 |
| Pressure | OFF | 0 | 94 × 93 | 0 | 11 | 0.123 |
| | PRE | 13 | 81 × 80 | 0 | 11 | 0.105 |
| | QUICK | 13 | 81 × 80 | 0 | 11 | 0.105 |
| | CHECK | 13 | 1 × 0 | 80 | 1, rejected | 0.002 |
| | EXPAND | 13 | 60 × 59 | 21 | 1 + 16 | 0.122 |

PRE removes 13 equations including the carbon mass, bed heat capacity
and adiabatic heat specifications. QUICK keeps the remaining bounded
outputs in OPT. For maximum recovery, CHECK and EXPAND defer another
21 equations, including product flow, period, exhaust composition and
heat accounting. The smaller OPT system took six extra iterations.

For minimum pressure, CHECK and EXPAND initially see only the pressure
variable. At 150 psia the deferred cycle gives **85.2375%** recovery.
CHECK correctly rejects this point and restores the old outputs.
The driver verifies this rejection, labels the row `post_rejected` and
leaves the A4SQP product and recovery fields blank. The `qr_recovery`
column shows the independent result at 150 psia.

EXPAND promotes the violated recovery bound and its dependencies in
one retry. That brings **59 variables and 59 equations** back into OPT
and leaves the same 21 outputs deferred as in the recovery design.
PRE and QUICK were about 12–14% faster than OFF on these two designs.
EXPAND recovered the active bound automatically, with total CPU time
close to OFF in the pressure case.

### Two numerical checks from the PSA study

* Converting a scaled step back to model units could round the recovery
  to 0.8999999999999998 at its 0.9 lower bound. The line search now
  snaps such a trial to the bound before calling the model.
  The POST check still tests the actual bound.
* Near the flat maximum, a failed line search could repeatedly return
  the same feasible point with a stationarity error above tolerance.
  If the next search fails to move again, A4SQP reduces the trust radius.
  This leaves the first zero step available for testing convergence and
  refining complementarity rows. With this change, 150 consecutive
  recovery solves on the same simulation converged in 17–27 iterations.
