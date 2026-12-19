/*
 * Least-squares core solve utilities for A4SQP.
 *
 * This file is deliberately independent of ASCEND. Frontends provide
 * residual/Jacobian callbacks and storage for the current iterate.
 */

#ifndef ASC_A4SQP_LSQ_H
#define ASC_A4SQP_LSQ_H

#include "a4sqp_types.h"

/* Adapters have already mapped absent sides to A4SQP_NO_*_BOUND. */
static inline int a4sqp_lsq_bounded(const real64 *lower, const real64 *upper, int col){
	return (lower && !a4sqp_core_is_lower_inf(lower[col])) || (upper && !a4sqp_core_is_upper_inf(upper[col]));
}

static inline int a4sqp_lsq_first_bound(int n, const real64 *lower, const real64 *upper){
	for(int i=0; i<n; ++i){
		if(a4sqp_lsq_bounded(lower,upper,i))return i;
	}
	return -1;
}

enum A4SqpLsqMode {
	A4SQP_LSQ_MODE_GAUSS = 0,
	A4SQP_LSQ_MODE_LM,
	/* Requires an unbounded problem, a full-rank jointly affine block and an exact objective Hessian. */
	A4SQP_LSQ_MODE_PROJECTED_NEWTON,
	A4SQP_LSQ_MODE_CONTINUATION
};

static inline int a4sqp_lsq_requires_projection(enum A4SqpLsqMode mode){
	return mode == A4SQP_LSQ_MODE_PROJECTED_NEWTON || mode == A4SQP_LSQ_MODE_CONTINUATION;
}

enum A4SqpLsqLinearSolver {
	A4SQP_LSQ_LINEAR_DEFAULT = 0,
	A4SQP_LSQ_LINEAR_NORMAL = 1,
	A4SQP_LSQ_LINEAR_DENSE_QR = 2
};

enum A4SqpLsqDampingUpdate {
	A4SQP_LSQ_DAMPING_NIELSEN = 0,
	A4SQP_LSQ_DAMPING_MINPACK = 1,
	A4SQP_LSQ_DAMPING_BOLD = 2,
	A4SQP_LSQ_DAMPING_TRUST = 3
};

enum A4SqpLsqStatus {
	A4SQP_LSQ_SOLVED = 0,
	A4SQP_LSQ_MAX_ITER = 1,
	A4SQP_LSQ_EVAL_ERROR = 2,
	A4SQP_LSQ_LINEAR_ERROR = 3,
	A4SQP_LSQ_INVALID_PROBLEM = 4,
	A4SQP_LSQ_GRADIENT_REJECTED = 5,
	A4SQP_LSQ_BOUND_VIOLATION = 6
};

struct A4SqpLsqOptions {
	enum A4SqpLsqMode mode;
	enum A4SqpLsqLinearSolver linear_solver;
	int max_iter;
	int max_backtrack;
	int scaled_stationarity;
	enum A4SqpLsqDampingUpdate damping_update;
	real64 grad_tol;
	real64 acceptable_tol;
	real64 step_tol;
	real64 lambda_init;
	real64 lambda_min;
	real64 lambda_max;
};

struct A4SqpLsqIteration {
	int iter;
	real64 objective;
	real64 grad_inf;
	real64 step_norm;
	real64 lambda;
	real64 alpha;
	int accepted;
};

struct A4SqpLsqStats {
	int iterations;
	real64 objective;
	real64 grad_inf;
	real64 step_norm;
	real64 lambda;
	int accepted_steps;
};

struct A4SqpLsqProjection {
	int32 n_linear;
	const int32 *linear_cols;
	int (*eval_affine_model)(
		void *userdata,
		const real64 *x,
		int32 n_linear,
		real64 *offset,
		real64 *linear_jac_rowmajor
	);
};

struct A4SqpLsqProblem {
	int32 n_var;
	int32 n_res;
	const real64 *weights;
	const real64 *x_lower;
	const real64 *x_upper;
	void *userdata;
	int (*eval_residuals)(void *userdata, const real64 *x, real64 *residuals);
	/* On success fill the first *nnz entries of columns and values,
	 * with 0 <= *nnz <= capacity and column indices in [0,n_var). */
	int (*eval_jacobian_row)(
		void *userdata,
		int32 row,
		int32 capacity,
		int32 *columns,
		real64 *values,
		int32 *nnz
	);
	/* Called after an accepted step. Return zero to continue. A nonzero
	 * result stops the LSQ solve with A4SQP_LSQ_EVAL_ERROR at the reported
	 * iterate, without further model evaluations. For direct Gauss/LM
	 * steps grad_inf is the last gradient used to compute the step. */
	int (*progress)(void *userdata, const struct A4SqpLsqIteration *iteration);
	const struct A4SqpLsqProjection *projection;
	/* Optional exact Hessian of 0.5 * sum_i weights[i] * residuals[i]^2
	 * at x, in original solver coordinates (unit weights when NULL).
	 * Fill both triangles of the caller's n_var-by-n_var row-major buffer.
	 * Return zero on success. Excludes penalties, scaling and projection. */
	int (*eval_objective_hessian)(void *userdata, const real64 *x, real64 *hessian);
	/* Positive SQP variable scales, x = x_scale * x_scaled. Model callbacks
	 * always receive physical values. NULL selects unit scales. */
	const real64 *x_scale;
};

