# Forward sensitivities for ASCEND IDA

The `design/ida-sensitivities` branch starts at `python3` commit `6c02e98f`.
Stages 1 to 4 provide **forward sensitivities for regular index-one DAEs
and ODEs**, including ASCEND `INITIAL`, isolated crossings, same-time
action sequences, real event memory and changes of active equations.
Each differential state must keep its corresponding derivative.
The result contains nominal trajectories, sampled Jacobians and
[event derivatives](#boundary-events). Start with the
[command line](#running-from-the-command-line) or the [Python example](#python-example).
[Adjoints](#backward-propagation)
remain future work. The [standalone experiment](benchmarks/sensitivity.c)
tests the forward and reverse mathematics separately.

## Using the implementation

Use the existing `IDA` engine. One build links one SUNDIALS solver library.

| `IDA_BACKEND` | Configuration when the IDA engine is enabled |
|---|---|
| `AUTO` (default) | Try IDAS with its forward API, then plain IDA. If neither works, report the optional engine as unavailable. |
| `IDA` | Require plain IDA even when IDAS is available. |
| `IDAS` | Require IDAS. Fail configuration if its headers or forward API are unavailable. |

Both builds keep ordinary `solve()` calls, reports and event handling.
An ordinary solve on IDAS skips sensitivity initialization, extra gradient
assembly and checkpoints. [Measurements](#does-an-ordinary-idas-solve-have-zero-overhead)
show a small fixed cost and similar timings for the models tested.
`AUTO` selects at build time. Deployment still requires the selected library.

### Running from the command line

For a smooth system with no `OBSERVE` list, try the following from the build
directory. The table includes the solution and its derivatives at all five
requested times. The first row follows consistent initialization.

```sh
./a4 int models/test/ida/sensitivity.a4c -m ida_sensitivity \
  --duration 1 --steps 4 --sens-of x --sens-of z --wrt k --wrt-initial x
```

For a hybrid system, this example uses the rebound model's own integration
bounds, 60 reporting intervals and observation list. Omit `--plot` for a
batch run. The three tables come from **one forward solve**.

```sh
./a4 int models/johnpye/dyn/ideal_rebound.a4c \
  --sens-of v --wrt e --wrt r --wrt-initial y \
  --output rebound.tsv --sens-output samples.tsv --event-output events.tsv \
  --plot
```

| Option | What a row represents | Rebound example |
|---|---|---|
| `--output FILE` | A normal observation, including symbols and other discrete data. Only this table uses `--microstates`. | 73 rows with the default `endpoints` setting |
| `--sens-output FILE` | A scheduled sample, including the initial point. Each selected output is followed by its fixed-time derivatives. | 61 rows |
| `--event-output FILE` | One side of a crossing, with the boundary name, direction, time, time derivatives, values and both kinds of output derivative. | 16 rows for four impacts and four apexes |

`./a4 run` accepts the same flags and also supports a setup method with
`-r`. Selecting sensitivities requests integration and defers an in-model
`INTEGRATE` to the CLI. The CLI uses the last requested grid unless you
override it. Numeric bounds use `--units` or the clock's display units.
The model's own bounds already have base units.

* Repeat `--sens-of` for real outputs. Repeat `--wrt` for fixed real
  parameters and `--wrt-initial` for prescribed differential starting
  values. Select at least one output and one input. Use model-relative
  paths such as `core.reduction_degree`, `'x[1]'` or `"x['feed']"`.
  Columns follow the order of fixed parameters, then initial values.
  For a state determined by `INITIAL`, select its defining parameter.
* Ordinary observations and scheduled samples each print to the terminal
  unless given a destination file. Sensitivity outputs can be absent from
  the observation list. A model without observations can omit `--output`.
  Event export is opt-in. A smooth run writes only the event header.
* Use the values in the sample table for fitting. Matching observation
  rows by position or joining on time can mix event sides. Both `sample`
  and `event` are zero-based. The sample's `event` is blank away from
  a crossing. At an ambiguous sample the nominal value is still available
  and the fixed-time matrix contains `nan`. Look up that event's
  `before` and `after` rows. In those rows `d(v)/d(e)` is the
  one-sided fixed-time limit, `d(v@event)/d(e)` follows the moving
  event, and `d(t@event)/d(e)` is the change in event time.
* All three tables use display units. If one displayed unit of $p$ equals
  $c_p$ base units and similarly for $y$, the CLI exports
  $S_{\rm display}=S_{\rm base}\,c_p/c_y$. This applies to time as well.
  Changing the plot scale leaves the exported numbers unchanged.

With `--plot` each selected output gets a figure with a shared time axis
and cursor. The top panel shows its nominal trajectory. The default lower
panel predicts the change in that output from multiplying one input at a
time by 1.01, using $0.01\,p\,\partial y/\partial p$. This is a local
linear estimate in output units. It remains meaningful where $y=0$.
The multiplier uses the stored starting value, including for initial
conditions. A zero input gets a raw derivative panel automatically.
`--sens-scale raw` shows all derivatives grouped by input unit. At a
crossing, markers show the incoming and settled limits. Lines break there.
A finite perturbation that moves a jump past a measurement time can change
the branch being observed. Use the event table to investigate such points.

CLI sensitivity runs default to `--rtol 1e-9 --atol 1e-10 --max-substeps 100000`.
Tighter tolerances help resolve a reset and its numerical release as the
same crossing. A stiff model can require many internal steps between
reports. Ordinary integration keeps its engine defaults. To compare two
runs, supply the same three flags to both. `--atol` selects a scalar
absolute tolerance in base units. For per-variable tolerances or a
nonuniform measurement grid, use the Python API.

### Python example


This example uses [the test models](../../models/test/ida/sensitivity.a4c).
In a build with IDAS, QRSlv and `ascpy`, save the example as
`example.py`, make it executable and run `./a4 script "$PWD/example.py"`.

```python
#!/usr/bin/env python3
import ascpy

lib = ascpy.Library()
lib.load("test/ida/sensitivity.a4c")
sim = lib.findType("ida_sensitivity").getSimulation("sensitivity", True)
sim.setSolver(ascpy.Solver("QRSlv"))
m = sim.getModel()
integ = ascpy.Integrator(sim)
integ.setEngine("IDA")
print(integ.getEngineVersion("IDA"))
if not integ.hasForwardSensitivities():
    raise RuntimeError("Build IDA with IDA_BACKEND=IDAS")
integ.setLinearTimesteps(ascpy.Units("s"), 0, 1, 4)
integ.setMaxSubSteps(5000)
integ.setParameter("atolvect", False)
integ.setParameter("rtol", 1e-9)
integ.setParameter("atol", 1e-11)
reporter = ascpy.IntegratorReporterNull(integ)
integ.setReporter(reporter)
integ.analyse()
result = integ.solveWithSensitivities([m.k, m.m], [m.z, m.x], [m.x])
print("Inputs at solve entry", list(result.getInputValues()))
for i, t in enumerate(result.getTimes()):
    print(t, list(result.getOutputValues(i)), result.getMatrix(i))
```

* Rows are `z, x`. Columns are `k, m`, then the prescribed initial value
  `x(0)`. These are physical derivatives in ASCEND base units per input
  unit. Index zero is the consistent initial point, before time stepping.
  Here $z=kx$ gives $\partial z(0)/\partial k=x(0)=1.5625$, and that
  derivative vanishes at $t=m/k=0.5$.
* For `ida_sensitivity_initial` change the model name and use
  `integ.solveWithSensitivities([m.k, m.m, m.u], [m.z, m.x])`. The
  relation $x(0)=u^2$ supplies $\partial x(0)/\partial u=2u$. The optional
  third list is for independent initial values only. With no fixed
  parameters, pass `[]` as the first list.
* No grammar change is needed. Select fixed real `solver_var` instances
  explicitly. An input may occur only in `INITIAL`, a guard or a reset. Constants,
  time, discrete memory and duplicate input aliases are excluded. Outputs
  can be active differential states, algebraic variables or real event
  memory such as `t_last_event`. Output selection is independent of the
  reporter and `OBSERVE`.
* Use the default `calcic=YA_YDP`, finite increasing sample times and a
  model clock set to the first requested time. For event models
  keep the event sequence locally stable and check for ambiguous samples.
  The solver assumes differentiable equations and a regular, locally
  unique solution branch. Arbitrary method assignments, nonsmooth
  expressions and external functions without valid derivatives need
  separate treatment.
* A request applies to one solve. Reset time and prescribed starting
  values before repeating it. `INITIAL` is solved again for each request.
  A failed solve returns no matrix. As with ordinary integration, the
  model may retain attempted values and the reporter may have seen
  earlier samples. See [implementation details](#fitting-this-into-ascend)
  and [validation](#ubuntu-experiments).

**Why events need a separate step.** A faster filling tank reaches its
overflow level sooner. Even if the level never jumps, there is now more
time in the overflowing regime. Differentiating the equations and reset
at the old crossing time misses that extra time.

### Reporting at measurement times

`integ.setTimesteps(ascpy.Units("s"), [0, 0.03, 0.1, 0.10000001, 3])`
accepts the measured times directly, as used by the `fboard2` TGA fitting
driver. Supply times in base units. The linear and logarithmic helpers
also retain the exact endpoints. For a smooth run, reporter row $i$,
`result.getTimes()[i]` and `result.getMatrix(i)` refer to the same point.

The driver adapts the `fboard2` changes in `4b8c89cf` and `351737ba` to
the `python3` solver. Both backends use `IDA_ONE_STEP` with a stop time at
the end of the interval. Each accepted step can cover zero, one or many
measurement times. The final time also sets the initial consistency and
step-size hints. Keep the endpoints fixed when checking independence from
the reporting grid. Use `integ.setParameter("diagnostics", True)` before
`analyse()` to print the differential and algebraic counts and the number
of boundaries. On `fboard2` the compiler also recognises `CASE IF` and
`APPLIES IF` in `WHEN` clauses. IDA rejects these classifier predicates
during analysis because it cannot yet locate their transitions.

Two limits matter on stiff models.

* With automatic step selection, IDA may need to reduce the first step
  many times, particularly when the initial derivatives of algebraic
  variables are unknown. Allow up to 20 error-test failures on that first
  step, then restore 10. The tolerances stay unchanged. An explicit initial
  step retains the normal limit.
* `setMaxSubSteps` still limits work between reports. In one-step mode
  ASCEND enforces a positive budget across calls. Zero, the default
  in the C++ and Python APIs, leaves the number of accepted steps between
  reports unrestricted. This preserves the behaviour of stiff models on
  sparse measurement grids. The sensitivity CLI supplies 100,000 unless
  overridden. With an explicit limit, a sparser grid can need a larger
  budget even with an identical trajectory.
  The [event rules](../../HYBRID.md#5-ida-reporting-and-event-times) cover
  extra root returns and same-time reports during ordinary solves.

For a least-squares fit to reduction degree $X$, let the residual at
measurement $i$ be $r_i=\sqrt{w_i}(X(t_i)-X_i^{obs})$. If an optimizer
sets a physical parameter $p_j=c_j\theta_j$, its residual Jacobian entry
is $\sqrt{w_i}\,c_j\,\partial X(t_i)/\partial p_j$. Include the conversion
to ASCEND base units in $c_j$. For a logarithmic coordinate
$p_j=\exp(\theta_j)$, replace $c_j$ by $p_j$. This uses the sampled
forward matrix directly. The [iron model checks](#checks-with-fboard2-models)
exercise the physical derivatives before any weighting.

## What matrix should the caller get?

Let $p$ contain $m$ independent real inputs, including any freely specified
initial differential values. Stack the requested scalar outputs in $H(p)$,
with $r$ rows. For the first release use fixed start and finish times.

| Quantity | Meaning | Efficient way to compute it |
|---|---|---|
| $J_{ij}=\partial H_i/\partial p_j$ | One row per output, one column per input | Forward, one direction per column, or reverse, one seed per row |
| $Jd$ | Effect of one combined input change | One forward direction |
| $J^T w$ | Gradient of the weighted objective $w^T H$ | One adjoint seed, even for many observations |
| $\Lambda(t)=[\lambda_1(t)\ldots\lambda_r(t)]$ | Adjoint matrix along the trajectory, columns for unit output seeds, rows for independent states | Save backward states at requested times, with side labels at events |

In particular, if $H=x(T)$ and $p=x(t_0)$ are independent differential
coordinates, $J$ is the state transition matrix and $\Lambda(t_0)=J^T$.
With physical parameters, direct output dependence or constrained initial
conditions, the adjoint trajectory alone is insufficient. We also need
parameter integrals, initialization terms and any event contributions.
There is no independent column for an arbitrary perturbation of a constrained
algebraic initial value.

For example, 200 samples of five signals against three parameters give a
$1000\times3$ matrix with three forward directions. For fitting a scalar
least-squares loss to the same data with 200 parameters, accumulate the
weighted residuals as observation seeds in one backward solve. A full matrix
of 1000 rows still needs 1000 independent reverse seeds. IDAS can share
checkpoints among backward problems. Work for parameter accumulation, output
storage and linear solves still matters.

### Does this need new ASCEND language features?

No grammar change or new parameter type is required for the solver. Separate
three decisions. `FIX` specifies what the primal solve holds constant.
The sensitivity request selects independent directions. `OBSERVE` or an
explicit output list selects what to measure. Vary a fixed input **between**
nearby simulations and keep it fixed **during** each simulation. Never issue
`FREE` on that input to obtain its derivative.

For example, an existing model can express a decay rate and an initial
value with ordinary [`solver_var` atoms](../../models/ivpsystem.a4l).
In a dimensionless example, the relevant declarations and equations are

```ascend
x, k, u, t IS_A solver_var;
INDEPENDENT t;
dyn: der(x) = -k*x;
INITIAL
    start: x = u;
```

The initialization method can use `FIX k, u, t` and assign their values.
For $t_0=0$, $x(T)=u e^{-kT}$. Requesting only $k$ gives one column,
$-T x(T)$. Including $u$ adds $e^{-kT}$ via `INITIAL` even though $u$
never occurs in `dyn`. Alternatively, omit `INITIAL` and supply a free
differential starting value. Then request `initial(x)` instead of $u$.
`initial(x)` here is API notation. It does not fix the evolving state.

| Candidate input | Policy |
|---|---|
| Independent fixed real `solver_var` or refinement | Select by instance, including inputs used only in particular modes. |
| Prescribed initial differential state | Allow as an independent initial direction. Seed the corresponding $S_0$ column. |
| Solved initial state, algebraic variable or derivative | Normally an output. Select the independent quantity driving it. If a derivative is prescribed under `calcic=Y`, that is a separate input role. |
| Independent real coefficients of a forcing profile | Allow the coefficients. The varying signal follows by the chain rule. A moving switch time needs event handling. |
| Real event memory | Output only. Its initial value is independent of the selected inputs. A reset can give it nonzero derivatives. |
| Time, selectors and discrete choices | Excluded as inputs. Real guards and actions can depend on the clock and the selected mode. |
| Literal or compiled `real_constant` | No runtime derivative column. Expose the value as a fixed real variable in the model if it should vary. |

Make the ordered input selection explicit per analysis. A GUI can suggest
eligible inputs, or an optimizer can pass its decision list automatically.
A convenience option for all eligible inputs should show the resolved list
before allocating directions. Avoid blindly scanning `VAR_FIXED`. In
[`var.c`](../../ascend/system/var.c) that flag also covers discrete memory.
[`var.h`](../../ascend/system/var.h) currently defines `solver_par(i)` as
zero, so the solver parameter list cannot discover these directions.
[`relation.c`](../../ascend/compiler/relation.c) retains real atoms as
variable terms but embeds assigned real constants as values. Support for
other retained real atoms can follow after checking incidence and units.

The [C++ interface](../../ascxx/integrator.h) takes an input list with
the solve request. Solver options such as `rtol` are numerical controls.
For internal difference quotients in IDAS,
[`IDASetSensParams`](https://sundials.readthedocs.io/en/latest/idas/Usage/FSA.html)
uses a parameter array and optional index list. With its analytic sensitivity
callback, ASCEND keeps instance mappings itself and omits that array.
For adjoints, compute the requested components via the backward quadrature
and endpoint terms. Selecting columns still matters for ordering and cost.

Model authors could later choose inputs inside an ASCEND method via an
external method or a new statement. A language extension only becomes useful
for that convenience. The integrator differentiates existing numeric
guard and reset expressions, including `pre`.
For example, [`ideal_rebound`](../../models/johnpye/dyn/ideal_rebound.a4c)
already fixes `g`, `r` and `e`. They enter the flow, contact guard and reset
respectively. Selecting just those three and the initial height is meaningful.
Collecting only fixed variables incident in active time-stepping equations
would lose the effect of `e` on impact.

### Numerical methods

* **Whole-run central differences** require two extra integrations per input
  and no derivative callbacks. Use as a check with independent, freshly
  initialized runs and event-sequence checks. Solver error is amplified as
  the step shrinks. Event order changes can invalidate the quotient.
* **IDAS forward sensitivity analysis** integrates the linearized residuals
  alongside the primal. It is attractive for many samples, few inputs and
  early event support. Memory grows with the number of simultaneous directions.
* **IDAS continuous adjoint** checkpoints the forward trajectory, interpolates
  or replays smooth intervals, and integrates a user-supplied backward DAE.
  Preferred for a small number of objectives. It differentiates the model
  solution, up to integration error. It does not differentiate adaptive step
  choices or a particular truncated Newton iteration.
* **Discrete adjoint of the integrator** would reverse accepted BDF steps,
  multistep history, dense output, root location and restarts with a defined
  policy for adaptivity. Consider it if matching the discretized computation
  is an explicit requirement. That would require substantial solver-specific
  machinery. Wrapping the primal in general AD also encounters mutable ASCEND
  instances and branch decisions.

See the [IDAS mathematical description](https://sundials.readthedocs.io/en/latest/idas/Mathematics_link.html)
and its [forward](https://sundials.readthedocs.io/en/latest/idas/Usage/FSA.html)
and [adjoint](https://sundials.readthedocs.io/en/latest/idas/Usage/ADJ.html)
interfaces. The sign convention and enlarged backward system below are
chosen for ASCEND's implicit residuals.

## Smooth intervals

Write the active square system as

$$
F(t,x,v,z,p)=0,\qquad v=\dot x,\qquad
K=[F_v\;\; F_z].
$$

$x$ has $n$ differential components and $z$ has $a$ algebraic components.
$K$ is $(n+a)\times(n+a)$. Assume smooth residuals and a nonsingular,
numerically usable $K$ throughout the interval. Locally, $(v,z)=(f,Z)(t,x,p)$.
This is a mathematical reduction. The implementation can keep the sparse
implicit DAE, including coupled or variable-coefficient derivative terms.
Refuse singular cases or require a valid index reduction and its derivative.
A structural check alone cannot certify numerical regularity.

### Forward propagation and initialization

At fixed time set $S=x_p$ and $W=z_p$. Differentiate each residual once.

$$
F_x S + F_v \dot S + F_z W + F_p=0,\qquad
K\begin{bmatrix}\dot S\\W\end{bmatrix}=-(F_xS+F_p).
$$

For a direction $d$, use $Sd$ and $F_p d$. For a fixed-time output
$h(t,x,v,z,p)$ the result is $h_x S+h_v\dot S+h_zW+h_p$. In particular
$z=kx$ contributes $kS+x\,k_p$. Losing the second term gives a wrong
gradient even if the time integration is perfect.

| Starting data | Required derivative |
|---|---|
| Prescribed $x_0$ independent of $p$ | $S_0=0$ for those columns |
| Free initial value as input, or $x_0=b(p)$ | Corresponding identity columns, or $b_p$ |
| `INITIAL` or other solved data $I(u,p)=0$ | Solve $I_u u_p=-I_p$ on the converged branch, then select $x_0$ |
| `calcic=YA_YDP` | Hold $x_0$ fixed at its specified value and solve the $K$ system for consistent $\dot S_0,W_0$ |
| `calcic=Y` | Differentiate the solve for $(x_0,z_0)$ at supplied $v_0$, using $[F_x\;F_z]$ and including $F_v v_{0,p}$ |
| `calcic=NONE` | Require consistent primal and tangent data, validate both residuals |

Compose stages in actual order. An assigned guess replaced by `INITIAL` is
not a free input. A method assignment that computed $x_0$ from $p$ needs
an explicit derivative or a declarative initial relation. Define inputs at
the start of the solve, without silently differentiating arbitrary methods.
For reverse mode, given a covector $b$ on solved $u$, solve
$I_u^T \eta=b$ and add $-I_p^T\eta$. This avoids building $u_p$.

### Backward propagation

This section describes a possible future adjoint, outside stages 1 to 4.

Take one scalar objective with terminal, running and interior sample costs

$$
G=\phi(T,x,v,z,p)+\int_{t_0}^T L(t,x,v,z,p)\,dt
  +\sum_i h_i(t_i,x,v,z,p).
$$

Use column gradients of scalars and ordinary row-by-column Jacobians of
vectors. A bar means substitution of the consistent $(v,z)$. To reduce a
point cost $h$, solve

$$
K^T b=\begin{bmatrix}h_v\\h_z\end{bmatrix},\qquad
\bar h_s=h_s-F_s^T b,\quad s\in\{x,p,t\}.
$$

This follows by substituting $\delta(v,z)=-K^{-1}F_s\delta s$.
Use the same operation row by row for vector outputs, guards and resets.
In particular, an algebraic terminal output requires a transpose solve.

Start $\lambda(T)=\bar\phi_x$, $g(T)=\bar\phi_p$. The reduced ODE adjoint
is $-\dot\lambda=f_x^T\lambda+\bar L_x$. Apply the same transpose identity
to $L+\lambda^T v$, holding $\lambda$ fixed in the partials. This gives a
direct backward residual for IDAS and a backward quadrature

$$
\begin{aligned}
K^T\mu &= \begin{bmatrix}\lambda+L_v\\ L_z\end{bmatrix},\\
\dot\lambda &= F_x^T\mu-L_x,\\
\dot g &= F_p^T\mu-L_p .
\end{aligned}
$$

Integrate **from right to left**. At a fixed sample add $\bar h_{i,x}$ to
$\lambda$ and $\bar h_{i,p}$ to $g$, then re-establish consistency. Combine
coincident fixed samples once. At the start return

$$
\nabla_p G=g(t_0)+S_0^T\lambda(t_0).
$$

Apply the initialization transpose above for the last term if needed. For
$F=v-f$ with no algebraics, $\mu=\lambda$ when $L_v=0$, giving the familiar
$-\dot g=f_p^T\lambda+L_p$. This checks the quadrature sign.

**Implementation choice.** Keep $(\lambda,\mu)$ as $n$ differential and
$n+a$ algebraic backward variables, with $g$ separate. Compute consistent
$\mu,\dot\lambda$ at the terminal point and after each jump. The backward
Newton matrix at fixed forward data, with differential rows first and
algebraic rows second, has blocks

$$
\begin{bmatrix}
c_j I & -F_x^T\\
-E & K^T
\end{bmatrix},\qquad E=\begin{bmatrix}I_n\\0_{a\times n}\end{bmatrix}.
$$

Only first derivatives are required, even for state-dependent $F_v$.
A smaller alternative integrates just $\lambda$ with a $K^T$ solve inside
each evaluation. Benchmark this if the enlarged system is costly. For
semi-explicit dynamics one can also eliminate the corresponding
multipliers analytically. Simply transposing IDA's step matrix
$F_y+c_j F_{\dot y}$ does not supply the continuous adjoint or its endpoint
conditions.

## Boundary events

Stage 3 handles isolated, transversal real roots of `SATISFIED` conditions
and direct `SWITCH TO` comparisons, including switches and a single
differential reset. Stage 4 follows all action batches at that crossing
and reprojects the derivatives after each consistency solve. For the
[probe model](../../models/test/ida/sensitivity_events.a4c)
use the Python setup above with `ida_sensitivity_probe` from that file and
run the following after `analyse()`.

```python
result = integ.solveWithSensitivities([m.u, m.k, m.c, m.r], [m.x, m.z])
for j in range(result.getNumEvents()):
    print(result.getEventName(j), result.getEventTime(j))
    print(result.getEventDirection(j), result.getEventRate(j))
    print(result.getEventTimeDerivatives(j))
    print(list(zip(result.getEventActionIterations(j), result.getEventActions(j))))
    for after in (False, True):
        print(list(result.getEventOutputValues(j, after)))
        print(result.getEventLimit(j, after))   # fixed-time limit
        print(result.getEventMatrix(j, after))  # moving event
```

The event index is chronological and zero-based. `False` selects the
incoming trace and `True` the settled outgoing trace. A guard name or
comparison, signed direction, incoming rate $D$ and time gradient identify
each crossing. Row and column order agree with the sample matrices.
`getEventActions(j)` lists the actual target names, including discrete
assignments and selector changes. `getEventActionIterations(j)` gives the
zero-based batch of each action. A target may occur more than once.
An informational crossing can have an empty action list.

`getSampleEvent(i)` gives the matching event index or $-1$. Coincidence
uses a floating-point roundoff band around the computed root. To observe
a particular event, look it up in the event list. A time calculated from
an exact solution can differ from the computed crossing by integration
error.

For a moving event, a jump in a selected output or its fixed-time
derivatives makes the coincident sample ambiguous.
`isSampleAmbiguous(i)` returns true, `getMatrix(i)` raises an error and
C stores NaNs for that matrix. `getOutputValues(i)` still gives the
nominal sample. Both traces and the other samples remain available.
A fixed schedule has zero time gradient for every selected input and uses
the ordinary reporter side at
the crossing. If the solver stops just short of a guard without returning
a root, extend the interval slightly to resolve the transition.

### What can change at an event?

* **Equations and algebraics** can change, including their incidence and
  IDA ordering. Outputs must exist on the incoming and settled outgoing
  modes. The system dimension and the identities of all differential
  state and derivative pairs must survive every restart. Changing them
  would require an explicit transfer map.
* **Real actions** can use variables, `pre`, time, arithmetic, powers and
  differentiable scalar functions. A plain reference sees earlier writes
  in the batch. `pre(x)` sees the value at the beginning of that batch.
  The next batch uses the newly consistent state, including algebraics.
* **Real event memory** keeps its value and derivative between events and
  can enter later guards and actions. ASCEND infers such memory for real
  `REINIT` targets outside the continuous equations. To use a held input
  in the DAE itself, give it a differential state with `der(rate) = 0`
  and reset it at the event. See `ida_sensitivity_hold` in the probe file.
* **Discrete labels** choose a local sequence of equations and actions.
  They have no real derivative. The result assumes smooth expressions,
  regular constraints and the same sequence under small perturbations.

The solver rejects multiple roots reported together, an unresolved
terminal crossing, a detected tangency or ill-conditioned crossing, an
initial zero displaced by an input, a singular projection and unsupported
resets. During event iteration it checks whether a second equality moves
off the common event time to first order. For example, if one scheduled
switch at $c$ enables a second at $d=c$, varying $c$ and $d$ independently
can change the order. Varying only an unrelated initial state can preserve
the tie. In `ida_sensitivity_delayed_tie` the terminal gradients with
respect to $(c,d)$ are $(-2,0)$ for $d<c$ and $(-1,-1)$ for $d>c$.

These checks cannot prove that the sequence is locally stable. A tangency
with no sign change can escape root detection. A higher-order separation
of two surfaces can escape a first-derivative check. Compare event names,
directions and actions on nearby runs when the sequence is in doubt.

### One isolated crossing

Use the [ASCEND hybrid semantics](../../HYBRID.md). For the mathematical
background see [Serban and Recuero on hybrid DAEs and memory](https://arxiv.org/abs/1904.08734)
and [Kong et al. on saltation matrices](https://arxiv.org/abs/2306.06862).
The formulas here apply on one locally stable event sequence. Differentiate
the ideal smooth crossing, treating numerical truth tolerances as numerical
devices unless the model specifies a physical dead band.

Work in independent coordinates. Reduce a smooth scalar guard to
$h(t,x,p)=0$ on the incoming mode, and reduce the entire settled transition
to $x^+=R(t,x^-,p)$. This includes all uses of incoming algebraics and
derivatives, real memory and intermediate consistency solves. Write $h_x,h_p$
as **rows** here. At the nominal event time $\tau$, define

$$
D=h_t+h_x f^-,\qquad
\tau_p=-\frac{h_x S^-+h_p}{D}.
$$

Why? The incoming state at the perturbed crossing has derivative
$S^-+f^-\tau_p$. Substituting it in the guard gives the equation above.
A guard involving $z$ uses the total time rate of the consistent $Z$.
Obtain $(\dot v,\dot z)$ if needed from
$K[\dot v;\dot z]=-(F_t+F_x f^-)$, without relying on algebraic entries
of IDA's derivative vector.

Differentiate the reset at the moving time, then subtract $f^+\tau_p$
to compare trajectories at the same clock time.

$$
\begin{aligned}
B &= R_t+R_x f^- - f^+,\\
S^+ &=R_x S^-+R_p+B\tau_p=P S^-+Q,\\
P &= R_x-B h_x/D,\qquad Q=R_p-B h_p/D .
\end{aligned}
$$

$P$ is the **saltation matrix**. $Q$ accounts for direct input effects.
Algebraic quantities may jump even with continuous $x$.

### Multiple actions at one crossing

The forward code carries $U_x=S^-+f^-\tau_p$ and $U_t=\tau_p$ through
the entire event. For an action $a\gets r(t,x,v,z,m,p)$, where $m$ is
real event memory and $v=\dot x$, replace just the target row by

$$
U_a=r_t\tau_p+r_x U_x+r_v U_v+r_z U_z+r_m U_m+r_p .
$$

Each `pre` argument uses the corresponding saved value and row. Preserve
the other rows. After each consistency solve use the new equations and
new ordering to solve

$$
[F_v\ F_z]\begin{bmatrix}U_v\\ U_z\end{bmatrix}
=-(F_x U_x+F_t\tau_p+F_p).
$$

Inferred memory stays outside the continuous residual. Its time direction
is zero. For example, `REINIT(t_last_event,t)` sets $U_m=\tau_p$ and
the next sample still has that derivative. Only at the end of the cascade
convert back to fixed time. Subtract $f^+\tau_p$ from $U_x$, and apply
the same correction using the consistent outgoing rates of $v$ and $z$.
This amounts to one timing correction for the entire transition.

### Reverse map for a future adjoint

Reverse the same map, using the incoming backward seed on the right of
the event

$$
g^- = g^+ + Q^T\lambda^+,\qquad
\lambda^- = P^T\lambda^+ .
$$

A matrix-free implementation computes $\beta=B^T\lambda^+/D$, then
$R_x^T\lambda^+-h_x^T\beta$ and $R_p^T\lambda^+-h_p^T\beta$.
Do this on independent differential coordinates, then initialize the left
multipliers. A transpose of the raw reset on the full IDA vector misses both
timing and algebraic consistency.

### Cases worth distinguishing

| Situation | Treatment |
|---|---|
| Informational root, unchanged dynamics, no reset | $P=I,Q=0$. Event time still has a derivative if requested. |
| Fixed scheduled switch | $\tau_p=0$. Apply only $R_x,R_p$. For a schedule $\tau=s(p)$ include $B s_p$. |
| State-triggered mode change, continuous state | $R=x$, so $B=f^- - f^+$. Sensitivity can jump even when the state does not. |
| State reset, possibly also a mode change | Use both $P$ and $Q$. A constant reset can retain timing sensitivity. |
| Real event memory, e.g. `REINIT(t_last_event,t)` | Carry the row $m_p^+=\tau_p$ to later guards and resets. For a quantity in the flow equations use an explicit state with $\dot m=0$. |
| Selector, Boolean, integer or symbol | Hold the selected branch fixed locally. Differentiate the real trigger and real consequences. Exclude discrete labels from real output gradients. |
| One root causes a same-time cascade | Compose microstep derivatives at the same moving time, including each `pre` snapshot and projection. Apply one timing correction to the composite map. |
| Independent simultaneous roots, grazing, changing event order/count, chatter or Zeno | No generally valid single Jacobian. Flag unsupported or ill-conditioned results. One-sided studies need branch labels. |
| Reordered variables or changed equations | Match by instance identity, rebuild active derivatives, project with the new constraints. Defer changed differential sets and dimensions until there is an explicit differentiable transfer. |

For grazing, compare $|D|$ with a scaled rate based on guard nominal, time
scale and the magnitudes of its derivative terms. Record $D$, direction and
root identity. A small $D$ can mean a large real gradient or a failure of
the smooth crossing assumption. Do not clip it to produce a finite answer.
Unresolved logical jumps without a real root, nonunique initial solutions,
failed event iteration and nonsmooth primitives at a kink also need explicit
diagnostics. Keep primal success distinct from derivative validity.

**Event observations.** A value recorded *at the event* has a different
derivative from a sample at a fixed time. For the former, use
$S^\pm+f^\pm\tau_p$ and include explicit time dependence. For the latter,
a moving jump across the sample can destroy differentiability. Return a
diagnostic unless the two continuations agree to first order. Label
one-sided traces explicitly. For a simulation ending on a root, use the
moving endpoint cost and running-cost endpoint term, with no fictitious
outgoing interval.

**Integral and event costs.** An easy derivation adds a state $q$ with
$\dot q=L$ and $q^+=q^-+c$. Apply the same jump to $(x,q)$ and seed $q(T)$
with one. Equivalently, first express a scalar cost $c(t,x^-,p)$ through the
settled reset, including any dependence on the post-state. For integration
on both sides let $a=L^- - L^+ + c_t+c_x f^-$, with $c_x,c_p$ rows. Add
$(c_x-a h_x/D)^T$ and $(c_p-a h_p/D)^T$ to the two updates for $\lambda^-$
and $g^-$ respectively. This includes the moving integration limit. For
event time alone set $c=t$ and $L=0$. Include each term only once.

### Reproducible example

The [C probe](benchmarks/sensitivity.c) solves

$$
\dot x=a z,\quad z=kx,\quad x(0)=u,\quad H=z(1),\quad p=(u,k,c,r).
$$

Start with $a=1$. With no event $H=k u e^k$. In the hybrid case the first
upward crossing of $z=c$ resets $x^+=r x^-$ and sets $a=2$ permanently.
For $0<\tau=\log(c/(ku))/k<1$ with positive inputs,

$$
H=k(r c/k)e^{2k(1-\tau)}=r(ku e^k)^2/c .
$$

Here $D=k^2 x^-$, $B=-rkx^-$, $P=2r$ and
$Q=(0,rx^-/k,-r/k,x^-)$. Using just $R_x=r$ loses half the initial-state
derivative and ignoring the guard loses the entire threshold derivative.
A larger threshold makes the result smaller because growth doubles later.

At $(1,1,2,0.75)$ the crossing is at $\log 2$. The rows below are separate
simulations. The entries are rounded analytic values.

| Run | $H$ | $H_u$ | $H_k$ | $H_c$ | $H_r$ |
|---|---:|---:|---:|---:|---:|
| Smooth | 2.718282 | 2.718282 | 5.436564 | 0 | 0 |
| Switch and reset | 2.770896 | 5.541792 | 11.083584 | -1.385448 | 3.694528 |

From the repository root with SUNDIALS 6.x double precision installed

```sh
cc -std=c99 -O2 -Wall -Wextra -Werror solvers/ida/benchmarks/sensitivity.c \
  -o /tmp/ascend-idas-check -lsundials_idas -lsundials_nvecserial \
  -lsundials_sunmatrixdense -lsundials_sunlinsoldense -lm
/tmp/ascend-idas-check
```

On 6.4.1 both forward and adjoint methods passed absolute checks of $10^{-7}$
against all eight analytic entries. Whole-run central differences with
relative perturbation $10^{-4}$ passed $2\times10^{-6}$. Valgrind reported
zero errors and no remaining allocations. The probe uses separate forward
and reverse experiments, a separate IDAS object per interval, actual root
finding, a three-variable backward DAE and a scalar backward quadrature for
$k$. It hardcodes the model, consistent data and jump derivatives. It tests
neither ASCEND expression differentiation nor general event iteration.

### Repeated impacts in ASCEND

The existing [ideal rebound](../../models/johnpye/dyn/ideal_rebound.a4c)
uses a selector, a velocity reset and a timestamp. The following example
needs LRSlv as well as QRSlv and IDAS. Run it with `./a4 script` as above.
Its `on_load` would perform an ordinary integration, so call the two
setup methods directly.

```python
#!/usr/bin/env python3
import ascpy

lib = ascpy.Library()
lib.load("johnpye/dyn/ideal_rebound.a4c")
typ = lib.findType("ideal_rebound")
sim = typ.getSimulation("drop", False)
sim.run(typ.getMethod("ode_init"))
sim.run(typ.getMethod("values"))
sim.setSolver(ascpy.Solver("QRSlv"))
m = sim.getModel()
integ = ascpy.Integrator(sim)
integ.setEngine("IDA")
integ.setTimesteps(ascpy.Units("s"), [0, 0.2, 0.75, 1.2, 1.5, 2, 2.25, 2.8, 3])
integ.setMaxSubSteps(5000)
integ.setParameter("atolvect", False)
integ.setParameter("rtol", 1e-11)
integ.setParameter("atol", 1e-13)
reporter = ascpy.IntegratorReporterNull(integ)
integ.setReporter(reporter)
integ.analyse()
result = integ.solveWithSensitivities([m.e, m.r, m.g], [m.y, m.v, m.t_last_event], [m.y])
for j in range(result.getNumEvents()):
    if result.getEventName(j) == "floor_contact":
        print(result.getEventTime(j), list(result.getEventTimeDerivatives(j)))
        print(list(zip(result.getEventActionIterations(j), result.getEventActions(j))))
print(result.getMatrix(8)[1][0])  # dv(3)/de
```

The columns are $(e,r,g,y_0)$. Gravity enters the equations, $r$ sets
the contact surface, restitution $e$ enters the reset and $y_0$ sets the
initial height. For a drop from rest, the first impact time $T$, the
time $\tau_n$ of impact $n$ and the outgoing velocity $v_n$ satisfy

$$
T=\sqrt{2(y_0-r)/g},\qquad
\tau_n=T\left(1+2\sum_{j=1}^{n-1} e^j\right),\qquad
v_n=gT e^n .
$$

The first event occurs at $0.553001264$ s, with
$\partial T/\partial y_0=1/(gT)=0.184333755$ s/m. Batch zero switches
`mode`. Batch one resets `v`, writes `t_last_event` and switches `mode`
again. At the moving impact, $y=r$ has row $(0,1,0,0)$ and the timestamp
has row $\partial\tau_n/\partial p$. The intermediate apex at
$\tau_n+v_n/g$ has no actions.

At a fixed time $t$ after impact $n$, write $s=t-\tau_n$. Then
$y=r+v_n s-gs^2/2$ and $v=v_n-gs$. Include $s_p=-(\tau_n)_p$.
By 3 s there have been four impacts and four apexes. The last line
prints $\partial v(3)/\partial e\approx 60.1517613$. The large value
includes the change in time since the fourth impact.

## Build and deployment plan

### Why one plugin

[SUNDIALS documents IDAS as a superset of IDA](https://sundials.readthedocs.io/en/v7.6.0/sundials/Install_link.html)
and warns against linking both. A single IDAS library covers ordinary
integration, forward sensitivities and adjoints. This is independent of
whether a distributor installs both development packages.

| Arrangement | Consequences | Decision |
|---|---|---|
| One `IDA` plugin, one library chosen by SCons | One set of solver callbacks, options, event handling, tests and model syntax. The selected library must be present at runtime. | Recommended. |
| Separate `ida` and `idas` plugins | Could share source or factor out a common library. Still needs separate registrations, engine IDs, discovery, packaging and a policy for overlapping symbols. | Reconsider only if simultaneous installation with independent upgrade cycles is required. |
| Link both into one plugin | Common functions may bind to a different library from the sensitivity functions. An opaque solver object must stay with its creator for its entire lifetime. | Exclude. Link order is an unreliable selector. |
| Resolve SUNDIALS with `dlopen` and `dlsym` | Requires consistent versioned function tables, object ownership, error handling and a portable loader. Loading a second library cannot upgrade a live IDA object. | Defer unless one distributed artifact must run on hosts with either dependency. |

If optional installation **at runtime** becomes essential, first consider
two mutually exclusive builds of the same plugin in separate package
variants or module prefixes. Choose one before starting ASCEND. An IDAS
build cannot fall back to IDA when its required shared library is missing
at load time. `AUTO` runs at configure time only.

ASCEND already loads plugins dynamically.
[`integrator_get_list`](../../ascend/integrator/integrator.c) tries the standard
engines on first discovery, which can happen before any solve. Adding both
plugins to that list could load both even if only one is selected.
`integrator_set_engine` also short-circuits on equal engine IDs, so a second
name sharing `INTEG_IDA` would be insufficient. For a second engine, account
for [`INTEG_LIST`](../../ascend/integrator/integrator.h) and client bindings.

### What Linux does

Three separate mechanisms matter here.

* At link time, [GNU ld `--as-needed`](https://sourceware.org/binutils/docs/ld/Options.html#index-as-needed)
  can omit a library that resolves no outstanding references at its position
  on the command line. It cannot select a solver based on a future request.
* At load time, [`Asc_DynamicLoad`](../../ascend/utilities/ascDynaLoad.c) uses
  `RTLD_NOW | RTLD_LOCAL` on Linux. Required libraries must be found and
  unresolved symbols are bound before the plugin loads successfully.
  `RTLD_LOCAL` limits visibility to later loads. Existing global definitions
  can still take precedence. [`RTLD_LAZY`](https://man7.org/linux/man-pages/man3/dlopen.3.html)
  can defer some function binding but would still require the dependencies.
* At execution time, [demand paging](https://docs.kernel.org/admin-guide/mm/concepts.html#virtual-memory-primer)
  allows mapped code pages to remain nonresident until needed. Paging and
  read-ahead operate on pages, with no guarantee that unused functions cost
  zero memory. Sensitivity vectors and checkpoints are separate allocations.

**Local binding check.** On Ubuntu 24.04, glibc 2.39, SUNDIALS 6.4.1, all 129
dynamic definitions starting with `IDA` in the plain library also appeared
in IDAS. Tiny shared objects referenced function addresses, then a host
inspected their providers with `dladdr` without calling mixed solver APIs.

| Link or load order | `IDACreate` and `IDASolve` | `IDASensInit` |
|---|---|---|
| `-lsundials_ida -lsundials_idas` with `--as-needed` | IDA | IDAS |
| Reversed order, same flags | IDAS | IDAS (plain IDA dropped) |
| IDA plugin loaded locally, then a separate local IDAS plugin | IDAS in the second plugin | IDAS |
| IDA plugin loaded globally, then a local IDAS plugin | IDA in the second plugin | IDAS |

The third case explains why a two-plugin test can appear sound in isolation.
The fourth matters to embedded hosts. Even with a single plugin, check the
host's dependencies if it already uses another SUNDIALS solver with these
symbols. Do not expose or transfer IDA memory handles in ASCEND's public API.

### Build settings and verification

[`SConstruct`](../../SConstruct) defines `IDA_BACKEND` separately from
the existing `WITH_SOLVERS` selection and `WITH_IDA_KLU` option. SCons
can save a non-default request in `options.cache`. Set `IDA_BACKEND=AUTO`
explicitly to clear a previous preference.

[`SConscript`](SConscript) checks the SUNDIALS version, then tries to
compile and link the selected headers and symbols. A link against
`IDACreate` alone cannot distinguish these libraries. The IDAS check
also requires the sensitivity functions used by [`idasens.c`](idasens.c)
and [`idasensevent.c`](idasensevent.c).
A failed probe restores the link list and preprocessor definitions.
An explicit `sundials_ida` or `sundials_idas` in `SUNDIALS_LIBS` pins
`AUTO` to that library. Conflicting choices fail configuration.

[`ida.h`](ida.h) selects one family of headers. The plugin and the
`integrator_ida` CUnit suite share those settings. Only the IDAS build compiles `idasens.c`
and `idasensevent.c` and defines `ASC_IDA_USE_IDAS`. The core ASCEND library
and language bindings have no SUNDIALS dependency. The version string reports the
resolved backend. Use the capability query in application code.

From a configured development tree with CUnit 2.3 or later, Python and SWIG, run

```sh
scons -j4 test solvers/ida solvers/lrslv solvers/qrslv ascxx/_ascpy.so a4 \
  MALLOC_DEBUG=1 WITH_SOLVERS=IDA,LRSLV,QRSLV IDA_BACKEND=AUTO
export LD_LIBRARY_PATH=".${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}:$HOME/.local/lib64:$HOME/.local/lib"
./a4 solvers
readelf -dW solvers/ida/libida_ascend.so test/test | grep sundials_ida
ldd -r solvers/ida/libida_ascend.so test/test
./a4 cutest integrator_ida
./a4 cutest --list-skipped 'integrator_ida.forward_*'
ASC_TEST_IDA_LINSOLVER=DENSE ./a4 cutest integrator_ida
# If built with KLU
ASC_TEST_IDA_LINSOLVER=KLU ./a4 cutest integrator_ida
./a4 pytest test/test_ida_sensitivity.py test/test_ida_cli.py \
  test/test_a4_launcher.py::PytestDisplayLauncher::test_run_and_int_forward_sensitivity_arguments_once
```

[`mallocdebug.tests`](../../test/mallocdebug.tests) includes the whole
`integrator_ida` suite. The [Ubuntu workflow](../../.github/workflows/ubuntu.yml)
runs it with `./a4 cutest -r mallocdebug` and checks the Python interfaces
separately. The sensitivity cases run when SCons selects IDAS. With plain
IDA or no IDA plugin, CUnit lists the same sensitivity cases as skipped.
The `forward_backend` case checks that the built plugin loads and reports
the expected capability for either backend.

The solver list above gives a minimal test build. Omit `WITH_SOLVERS`
to retain your usual selection. Repeat with `IDA_BACKEND=IDA`
and `IDA_BACKEND=IDAS`. Verify the dependency of both files with `ldd`.
After changing a SUNDIALS installation in place, refresh probes with
`--config=force`.

### Rocky 8 Docker results

Local tests used `rockylinux/rockylinux:8.10` on x86-64 with GCC 8.5,
Python 3.6.8, SWIG 3.0.12, SCons 4.8.1 and shared SUNDIALS 7.6.0.
The [Rocky CI workflow](../../.github/workflows/rocky8.yml) still builds
plain IDA only. For local testing, use its SUNDIALS CMake command with
`-DBUILD_STATIC_LIBS=OFF` and separate build and install directories.
Each combination of [package switches](https://sundials.readthedocs.io/en/v7.6.0/sundials/Install_link.html#sundials-packages)
below was tested twice, with `ENABLE_KLU=OFF` and `ENABLE_KLU=ON`.

| `BUILD_IDA` | `BUILD_IDAS` | `AUTO` selected | Explicit `IDA` | Explicit `IDAS` |
|---|---|---|---|---|
| ON | OFF | IDA | Passed | Rejected |
| OFF | ON | IDAS | Rejected | Passed |
| ON | ON | IDAS | Passed | Passed |

All 18 outcomes matched expectations, including switching providers in a
reused ASCEND tree. The four missing-provider requests failed at configure
time. In every successful build, `./a4 solvers` reported the expected backend.
`readelf -dW` and `ldd -r` showed exactly one IDA provider from the selected
prefix for both the plugin and the test executable used in these runs.

| Backend | Dense build, C tests | KLU build, C tests per forced solver | Python sensitivity tests |
|---|---:|---:|---|
| IDA | 90 passed | 93 passed | 7 passed, 19 IDAS-only skips |
| IDAS | 104 passed | 107 passed | 26 passed |

After adding the CLI and nominal values, both KLU builds were retested
on Rocky 8.10 with the same dense and KLU test counts. The combined
[API](../../test/test_ida_sensitivity.py) and
[CLI](../../test/test_ida_cli.py) suites passed 35 tests with IDAS.
Plain IDA passed 10 and skipped 25 IDAS cases. This includes headless
plotting with Matplotlib 3.0.3 and Python 3.6.8. Both builds also passed
the 16 [launcher tests](../../test/test_a4_launcher.py), including argument
forwarding for `run` and `int`.

The KLU builds used `suitesparse-devel` with
`-DKLU_INCLUDE_DIR=/usr/include/suitesparse -DKLU_LIBRARY_DIR=/usr/lib64`.
Run the [CUnit checks above](#build-settings-and-verification) with
`ASC_TEST_IDA_LINSOLVER=DENSE` and `KLU` separately. When switching prefixes
in one tree, pass `SUNDIALS_PREFIX="$prefix"`,
`SUNDIALS_CPPPATH="$prefix/include"` and `SUNDIALS_LIBPATH="$prefix/lib64"`
to SCons together and put the same library directory first in `LD_LIBRARY_PATH`.
The Python checks used pytest 6.2.5, `xorg-x11-server-Xvfb` and
`xorg-x11-xauth`. All ten [pytest isolation tests](../../test/test_pytest_isolation.py)
passed with the default `./a4 pytest` launcher.

With `GCOV=1 MALLOC_DEBUG=1`, `./a4 cutest -r mallocdebug` passed 742 tests
with 98 skips on each dense single-provider build. The builds with KLU,
IPOPT 3.14.19, MUMPS 5.3.5 and NLopt 2.7.1 passed 754 with 86 skips on
each backend. The Rankine external-function test also passed on both.

The separate FPROPS runner returned success even with six failed equilibrium
tests. Without IPOPT and NLopt, the same six failed on the `python3` base
(`6c02e98f`) and on both backends. With both optimizers installed, all 114
passed on each backend. Check the CUnit summary as well as the exit code.
Neither optimizer is required by IDA or IDAS.

The Docker writable layer reached about 2.6 GiB across the builds.
One allocation trace alone took 1.1 GiB. A 2600 MiB tmpfs on `/tmp` kept
the traces off disk, with each trace removed after its run. If `/tmp`
is mounted `noexec`, set `TMPDIR` to a private directory on an executable
filesystem for the binary-token tests. They compile and load a temporary
shared object.

### Ubuntu experiments

The implemented [C tests](../../ascend/integrator/test/test_ida.c) and
[Python tests](../../test/test_ida_sensitivity.py) run on Ubuntu 24.04.
The CUnit suite includes an explicit assertion that the plugin loaded.
For the plain backend, Python checks rejection and an ordinary integration,
then skips IDAS-only numerical tests.

| SUNDIALS configuration | Observed result |
|---|---|
| 6.4.1, both libraries, KLU enabled | `AUTO` used IDAS. Explicit `IDA` retained ordinary integration. Forced dense and KLU tested separately. |
| 6.4.1, IDAS header masked or plain library supplied under the IDAS link name | `AUTO` fell back to IDA with no sensitivity symbols. Required IDAS failed configuration. |
| 6.4.1, plain header masked, KLU off | Explicit `IDAS` built and ran with only IDAS headers. |
| 5.8.0, both libraries in a local prefix | IDAS and plain IDA passed without KLU. |
| 7.6.0, independent IDA-only and IDAS-only prefixes | Each selected the one available backend and passed without KLU. The host also had 6.4.1 installed. |
| 7.6.0, both libraries with SuiteSparse | Both IDA and IDAS passed with dense and KLU solves. |
| Mixed or contradictory library names, missing explicit backend | Configuration rejected. A single provider in `SUNDIALS_LIBS` pinned `AUTO`. |

**Numerical checks.** For $m\dot x=-z$, $z=kx$ the tests compare every
entry at the initial point and four later times, including the sign change
of $z_k$. They exercise both a prescribed $x_0$ and $x_0=u^2$, a two-state
oscillator, a time-dependent input with more parameters than state slots,
ordinary continuation, failure and retry. The Stage 3 event tests exercise
the analytic probe above in ASCEND, including central differences of the
event time, outgoing state and terminal values from independent ordinary
solves at steps $10^{-3}$ and $2\times10^{-4}$. Other tests cover a strict
descending comparison, an identity reset, explicit time in an algebraic
guard, a scheduled nonlinear reset, coincident and nearby reports,
a terminal root, tied crossings and a flat guard.

**Stage 4 checks.** The [rebound example](#repeated-impacts-in-ascend)
has 124 entries across four impact times and three outputs at nine
samples, each with four inputs. On 6.4.1 the maximum absolute error
against the closed form was $3.52\times10^{-12}$. Independent ordinary
runs with relative and absolute tolerances $10^{-12}$ and $10^{-14}$
gave central differences within $1.33\times10^{-5}$ for step
$2\times10^{-4}$ and $1.31\times10^{-7}$ for step $2\times10^{-5}$.
Each run found its own impact times.

* [Resting rebound](../../models/johnpye/dyn/resting_rebound.a4c) reaches
  $y=r$, $v=0$ with the corresponding sensitivities and retains the last
  impact time. SUNDIALS can warn about identically zero root functions
  while the ball is at rest. In ideal rebound the configured event
  accumulation limit stops the solve with no sensitivity result.
* [Overflowing weir](../../models/johnpye/dyn/overflowing_weir.a4c)
  switches at $t=7/12$. Its reverse comparison stays on the same surface
  at the moving crossing. The fixed-time derivative of overflow jumps,
  while its value and moving derivative remain zero at the event.
* In the [sawtooth](../../models/test/ida/reinit_discrete.a4c), real
  memory enters the next guard. The first three event times are 1, 2.5
  and 4.5, with derivatives 0, 1 and 3 with respect to `dperiod`.
* The [event fixtures](../../models/test/ida/sensitivity_events.a4c)
  cover a reset followed by a guard in the same batch, `pre` within and
  across batches, intermediate consistency, changed algebraic coordinates,
  a disappearing output, a replaced differential pair and a reset kink.
  The independent schedules test repeats with guard factors $10^{-15}$,
  1 and $10^{14}$. With a fixed threshold the two terms of
  $U_z=S_z+\dot z\tau_p$ can cancel down to roundoff. The guard check
  accounts for the size of the terms before cancellation.

The nonlinear case has $(1+ax)\dot x=-z$, $z=kx+b$ and
$x_0^2+ax_0=u$ on the positive branch. It tests a variable mass,
a zero-valued coefficient and a parameter used only in `INITIAL`.
With 6.4.1, relative tolerance $10^{-11}$, absolute tolerance $10^{-13}$
and QRSlv feasibility tolerance $10^{-12}$, the maximum absolute difference
over 40 entries against fresh ordinary central differences was
$1.63\times10^{-7}$ or less for step $10^{-3}$ and $9.83\times10^{-8}$
or less for step $2\times10^{-4}$. Reducing the difference step can
amplify integration and initialization error. At ten times looser
integration tolerances the smaller step gave about $2\times10^{-6}$.

**A difficult forward case.** In `ida_sensitivity_forcing`, set
$a=1$ and $b=c=d=0$. The state is exactly linear while three derivatives
are curved. Staggered IDAS can stay at low order here. With 7.6.0, serial
dense solves, $x_0=0$ and final time 1, the following are measured costs
and maximum absolute errors at the endpoint. The local tolerances are
not global derivative error bounds.

| Relative tolerance | Absolute tolerance | Internal steps | Largest error |
|---:|---:|---:|---:|
| 1e-5 | 1e-7 | 1,565 | 2.86e-4 |
| 1e-7 | 1e-9 | 15,510 | 2.90e-5 |
| 1e-9 | 1e-11 | 154,862 | 2.78e-6 |

The tight case also required 154,862 steps on 6.4.1. In a trial swapping
the coupling method to `IDA_SIMULTANEOUS` on 6.4.1 the derivative with
respect to $d$ was approximately 0.93 instead of 0.25. The implementation
uses `IDA_STAGGERED` with sensitivity error control. Check convergence
as tolerances tighten and allow adequate internal steps. The solver
discards the result if it hits the substep limit.

**Ordinary integration cost.** [`small_dae.py`](benchmarks/small_dae.py)
timed `integ.solve()` with no sensitivities, using two separately linked
builds of the current wrapper, the same `libascend` and the same Python
bindings. On an i7-9700 with GCC 13.3, each case used 12 pairs of fresh
processes pinned to one CPU, alternating order. Each process discarded three
warmups. Times are medians of process medians. The last column is the
median of the within-pair ratios.

| Unknowns | Pattern and solver | Timed solves per process | IDA ms | IDAS ms | IDAS / IDA |
|---:|---|---:|---:|---:|---:|
| 8 | Band, DENSE | 65 | 0.506 | 0.505 | 0.994 |
| 64 | Band, KLU | 17 | 3.307 | 3.292 | 1.003 |
| 64 | Dense, DENSE | 7 | 35.311 | 35.250 | 0.997 |
| 256 | Band, KLU | 7 | 13.174 | 13.180 | 0.998 |

Each process checked the plugin path and selected library in
`/proc/self/maps`. Endpoint errors matched within each pair and stayed
below `1.04e-8`. These timings on SUNDIALS 6.4.1 show similar costs
for the implemented builds. The ratios are point estimates. For example,
the middle half of the paired ratios for 64 unknowns with KLU spanned
about 0.989 to 1.004.

**Changing the reporting driver.** With plain IDA in both builds,
the one-step driver took 1.5% to 3.4% longer than the previous
`IDA_NORMAL` loop on the same four cases by median paired time. In
the 8- and 64-variable band cases, both drivers took 57 steps, with
24 Jacobian evaluations for the new driver and 23 for the old one.
The new driver groups calls under one interrupt handler until a
report or root is reached. On X49, the new driver using IDA and
the new driver using IDAS produced identical ordinary trajectories
and final variables at the archival benchmark tolerances. Both used
430 steps, 634 residual evaluations and 48 integration Jacobians.

### Checks with fboard2 models

The local [reporting tests](../../test/test_ida_sensitivity.py) compare
the state, its time derivative, an algebraic variable and both sensitivity
rows on sparse, dense and irregular grids. The ordinary event test samples
one nanosecond either side of a switch and also stops exactly at the switch.
The [C test](../../ascend/integrator/test/test_ida.c) exercises a nonzero
start index and a one-step budget.

For a larger check, use the current build with a separate copy of the
`fboard2` model library. The [verification script](benchmarks/tga_sensitivity.py)
needs no experimental data. These runs used `fboard2` at `502007d3`,
QRSlv, IDAS and KLU with SUNDIALS 6.4.1 on Ubuntu and 7.6.0 on Rocky 8.
Append `--ordinary` to check just the state trajectory and reporting grid
on either backend.

The `fboard2` copies of `ideal_rebound`, `resting_rebound`,
`overflowing_weir` and [`lengthening_sawtooth`](../../models/johnpye/dyn/lengthening_sawtooth.a4c)
are identical to those here. Extending the sawtooth to 64 events gives
$\tau_n=n+n(n-1)\,\mathrm{dperiod}/2$ at the default initial state.
At `dperiod = 0.5` the 64th event occurred at 1072 s, within
$2.6\times10^{-10}$ s. Its derivatives with respect to `dperiod` and
$y_0$ were $(2016,-1)$.

The checker follows the setup order of `tga_fit_a4sqp.py`. It selects
QRSlv first, then runs the model methods. IDA now refreshes the cached
fixed flags for the whole solver variable list before applying its filters.
This matters when a method fixes time after system construction and time
occurs explicitly in an equation. The [local regression](../../test/test_ida_sensitivity.py)
uses the polynomial forcing model to cover this order on both backends.

```sh
# A focused solver build also needs the external Python module for fboard2.
scons models/johnpye/extpy
library=$(mktemp -d)
git archive 502007d3 models | tar -x -C "$library"
./a4 script solvers/ida/benchmarks/tga_sensitivity.py -- \
  --models "$library/models" --solver KLU
./a4 script solvers/ida/benchmarks/tga_sensitivity.py -- \
  --models "$library/models" --solver KLU --cells 9 --radial 3
./a4 script solvers/ida/benchmarks/tga_sensitivity.py -- \
  --models "$library/models" --solver KLU --cells 10 --radial 5 \
  --end 600 --samples 200
```

* `firstorder_shrinking_core` fixes $T=T_{ref}$. Before exhaustion,
  $X=1-(1-k_{ref}t)^3$ and $X_{k_{ref}}=3t(1-k_{ref}t)^2$. Across eight
  reports through 300 s, the largest absolute errors were $4.1\times10^{-16}$
  in $X$ and $1.8\times10^{-13}$ in its derivative.
* The [archival X49 parameters](benchmarks/x49_legacy.a4c.in) exercise
  `tgadyn_msbed_linked_radial_configurable`. The large run has 350
  differential and 4,110 algebraic unknowns. Both modes used
  `rtol=1e-8`, scalar `atol=1e-10` and a 100,000-step budget per interval.
  The four shared reports agreed exactly when adding the other samples,
  separately for ordinary runs and for forward runs including all columns.

The unmodified `fboard2` fitting routine also returned all nine requested
rows in a separate synthetic shrinking-core trial through 600 s. At its
default settings the maximum absolute residual for unit weights was
$8.85\times10^{-6}$ on both backends. The tighter settings above are
useful when validating derivatives against small changes in a trajectory.

To check units away from the reference temperature, set `T` to 960 K
after `prepare_dynamic` and request `[m.k_ref, m.E_a, m.T]` for
`[m.reduction_degree]`. Use the model's gas constant from
`ascpy.Units("GAS_C").getConversion()`. With $k=k_{scm}$, the analytic
activation energy derivative is $3t(1-kt)^2 k (1/T_{ref}-1/T)/R$.
At 300 s the solver gave $1.06210\times10^{-6}$ per J/mol, or
$1.06210\times10^{-3}$ per kJ/mol of the fitted input.

For each fixed multiplier $p$, the checker calculates
$D_h(t)=[X(t,p(1+h))-X(t,p(1-h))]/(2hp)$ with fresh ordinary simulations.
It reports $\max_t |D_h-X_p|/\max_t |X_p|$ for each column, so a zero
crossing does not cause division by a near-zero point value. The table
gives the largest scaled error among the four columns. The state comparison
is the maximum absolute difference between ordinary and forward runs.

| Platform | Bed × radial | Unknowns | End (s) | Reports | State difference | Scaled error at 1% | Scaled error at 0.5% |
|---|---|---:|---:|---:|---:|---:|---:|
| Ubuntu | 3 × 3 | 936 | 3 | 35 | 5.70e-11 | 3.66e-4 | 9.26e-5 |
| Rocky 8 | 3 × 3 | 936 | 3 | 35 | 1.55e-10 | 3.66e-4 | 9.25e-5 |
| Ubuntu | 9 × 3 | 2,568 | 3 | 35 | 2.48e-10 | 1.08e-4 | 2.73e-5 |
| Rocky 8 | 9 × 3 | 2,568 | 3 | 35 | 2.51e-10 | 1.08e-4 | 2.66e-5 |
| Ubuntu | 10 × 5 | 4,460 | 600 | 205 | 2.42e-10 | 4.07e-4 | 1.02e-4 |
| Rocky 8 | 10 × 5 | 4,460 | 600 | 205 | 4.00e-10 | 4.07e-4 | 1.02e-4 |

The last case reached $X(600)=0.9990994315$. On Rocky 8 the two ordinary
backends also agreed exactly on the final value returned by the checker.
The final derivatives in the script's input order were approximately
$1.72165\times10^{-5}$
for `k_bed_multiplier`, $-0.0384337$ for `k_part_multiplier`,
$5.02900\times10^{-6}$ for `k_fb_multiplier` and $-0.000140702$
for `d_int_multiplier`. Validate other parameters separately, especially
those that affect setup methods, branch choices or the point of exhaustion.

#### Plotting the X49 transport sensitivities

Use the archived model library created above. The setup method selects
ordinary observations. Only the reduction degree is needed for the
sensitivity plot.

```sh
sed 's/@CELLS@/10/g;s/@RADIAL@/5/g' solvers/ida/benchmarks/x49_legacy.a4c.in \
  > "$library/batch_case_X49.a4c"
ASCENDLIBRARY="$library/models:$PWD/models" ./a4 run "$library/batch_case_X49.a4c" \
  -r setup_X49 --duration 600 --steps 200 --units s \
  --sens-of core.reduction_degree \
  --wrt core.k_bed_multiplier --wrt core.k_part_multiplier \
  --wrt core.k_fb_multiplier --wrt core.d_int_multiplier \
  --output x49-observations.tsv --sens-output x49-samples.tsv --plot
```

The 4,460-unknown Ubuntu KLU run gave 201 samples. The two tables agreed
on $X$ within $4.8\times10^{-16}$ after text formatting. Changing the CLI
relative tolerance from $10^{-9}$ to the benchmark's $10^{-8}$ changed
each derivative by less than $4\times10^{-9}$ of its column peak.
On a 3 × 3 grid through 3 s, independent CLI runs with centred parameter
perturbations of 1% and 0.5% gave maximum errors of $3.66\times10^{-4}$
and $9.26\times10^{-5}$ of the corresponding column peaks.

The largest predicted effect was about 0.00167 in reduction degree at
75 s for a 1% increase in `k_bed_multiplier`. The 1% curves for
`k_part_multiplier` and `d_int_multiplier` agreed within
$3\times10^{-15}$ over the whole run. These scaled columns give almost
the same information for this trajectory. Fitting both from this
measurement alone would be poorly conditioned. Check additional outputs
or experimental conditions before treating them as independent estimates.

### Does an ordinary IDAS solve have zero overhead?

**No.** The [6.4.1 IDAS implementation](https://github.com/LLNL/sundials/blob/v6.4.1/src/idas/idas.c)
starts with sensitivity and adjoint integration disabled. Avoid
`IDASensInit`, `IDAAdjInit`, derivative assembly for extra parameters and
checkpointing on an ordinary run. Some fixed bookkeeping still remains.

The following additional measurements used an earlier selection-only
prototype on 6.4.1 with sensitivity requests disabled. The two plugins
ran 40 fresh process pairs per case, pinned to the same core, with balanced
randomized order. Each process verified the loaded plugin and SUNDIALS
library in `/proc/self/maps`. Timings cover `integ.solve()`. Positive changes
mean IDAS took longer. The last two columns use paired ratios, so they need
not equal the ratio of the two separate medians.

| ASCEND case | Median IDA ms | Median IDAS ms | Median paired change | Interval for median change |
|---|---:|---:|---:|---:|
| Nonlinear X49, KLU | 272.25 | 273.51 | +0.30% | −1.86% to +3.20% |
| Sawtooth, 100 resets, DENSE | 17.16 | 17.07 | −1.45% | −2.47% to +0.07% |

The intervals use the 14th and 27th sorted ratios of 40, a two-sided
sign interval with about 96% coverage assuming independent continuous
pairs. Both include zero change. Timing noise could hide a small slowdown.
These experiments neither establish a universal speedup nor demonstrate
equivalence to within 1%.

* [Archival X49](benchmarks/tga.py) used the `0062317c` model library,
  3 bed cells, 3 radial segments and 936 unknowns. Each process solved
  once to 3 s with 30 intervals, `rtol=1e-6` and scalar `atol=1e-8`. Both
  backends produced identical recorded trajectories and final variable
  values. Integration took 460 steps, 692 residual evaluations and 49
  Jacobian evaluations each, excluding initial consistency.
* [Discrete sawtooth](../../models/test/ida/reinit_discrete.a4c) ran to
  2575.25 s in 23 output intervals with `rtol=1e-8` and scalar `atol=1e-9`.
  Each process reset model values between solves and reported the
  median of nine solves after two warmups. Both reached the expected last event at 2575 s,
  period 51 and terminal state 0.25 within `1e-6`.

**Separating solver work from elapsed time.** In separate Callgrind 3.22
runs, collecting only inside `integrator_ida_solve` gave the following
instruction counts. The small native comparison uses the installed
`idaRoberts_dns.c` Robertson example, switching only solver headers and
the linked library, collecting inside each `IDASolve` call. Neither
backend computed sensitivities.

| Profiled work | IDA instructions | IDAS instructions | Change |
|---|---:|---:|---:|
| X49, one ASCEND solve | 2,207,567,009 | 2,207,658,371 | +0.004% |
| Sawtooth, 11 ASCEND solves | 1,316,187,194 | 1,324,138,105 | +0.604% |
| Robertson, native calls | 4,748,159 | 4,823,458 | +1.59% |

Each profile is a single comparison. Valgrind reported a heap segment
growth warning on both X49 profiles. Both completed with matching states
and counters. All timings above were collected outside Valgrind. Instruction
counts measure work on this build and do not predict a percentage slowdown.

**Heap use.** Valgrind Memcheck counted 1,408 bytes for `IDACreate` in
IDA and 2,152 bytes in IDAS, a difference of 744 bytes per new object.
This subtracts a context-only run and was checked with 1 and 100
create/free pairs sharing one context. Both freed all allocations. This
measures the initial solver object only, before allocating model vectors.

**Library mappings.** For the 64-variable band case, ten fresh processes
per backend gave the following medians from `/proc/self/smaps` for just
the solver library.

| Library | File bytes | Mapped KiB | Resident KiB after discovery | Resident KiB after solves | Private dirty KiB after solves |
|---|---:|---:|---:|---:|---:|
| `libsundials_ida.so.6` | 362488 | 360 | 112 | 352 | 8 |
| `libsundials_idas.so.5` | 518136 | 512 | 120 | 512 | 8 |

These are library mappings only. Resident memory includes shareable pages
and excludes heap allocations. The extra mapped code is a small cost here.
Dependency availability and symbol ownership drive the build decision.

## Fitting this into ASCEND

### Call contract and data lifetime

The [C API](../../ascend/integrator/integrator.h) has an optional solve
function on each integrator instance. Set the engine, analyze, supply a
sample list and reporter just as for an ordinary run.
`integrator_has_forward_sensitivities(sys)` checks the capability.
`integrator_solve_forward(sys, i0, i1, &request)` borrows three ordered
lists of canonical instance pointers for the call. The subrange includes
both endpoints. It returns `NULL` on failure. Release a successful result
with `integrator_free_sensitivities`.

For a sample offset `s`, output `i` and input `j`, read the derivative
from `values[(s * n_outputs + i) * n_inputs + j]`, its nominal output
from `output_values[s * n_outputs + i]` and the starting input from
`input_values[j]`. The result owns its numbers and times, including
`events` and the `sample_events` index. Each event stores
`outputs_before`, `outputs_after`, four output-by-input matrices, an
input-length `dt` vector, a copied root name and a list of action targets
and iteration numbers.
The caller keeps the variable labels and model units. Result storage is
$O((n_\mathrm{samples} + 4 n_\mathrm{events}) n_\mathrm{outputs} n_\mathrm{inputs})$
for the matrices. The nominal values add
$(n_\mathrm{samples} + 2n_\mathrm{events}) n_\mathrm{outputs} + n_\mathrm{inputs}$
doubles. Select only the inputs and outputs needed. Streaming can be added separately.

The [C++ wrapper](../../ascxx/integrator.h) and `ascpy` expose this as
`solveWithSensitivities(parameters, outputs, initialStates=[])`.
`ForwardSensitivities` owns the result independently of the model.
`getInputValues()` gives the input vector at solve entry.
`getMatrix(s)` and `getOutputValues(s)` accept a zero-based sample
index. `getEventOutputValues(j, after)` gives the corresponding event
side. All use ASCEND base units. Reusing the integrator or deleting it
leaves previous results intact.

### Smooth implementation

1. [`idasens.c`](idasens.c) validates instance identities before solving.
   It maps columns by master variable identity across the temporary
   `INITIAL` ordering and rebuilds state and derivative indices after
   normal reanalysis. Duplicate parameter aliases are one physical input.
2. [`integrator_initialise_with_hook`](../../ascend/integrator/integrator.c)
   runs an optional callback on the converged `SYSTEM_BUILD_INITIAL` system
   before restoring it. `ida_sens_initial` uses a sparse `linsolqr`
   factorization of $I_u$ and a right hand side $-I_p$ for each parameter.
   It scales columns by nominal magnitudes and normalizes rows. A singular
   linearization is an error even if the nonlinear equations converged.
   The normal solver client, build mode and derivative defaults are restored
   on error too. Only the differential-state derivatives seed `YA_YDP`.
3. The sensitivity residual uses [`relman_diff3`](../../ascend/system/relman.c)
   in safe mode, once per active relation per evaluation, with fixed variables
   included. Workspace covers the maximum relation incidence. In each
   input direction it forms $F_y s+F_{\dot y}\dot s+F_p$ directly.
   The ordinary Newton matrix $F_y+c_j F_{\dot y}$ would lose information.
   `autodiff` controls the primal Newton matrix. The sensitivity callback
   always requires valid gradients, including from external functions.
4. [`ida.c`](ida.c) starts `IDASensInit` before `IDACalcIC`. Staggered
   sensitivity integration uses `IDASensEEtolerances` and
   `IDASetSensErrCon`. `IDASetSensParams` receives positive input scales
   from absolute nominals, falling back to magnitude and then one.
   The analytic callback needs no mutable parameter array.
   `IDAGetSensConsistentIC` retrieves the initial vectors before
   `IDAReInit` and `IDASensReInit` restart both systems together.
5. The initial sample uses those consistent vectors. On later steps
   `IDAGetDky` evaluates the state and its time derivative at each report
   time, and `IDAGetSensDky(mem, t, 0, ...)` evaluates the tangent columns
   at that same time. The order zero selects the sensitivities themselves.
   A solve-local context keeps scratch vectors and mappings until IDAS has
   been freed. Errors discard the matrix. An ordinary run has no active
   sensitivity context.

[`models/sensitivity`](../../models/sensitivity/sensitivity.c) provides
a useful static input and output convention. Its equilibrium solve omits
time propagation. [`idaio.c`](idaio.c) exports local derivative blocks.
A matrix dump at one instant cannot supply a trajectory derivative.

### Future adjoint work

There is a specific reliability issue worth testing separately. The
[SUNDIALS 7.8.0 changelog](https://github.com/LLNL/sundials/blob/v7.8.0/CHANGELOG.md)
reports a fix to the IDAS quadrature predictor after `IDACalcIC`. It could
make checkpoint replay disagree with the original trajectory. This is
specific to that path. The forward implementation uses neither quadrature
nor replay. The older standalone experiment is too narrow to establish
reliability across arbitrary DAEs.

For reverse mode call `IDAAdjInit` after primal initialization, replace
`IDASolve` by `IDASolveF` and retain the checkpoints. Use `IDACreateB`,
`IDAInitB`, a dedicated backward linear solver and `IDAQuadInitB`.
Advance with `IDASolveB`, extract `IDAGetB` and `IDAGetQuadB`. For
interior samples stop at their exact times, apply the point costs and
restart with `IDAReInitB` and `IDAQuadReInitB` preserving the accumulator.
Test checkpoint spacing and interpolation error independently of the
requested output grid. Save and restore the published final model state
and suppress reporter writes and side effects during replay.

### Hybrid implementation

1. [The IDA driver](ida.c) installs the returned root state before
   `ida_cross_boundary` can change the active equations or their ordering.
   [The event code](idasensevent.c) interpolates with `IDAGetSensDky` at
   that root. The last accepted internal step may lie beyond the root.
2. Solve the scaled sparse $K$ system for the dependent sensitivities
   and the time direction. Differentiate a real boundary using its
   relation gradient. For direct comparisons, the [expression evaluator](../../ascend/integrator/integrator.c)
   propagates the directions through the same signed residual used by
   IDA. Check the guard rate against the crossing direction, cancellation
   scale and the relation nominal divided by the time scale. A direct
   guard has no relation nominal. Use the peak absolute residual observed
   over the interval divided by the larger of the time scale and the
   elapsed time. Compute moving derivatives before changing the mode.
3. `IDASensToggleOff` keeps the old tangent equations out of intermediate
   consistency solves. [Event iteration](idaboundary.c) checks real
   boundaries after logical reconfiguration. A guard hook checks direct
   comparisons at evaluation, since a previous action in the same batch
   can change the result. The action hook records applied targets and
   differentiates each real assignment before its primal write. Save
   each original value and row on the first write in that batch.
4. Rebuild the active mapping by master variable identity and project
   the moving rows after every consistency solve. Keep real memory rows
   separately from IDAS vectors. Convert to fixed time with the settled
   flow and restart using `IDASensReInit`. An informational root needs
   no restart.
5. A rebound can produce a numerical release a few units of roundoff
   after impact. Combine it with the preceding event only after a real
   reset on the same retained boundary, with opposite direction and
   matching independently computed time gradients. A settled contact
   can keep the guard identically zero. At the endpoint accept this
   case only if every evaluation since restart was zero and the
   selected perturbations preserve the equality.
6. For adjoints retain **one checkpoint history per smooth interval**. The
   first implementation can keep separate IDAS objects, each with its own
   matrices, solver, mappings and frozen mode data. Never integrate or
   interpolate through a reset. Restore the matching ASCEND mode for every
   interval and check its signature. Disable forward root finding for replay
   with `IDARootInit(mem,0,NULL)`. [`IDASolveB` has no root finding](https://sundials.readthedocs.io/en/latest/idas/Usage/ADJ.html).
   Start at the recorded right endpoint, reverse that segment, apply the
   stored jump transpose and continue to the previous segment. For many
   events, retain boundary snapshots and regenerate bounded batches of
   segments, verifying the reconstructed trajectory. Report divergence.

## Delivery and acceptance tests

| Stage | Scope | Checks |
|---|---|---|
| 0, implemented | Library selection and capability query | Selection, clean fallback, dependency isolation, early rejection and plain solves on Ubuntu and [Rocky 8](#rocky-8-docker-results). |
| 1, implemented | Smooth forward matrices with prescribed differential initial values and `YA_YDP` | Closed-form derivatives for states and algebraic outputs at every sample, oscillator transition matrix, parameter order and alias rejection. |
| 2, implemented | Forward differentiation of `INITIAL` and consistent DAE startup | Compare to the analytic solution and fresh ordinary solves, including parameter-only initialization, a variable mass, zero-valued inputs, singular startup and retry. |
| 3, implemented | Isolated switches and single resets in forward mode | ASCEND probe, fixed schedule, identity reset, algebraic guard, pure reset, $\tau_p$, both event sides and terminal derivatives. |
| 4, implemented | Same-time cascades, real memory and changed incidence with fixed differential pairs and dimension | [Repeated impacts](#repeated-impacts-in-ascend), settling, accumulation stop, weir, sawtooth, action order, `pre`, guard ties and changes of algebraic coordinates. |
| Separate future work | Adjoints for smooth systems, then hybrid systems | Test the transpose of initialization, terminal and sampled losses, integrals and replay. Compare $w^T(Jd)$ and $d^T(J^Tw)$ for random seeds. |

For new cases sweep the central-difference step and tighten integration and
initialization tolerances. Reinitialize from the same model data. For events
compare identities, directions and action order while letting perturbed roots
move. Include failure cases for grazing, tied roots, lost events, singular
data, changing dimension and Zeno stops. For reverse solves test jump and projection
transpose identities separately, run long enough to cross several checkpoints
and confirm the published final state and event log remain unchanged.
