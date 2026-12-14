/*
 * Shared Hessian utilities for A4SQP frontends.
 */

#ifndef ASC_A4SQP_HESSIAN_H
#define ASC_A4SQP_HESSIAN_H

#include "a4sqp_types.h"

/* Internal resolution shared by SQP options and LSQ recovery. */
const char *a4sqp_resolve_hessian(const char *requested, int available);

struct A4SqpDenseHessian {
	int32 n;
	int updates;
	real64 last_reg;
	real64 *dense;
};

typedef int (*A4SqpHessianEntryFn)(void *ctx, int32 row, int32 col, real64 value);
typedef int (*A4SqpRelationHessianEvalFn)(
	void *ctx,
	int32 relation_index,
	void *entry_ctx,
	A4SqpHessianEntryFn entry
);

A4SQP_CORE_EXPORT void a4sqp_dense_hessian_init(struct A4SqpDenseHessian *model);
A4SQP_CORE_EXPORT void a4sqp_dense_hessian_destroy(struct A4SqpDenseHessian *model);
A4SQP_CORE_EXPORT int a4sqp_dense_hessian_reset_identity(
	struct A4SqpDenseHessian *model,
	int32 n,
	real64 diag
);
A4SQP_CORE_EXPORT int a4sqp_dense_hessian_sync_identity(struct A4SqpDenseHessian *model, int32 n);
A4SQP_CORE_EXPORT real64 a4sqp_dense_hessian_regularize_psd(
	struct A4SqpDenseHessian *model,
	real64 min_diag
);
A4SQP_CORE_EXPORT void a4sqp_dense_hessian_mul(
	const struct A4SqpDenseHessian *model,
	const real64 *x,
	real64 *y
);
/* Common update for live and deferred secant pairs. Damping modifies y. */
int a4sqp_dense_hessian_apply_secant(struct A4SqpDenseHessian *model, const real64 *s,
	real64 *y, real64 min_diag, int scale_initial_model);
int a4sqp_dense_hessian_bfgs_update_with_scaling(
	struct A4SqpDenseHessian *model,
	const real64 *new_scaled_x,
	const real64 *new_scaled_grad,
	const real64 *old_scaled_x,
	const real64 *old_scaled_grad,
	real64 min_diag,
	int scale_initial_model
);
A4SQP_CORE_EXPORT int a4sqp_dense_hessian_bfgs_update(
	struct A4SqpDenseHessian *model,
	const real64 *new_scaled_x,
	const real64 *new_scaled_grad,
	const real64 *old_scaled_x,
	const real64 *old_scaled_grad,
	real64 min_diag
);

/* Owned lower triangle in compressed column order. */
struct A4SqpSparseHessian {
	int32 *start, *index;
	real64 *value;
};

void a4sqp_sparse_hessian_destroy(struct A4SqpSparseHessian *h);
/* Zero-based lower coordinates, duplicates allowed. Return 1 for an
 * unshifted positive definite band, 0 for dense handling, -1 on OOM. */
int a4sqp_hessian_try_band(struct A4SqpSparseHessian *h, int32 n, int32 count,
	const int32 *row, const int32 *col, const real64 *value, real64 min_diag);

/* Factor a lower band in place, including the diagonal in width.
 * Rows start with the diagonal. Return zero if a pivot falls below floor. */
int a4sqp_hessian_factor_band(real64 *band, int32 n, int32 width, real64 floor);

/* Test H + shift * I without modifying H. A pivot equal to the floor passes. */
int a4sqp_hessian_dense_try_cholesky(const real64 *hess, int32 n, real64 shift, real64 pivot_floor);
A4SQP_CORE_EXPORT real64 a4sqp_hessian_dense_regularize_psd(real64 *hess, int32 n, real64 min_diag);
A4SQP_CORE_EXPORT void a4sqp_hessian_dense_mul(const real64 *hess, int32 n, const real64 *x, real64 *y);
/* Returns -1 for a negative dimension or a count outside the index range. */
A4SQP_CORE_EXPORT int32 a4sqp_hessian_lower_triangle_nnz(int32 n);
A4SQP_CORE_EXPORT int a4sqp_hessian_lower_triangle_structure(
	int32 n,
	int32 *irow,
	int32 *jcol
);
/* Column-major position in the lower triangle, for 0 <= col <= row < n
 * and a dimension accepted by a4sqp_hessian_lower_triangle_nnz. */
static inline int32 a4sqp_hessian_position(int32 n, int32 row, int32 col){
	return (int32)((int64_t)col * (2*(int64_t)n - col + 1) / 2 + (row-col));
}

/* positions are strictly increasing packed indices, or NULL for dense. */
A4SQP_CORE_EXPORT int a4sqp_hessian_build_lower_from_relations(
	int32 n, int32 m, real64 obj_factor, const real64 *lambda,
	A4SqpRelationHessianEvalFn eval_relation_hessian, void *ctx,
	int32 nnz, const int32 *positions, real64 *values
);
A4SQP_CORE_EXPORT int a4sqp_hessian_build_dense_lower_from_relations(
	int32 n,
	int32 m,
	real64 obj_factor,
	const real64 *lambda,
	A4SqpRelationHessianEvalFn eval_relation_hessian,
	void *ctx,
	real64 *values
);

#endif
