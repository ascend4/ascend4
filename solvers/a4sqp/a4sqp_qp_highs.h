/*
 * HiGHS QP backend experiments for A4SQP.
 */

#ifndef ASC_A4SQP_QP_HIGHS_H
#define ASC_A4SQP_QP_HIGHS_H

#include "a4sqp_core_view.h"

#define A4SQP_QP_COL_STEP 1
#define A4SQP_QP_COL_ELASTIC_LOWER 2
#define A4SQP_QP_COL_ELASTIC_UPPER 3

#define A4SQP_QP_DEFAULT_ELASTIC_PENALTY 100.0

struct A4SqpStepHessian {
	int32 n;
	int is_sparse;
	int32 nnz;
	const real64 *dense;
	const int32 *start;
	const int32 *index;
	const real64 *value;
};

struct A4SqpQp {
	int32 num_step_col;
	int32 num_elastic_pair;
	int32 num_col;
	int32 num_row;
	int32 num_nz;
	int32 q_num_nz;
	uint32 *col_kind;
	int32 *col_var_index;
	int32 *col_rel_index;
	int32 *row_rel_index;
	real64 *col_cost;
	real64 *col_lower;
	real64 *col_upper;
	real64 *row_lower;
	real64 *row_upper;
	int32 *a_start;
	int32 *a_index;
	real64 *a_value;
	int32 *q_start;
	int32 *q_index;
	real64 *q_value;
	real64 *col_value;
	real64 *col_dual;
	real64 *row_value;
	real64 *row_dual;
	int highs_status;
	int highs_model_status;
	real64 objective_value;
};

const char *a4sqp_qp_limit_option(int highs_model_status);

struct A4SqpQpSpikeResult {
	int highs_status;
	int highs_model_status;
	double objective_value;
	double col_value[3];
	double col_dual[3];
	double row_value[2];
	double row_dual[2];
};

struct A4SqpQpBuildOptions {
	real64 trust_radius;
	real64 elastic_penalty;
	real64 feas_tol;
	real64 objective_weight;
};

struct A4SqpQpSolveOptions {
	real64 tolerance;
	int output_flag;
	real64 time_limit;
	int iteration_limit;
};

struct A4SqpView;

/* step holds n_var scaled displacements followed by their infinity norm. */
int a4sqp_qp_minimum_feasible_step(const struct A4SqpView *view,
		const struct A4SqpQpSolveOptions *options, real64 *step);

/* solution holds n_rel row multipliers followed by the minimax residual. */
int a4sqp_qp_fit_stationarity(const struct A4SqpView *view, real64 active_tol,
		const struct A4SqpQpSolveOptions *options, real64 *solution);

A4SQP_CORE_EXPORT int a4sqp_qp_highs_spike(struct A4SqpQpSpikeResult *result);

A4SQP_CORE_EXPORT void a4sqp_qp_init(struct A4SqpQp *qp);
A4SQP_CORE_EXPORT void a4sqp_qp_destroy(struct A4SqpQp *qp);
/* Include the two elastic columns per row and the final column offset. */
int a4sqp_qp_dimensions_fit(int32 n, int32 m, int32 jac_nnz);

int a4sqp_qp_build_from_core_view_options(
	struct A4SqpQp *qp,
	const struct A4SqpCoreView *view,
	const struct A4SqpStepHessian *step_hess,
	const struct A4SqpQpBuildOptions *options
);
int a4sqp_qp_build_from_core_view(
	struct A4SqpQp *qp,
	const struct A4SqpCoreView *view,
	const struct A4SqpStepHessian *step_hess,
	real64 trust_radius,
	real64 elastic_penalty,
	real64 feas_tol
);
int a4sqp_qp_build_from_view(
	struct A4SqpQp *qp,
	const struct A4SqpView *view,
	const struct A4SqpStepHessian *step_hess,
	real64 trust_radius,
	real64 elastic_penalty,
	real64 feas_tol
);
A4SQP_CORE_EXPORT int a4sqp_qp_solve_highs(struct A4SqpQp *qp, real64 qp_tol, int output_flag);
A4SQP_CORE_EXPORT int a4sqp_qp_solve_highs_options(
	struct A4SqpQp *qp,
	const struct A4SqpQpSolveOptions *options
);

#endif
