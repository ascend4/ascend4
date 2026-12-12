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
can also fill in. Native ASCEND still declares the entire lower triangle,
even though assembly now writes directly into that triangle. Variable
ordering matters. A sparse matrix with distant couplings can have a large
bandwidth.

The CUnit cases `solver_a4sqp.a4sqp_banded_exact` and
`solver_a4sqp.a4sqp_projection_basis` check numerical behavior separately
from timing. The first case also forces an indefinite step and checks the
replayed secant slope before exact Newton resumes.