static inline real64 a4sqp_lsq_nominal(const struct A4SqpLsqProblem *problem, int32 i){
	return problem->x_scale ? problem->x_scale[i] : 1.0;
}

/* Settings for the whole pre-solve. options.max_iter is the requested
 * LSQ limit (zero inherits sqp_limit) until a plan has been selected. */
struct A4SqpLsqSettings {
	struct A4SqpLsqOptions options;
	const char *mode_name;
	const char *hessian;
	int automatic;
	int sqp_limit;
	int keep_improved;
	int scaling_enabled;
	int scale_from_start;
	real64 lower_inf, upper_inf;
};

enum A4SqpLsqOutcome {
	A4SQP_LSQ_HANDOFF,
	A4SQP_LSQ_STRICT,
	A4SQP_LSQ_ACCEPTABLE,
	A4SQP_LSQ_LIMIT,
	A4SQP_LSQ_DISCOVERY_ERROR
};

/* AUTO starts with ordinary LM. Only a stalled large fit can request a block. */
struct A4SqpLsqPlan {
	int first_limit;
	int budget;
	int discover;
};

struct A4SqpLsqResult {
	struct A4SqpLsqStats stats;
	struct A4SqpLsqPlan plan;
	enum A4SqpLsqStatus status;
	int remaining;
	int affine_fallback;
	int handoff_improved;
	int lm_iterations;
	int continuation_attempted;
	enum A4SqpLsqStatus continuation_status;
	int gradient_checked;
};

/* Discovery is optional. A positive result supplies a projection owned by
 * the adapter until the pre-solve returns. Zero keeps the LM result. A
 * negative result forbids further evaluation (e.g. a lost model workspace). */
typedef int (*A4SqpLsqDiscover)(void *data, const real64 *start, int used, int remaining,
	struct A4SqpLsqProjection *projection);
/* Verify a candidate against the original objective in SQP coordinates.
 * Both adapters retain the resulting evaluation for endpoint reporting. */
typedef real64 (*A4SqpLsqCheckGradient)(void *data, const real64 *x);

/* Full objective check using the same active bounds as direct LM. */
A4SQP_CORE_EXPORT real64 a4sqp_lsq_gradient_inf(int32 n, const real64 *x,
	const real64 *lower, const real64 *upper, const real64 *gradient, const real64 *x_scale);

/* Returns x at the solution or at the selected SQP starting point.
 * stats describe the LSQ attempt even when x is restored on handoff. */
A4SQP_CORE_EXPORT enum A4SqpLsqOutcome a4sqp_lsq_presolve(
	const struct A4SqpLsqProblem *problem, const struct A4SqpLsqSettings *settings,
	real64 *x, A4SqpLsqDiscover discover, A4SqpLsqCheckGradient check_gradient,
	struct A4SqpLsqResult *result
);

A4SQP_CORE_EXPORT struct A4SqpLsqPlan a4sqp_lsq_plan(
	const struct A4SqpLsqProblem *problem, const char *hessian,
	int automatic, int allow_discovery, int sqp_limit, int requested_limit
);

static inline int a4sqp_lsq_stalled(enum A4SqpLsqStatus status){
	return status == A4SQP_LSQ_MAX_ITER || status == A4SQP_LSQ_LINEAR_ERROR
		|| status == A4SQP_LSQ_GRADIENT_REJECTED;
}

/* Run on a private copy of the original start after discovery. Require a
 * gradient norm from the original objective before reporting convergence.
 * Retain the LM point on rejection and count both attempts either way. */
A4SQP_CORE_EXPORT enum A4SqpLsqStatus a4sqp_lsq_retry_continuation(
	const struct A4SqpLsqProblem *problem, struct A4SqpLsqOptions options,
	int budget, real64 *trial, real64 *x, enum A4SqpLsqStatus *status,
	struct A4SqpLsqStats *stats, real64 (*check_gradient)(void *, const real64 *)
);

/* Internal LAPACK-backed continuation solver, after common validation. */
enum A4SqpLsqStatus a4sqp_lsq_continuation(const struct A4SqpLsqProblem *,
	const struct A4SqpLsqOptions *, real64 *, struct A4SqpLsqStats *);

A4SQP_CORE_EXPORT enum A4SqpLsqStatus a4sqp_lsq_solve(
	const struct A4SqpLsqProblem *problem,
	const struct A4SqpLsqOptions *options,
	real64 *x,
	struct A4SqpLsqStats *stats
);

#endif
