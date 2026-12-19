/*
 * Internal A4SQP structures.
 */

#ifndef ASC_A4SQP_INTERNAL_H
#define ASC_A4SQP_INTERNAL_H

#include "a4sqp_core.h"
#include "a4sqp_hessian.h"
#include "a4sqp_view.h"
#include "asc_a4sqp_params.h"

#include <ascend/system/slv_client.h>
#include <ascend/system/slv_common.h>

struct var_variable;
struct A4SqpSystem;
int32 a4sqp_view_var_col_from_var(const struct A4SqpSystem *sys, const struct var_variable *var);
int32 asc_a4sqp_hessian_pattern(const struct A4SqpSystem *sys, const char *mode, int32 **positions);
void asc_a4sqp_hessian_coordinates(int32 n, int32 nnz, const int32 *positions, int32 *rows, int32 *cols);

struct Element_struct;
struct relation;
struct A4SqpColoring {
	int32 count;
	int32 *start, *neighbor, *color, *local;
	real64 *value;
};

void asc_a4sqp_build_coloring(struct A4SqpColoring *g, int32 n, int32 nnz, const int32 *positions);
void asc_a4sqp_free_coloring(struct A4SqpColoring *g);
/* -1 requests row sweeps, 0 means assembled, 1 indicates an entry error. */
int asc_a4sqp_colored_hessian(struct A4SqpColoring *g, const struct relation *r, struct Element_struct *tape,
	const int32 *columns, int32 len, int safe, double sign, double *product,
	A4SqpHessianEntryFn entry, void *entry_ctx);

struct A4SqpDecomp {
	int32 npre, npost, npost_ineq, nfree, post_blocks;
	int32 expansions, prior_iterations;
	int32 initial_vars, initial_rels; /* Promoted columns and rows follow these prefixes. */
	unsigned char *post_var; /* Indexed by parent solver index. */
	struct rel_relation **post_rels; /* npost equations followed by npost_ineq checks. */
	int32 *column; /* Parent solver index to OPT column, -1 for PRE or POST. */
	/* Private OPT lists borrow the parent solver objects. */
	struct var_variable **vars;
	struct rel_relation **rels;
};

struct A4SqpSystem {
	slv_system_t server;
	slv_parameters_t params;
	struct slv_parameter param_data[A4SQP_PARAM_COUNT];
	slv_status_t status;
	struct A4SqpView view;
	struct A4SqpDecomp decomp;
	real64 *row_derivs;
	int32 *row_vars;
	int32 row_capacity;
	real64 *x;
	int32 x_n;
	int32 hessian_colors, colored_evaluations;
	int32 hessian_nnz; /* Native exact callback structure for this solve. */
	real64 *start_nominals;
	int32 start_nominals_n;
	struct A4SqpCoreBoundStats bound_stats;
	struct A4SqpCoreRelStats rel_stats;
	real64 last_merit_after;
	real64 last_predicted_reduction;
	real64 last_violation_sum;
	real64 last_violation_max;
	real64 last_dual_infeasibility;
	real64 last_complementarity;
	real64 last_kkt_error;
	real64 last_regularization_size;
	real64 last_alpha;
	real64 last_step_norm;
	real64 trust_radius;
	real64 last_trust_ratio;
	int32 worst_violation_rel;
	enum A4SqpCorePhase last_phase;
	int phase_switches;
	int regular_iterations;
	int restoration_iterations;
	int restoration_entries;
	int restoration_exits;
	int restoration_handoffs;
	struct rel_relation *first_value_error;
	struct rel_relation *first_derivative_error;
};

void asc_a4sqp_clear_decomp(struct A4SqpDecomp *d);
enum A4SqpPostResult {
	A4SQP_POST_OK, A4SQP_POST_FAILED, A4SQP_POST_EXPANDED
};
enum A4SqpPostResult asc_a4sqp_postsolve(struct A4SqpSystem *sys);
int asc_a4sqp_decompose(struct A4SqpSystem *sys, int32 neq, int32 nfree);

#endif
