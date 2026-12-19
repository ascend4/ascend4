/*
 * Shared SQP core utilities for A4SQP frontends.
 */

#define ASC_BUILDING_INTERFACE

#include "a4sqp_core.h"

#include "a4sqp_view.h"

#include <float.h>
#include <math.h>
#include <string.h>

real64 a4sqp_core_violation(
	const struct A4SqpCoreView *view,
	real64 *max_violation,
	int32 *worst_rel
){
	int32 i;
	real64 violation = 0.0;
	real64 vmax = 0.0;
	int32 worst = -1;
	if(view == NULL){
		if(max_violation != NULL){
			*max_violation = 0.0;
		}
		if(worst_rel != NULL){
			*worst_rel = -1;
		}
		return 0.0;
	}
	for(i = 0; i < view->n_rel; ++i){
		real64 row_violation = 0.0;
		if(!a4sqp_core_is_lower_inf(view->scaled_rel_lower[i])
			&& view->scaled_rel_residual[i] < view->scaled_rel_lower[i]
		){
			row_violation += view->scaled_rel_lower[i] - view->scaled_rel_residual[i];
		}
		if(!a4sqp_core_is_upper_inf(view->scaled_rel_upper[i])
			&& view->scaled_rel_residual[i] > view->scaled_rel_upper[i]
		){
			row_violation += view->scaled_rel_residual[i] - view->scaled_rel_upper[i];
		}
		violation += row_violation;
		if(row_violation > vmax){
			vmax = row_violation;
			worst = i;
		}
	}
	if(max_violation != NULL){
		*max_violation = vmax;
	}
	if(worst_rel != NULL){
		*worst_rel = worst;
	}
	return violation;
}

real64 a4sqp_core_view_violation(
	const struct A4SqpView *view,
	real64 *max_violation,
	int32 *worst_rel
){
	struct A4SqpCoreView core;
	a4sqp_view_get_core(view,&core);
	return a4sqp_core_violation(&core,max_violation,worst_rel);
}

real64 a4sqp_core_merit(
	const struct A4SqpCoreView *view,
	real64 penalty
){
	real64 violation = a4sqp_core_violation(view,NULL,NULL);
	if(view == NULL){
		return 0.0;
	}
	return (view->has_objective ? view->obj_value : 0.0) + penalty * violation;
}

real64 a4sqp_core_view_merit(
	const struct A4SqpView *view,
	int has_objective,
	real64 penalty
){
	struct A4SqpCoreView core;
	a4sqp_view_get_core(view,&core);
	core.has_objective = has_objective;
	return a4sqp_core_merit(&core,penalty);
}

/* Modified Gram-Schmidt can fill a sparse vector. Store just its nonzero
 * coordinates while that saves space, otherwise keep the dense vector. */
struct A4SqpNormal {
	int32 count;
	int32 *index;
	real64 *value;
};

static int a4sqp_core_save_normal(struct A4SqpNormal *row, const real64 *normal,
		int32 n){
	int32 nz = 0;
	for(int32 j = 0; j < n; ++j)nz += normal[j] != 0.0;
	int sparse = (size_t)nz * (sizeof(real64) + sizeof(int32)) < (size_t)n * sizeof(real64);
	const int32 count = sparse ? nz : n;
	row->value = A4SQP_NEW_ARRAY(real64,count);
	row->index = sparse ? A4SQP_NEW_ARRAY(int32,count) : NULL;
	if(!row->value || (sparse && !row->index))goto fail;
	int32 k = 0;
	for(int32 j = 0; j < n; ++j){
		if(sparse && normal[j] == 0.0)continue;
		if(k >= count)goto fail;
		if(sparse)row->index[k] = j;
		row->value[k++] = normal[j];
	}
	/* Project only a complete row, with every stored coordinate initialized. */
	if(k != count)goto fail;
	row->count = k;
	return 0;
fail:
	A4SQP_FREE(row->value);
	A4SQP_FREE(row->index);
	return 1;
}

static real64 a4sqp_core_project_normal(const struct A4SqpNormal *row, real64 *x, int32 n){
	real64 dot = 0.0;
	if(row->index){
		for(int32 k = 0; k < row->count; ++k)dot += row->value[k] * x[row->index[k]];
		if(dot != 0.0){
			for(int32 k = 0; k < row->count; ++k)x[row->index[k]] -= dot * row->value[k];
		}
	}else{
		for(int32 k = 0; k < n; ++k)dot += row->value[k] * x[k];
		if(dot != 0.0){
			for(int32 k = 0; k < n; ++k)x[k] -= dot * row->value[k];
		}
	}
	return dot;
}

static void a4sqp_core_free_basis(struct A4SqpNormal *basis, int32 rank){
	for(int32 i = 0; i < rank; ++i){
		A4SQP_FREE(basis[i].index);
		A4SQP_FREE(basis[i].value);
	}
	A4SQP_FREE(basis);
}

static int a4sqp_core_at_bound(const struct A4SqpCoreView *view, int32 i, real64 tol){
	real64 value = view->scaled_var_value[i];
	real64 lower = view->scaled_var_lower[i], upper = view->scaled_var_upper[i];
	return (!a4sqp_core_is_lower_inf(lower) && value <= lower + tol)
		|| (!a4sqp_core_is_upper_inf(upper) && value >= upper - tol);
}

static int a4sqp_core_project_row(const struct A4SqpCoreView *view, int32 row, real64 tol){
	return (view->rel_kind && view->rel_kind[row] == A4SQP_REL_KIND_EQUALITY)
		|| (!a4sqp_core_is_lower_inf(view->scaled_rel_lower[row])
			&& view->scaled_rel_residual[row] <= view->scaled_rel_lower[row] + tol)
		|| (!a4sqp_core_is_upper_inf(view->scaled_rel_upper[row])
			&& view->scaled_rel_residual[row] >= view->scaled_rel_upper[row] - tol);
}

real64 a4sqp_core_projected_gradient_inf_for_view(
	const struct A4SqpCoreView *view,
	real64 active_tol
){
	if(!view || !view->has_objective || !view->scaled_obj_gradient || view->n_var <= 0)return 0.0;
	int32 n = view->n_var;
	int32 active = 0;
	for(int32 row = 0; row < view->n_rel; ++row){
		if(a4sqp_core_project_row(view,row,active_tol))++active;
	}
	/* The bound normals are coordinate vectors. Projecting them out is
	 * exactly equivalent to zeroing these components of every vector. */
	real64 result = 0.0;
	if(!active){
		for(int32 i = 0; i < n; ++i){
			if(!a4sqp_core_at_bound(view,i,active_tol))
				result = fmax(result,fabs(view->scaled_obj_gradient[i]));
		}
		return result;
	}

	int32 rank = 0, free_vars = 0;
	struct A4SqpNormal *basis = A4SQP_NEW_ARRAY(struct A4SqpNormal,active < n ? active : n);
	real64 *normal = A4SQP_NEW_ARRAY(real64,n);
	real64 *proj = A4SQP_NEW_ARRAY(real64,n);
	/* An unavailable projection must never report zero stationarity. */
	result = HUGE_VAL;
	if(!basis || !normal || !proj)goto cleanup;
	for(int32 i = 0; i < n; ++i){
		int fixed = a4sqp_core_at_bound(view,i,active_tol);
		proj[i] = fixed ? 0.0 : view->scaled_obj_gradient[i];
		if(!fixed)++free_vars;
	}
	for(int32 row = 0; row < view->n_rel && rank < free_vars; ++row){
		if(!a4sqp_core_project_row(view,row,active_tol))continue;
		memset(normal,0,sizeof(real64) * (size_t)n);
		for(int32 k = view->jac_row_start[row]; k < view->jac_row_start[row + 1]; ++k){
			int32 col = view->jac_col_index ? view->jac_col_index[k] : -1;
			if(col >= 0 && col < n && !a4sqp_core_at_bound(view,col,active_tol)){
				normal[col] = view->scaled_jac_value[k];
			}
		}
		for(int32 i = 0; i < rank; ++i)a4sqp_core_project_normal(&basis[i],normal,n);
		real64 norm2 = 0.0;
		for(int32 j = 0; j < n; ++j)norm2 += normal[j] * normal[j];
		if(norm2 > 1e-12){
			real64 scale = 1.0 / sqrt(norm2);
			for(int32 j = 0; j < n; ++j)normal[j] *= scale;
			if(a4sqp_core_save_normal(&basis[rank],normal,n))goto cleanup;
			a4sqp_core_project_normal(&basis[rank],proj,n);
			++rank;
		}
	}
	result = 0.0;
	for(int32 i = 0; i < n; ++i)result = fmax(result,fabs(proj[i]));
cleanup:
	a4sqp_core_free_basis(basis,rank);
	A4SQP_FREE(normal);
	A4SQP_FREE(proj);
	return result;
}

real64 a4sqp_core_projected_gradient_inf(
	const struct A4SqpView *view,
	int has_objective,
	real64 active_tol
){
	struct A4SqpCoreView core;
	a4sqp_view_get_core(view,&core);
	core.has_objective = has_objective;
	return a4sqp_core_projected_gradient_inf_for_view(&core,active_tol);
}

static real64 a4sqp_core_bound_stationarity_residual(
	real64 grad,
	real64 value,
	real64 lower,
	real64 upper,
	real64 active_tol,
	real64 *complementarity_inf
){
	int at_lower = !a4sqp_core_is_lower_inf(lower) && value <= lower + active_tol;
	int at_upper = !a4sqp_core_is_upper_inf(upper) && value >= upper - active_tol;
	/* The one-sided stationarity test absorbs the sign-compatible part
	 * of the Lagrangian gradient into a bound multiplier. Even a tiny
	 * gap matters when that multiplier is large. */
	if(!isfinite(grad))return HUGE_VAL;
	if((at_lower && grad > 0.0) || (at_upper && grad < 0.0)){
		if(complementarity_inf){
			real64 gap = grad > 0.0 ? value - lower : upper - value;
			*complementarity_inf = fmax(*complementarity_inf,fabs(grad * gap));
		}
		return 0.0;
	}
	return fabs(grad);
}

static real64 a4sqp_core_kkt_dual_inf_for_sign(
	const struct A4SqpCoreView *view,
	const real64 *row_dual,
	real64 active_tol,
	real64 row_sign,
	real64 *bound_comp
){
	real64 *lag_grad = NULL;
	real64 dual_inf = 0.0;
	int32 i;
	*bound_comp = 0.0;
	if(view == NULL || view->n_var <= 0){
		return 0.0;
	}
	lag_grad = A4SQP_NEW_ARRAY_CLEAR(real64,view->n_var);
	if(lag_grad == NULL){
		return HUGE_VAL;
	}
	if(a4sqp_core_lagrangian_gradient_for_view(view,row_dual,row_sign,lag_grad)){
		A4SQP_FREE(lag_grad);
		return HUGE_VAL;
	}
	for(i = 0; i < view->n_var; ++i){
		real64 residual = a4sqp_core_bound_stationarity_residual(
			lag_grad[i],
			view->scaled_var_value[i],
			view->scaled_var_lower[i],
			view->scaled_var_upper[i],
			active_tol,bound_comp
		);
		if(residual > dual_inf){
			dual_inf = residual;
		}
	}
	A4SQP_FREE(lag_grad);
	return dual_inf;
}

int a4sqp_core_lagrangian_gradient_for_view(
	const struct A4SqpCoreView *view,
	const real64 *row_dual,
	real64 row_sign,
	real64 *lag_grad
){
	int32 i;
	int32 row;
	if(view == NULL || lag_grad == NULL || view->n_var < 0){
		return 1;
	}
	if(!isfinite(row_sign) || row_sign == 0.0){
		row_sign = 1.0;
	}
	for(i = 0; i < view->n_var; ++i){
		lag_grad[i] = (view->has_objective && view->scaled_obj_gradient != NULL)
			? view->scaled_obj_gradient[i]
			: 0.0;
	}
	if(row_dual == NULL || view->jac_row_start == NULL || view->jac_col_index == NULL || view->scaled_jac_value == NULL){
		return 0;
	}
	for(row = 0; row < view->n_rel; ++row){
		int32 k;
		real64 lambda = row_sign * row_dual[row];
		if(!isfinite(lambda) || fabs(lambda) <= 0.0){
			continue;
		}
		for(k = view->jac_row_start[row]; k < view->jac_row_start[row + 1]; ++k){
			int32 col = view->jac_col_index[k];
			if(col >= 0 && col < view->n_var){
				lag_grad[col] += lambda * view->scaled_jac_value[k];
			}
		}
	}
	return 0;
}

int a4sqp_core_lagrangian_gradient(
	const struct A4SqpView *view,
	int has_objective,
	const real64 *row_dual,
	real64 row_sign,
	real64 *lag_grad
){
	struct A4SqpCoreView core;
	if(view == NULL){
		return 1;
	}
	a4sqp_view_get_core(view,&core);
	core.has_objective = has_objective;
	return a4sqp_core_lagrangian_gradient_for_view(&core,row_dual,row_sign,lag_grad);
}

real64 a4sqp_core_row_complementarity_inf(
	const struct A4SqpCoreView *view,
	const real64 *row_dual,
	real64 gap_tol
){
	real64 comp_inf = 0.0;
	int32 row;
	if(view == NULL || row_dual == NULL){
		return 0.0;
	}
	for(row = 0; row < view->n_rel; ++row){
		real64 lambda = fabs(row_dual[row]);
		real64 gap = HUGE_VAL;
		real64 comp;
		if(view->rel_kind != NULL && view->rel_kind[row] == A4SQP_REL_KIND_EQUALITY){
			continue;
		}
		if(!a4sqp_core_is_lower_inf(view->scaled_rel_lower[row])){
			real64 lower_gap = fabs(view->scaled_rel_residual[row] - view->scaled_rel_lower[row]);
			if(lower_gap < gap){
				gap = lower_gap;
			}
		}
		if(!a4sqp_core_is_upper_inf(view->scaled_rel_upper[row])){
			real64 upper_gap = fabs(view->scaled_rel_upper[row] - view->scaled_rel_residual[row]);
			if(upper_gap < gap){
				gap = upper_gap;
			}
		}
		if(gap == HUGE_VAL || gap <= gap_tol || !isfinite(lambda)){
			continue;
		}
		comp = lambda * gap;
		if(comp > comp_inf){
			comp_inf = comp;
		}
	}
	return comp_inf;
}

real64 a4sqp_core_kkt_error_for_view(
	const struct A4SqpCoreView *view,
	const real64 *row_dual,
	real64 active_tol,
	struct A4SqpKktResidual *residual
){
	struct A4SqpKktResidual local;
	real64 bound_comp;
	if(residual == NULL){
		residual = &local;
	}
	memset(residual,0,sizeof(*residual));
	if(view == NULL){
		return 0.0;
	}
	residual->primal_inf = 0.0;
	a4sqp_core_violation(view,&residual->primal_inf,NULL);
	residual->lambda_sign = 1;
	residual->dual_inf = a4sqp_core_kkt_dual_inf_for_sign(view,row_dual,active_tol,1.0,&bound_comp);
	if(row_dual){
		real64 neg_comp;
		real64 dual_neg = a4sqp_core_kkt_dual_inf_for_sign(view,row_dual,active_tol,-1.0,&neg_comp);
		if(dual_neg < residual->dual_inf){
			residual->dual_inf = dual_neg;
			residual->lambda_sign = -1;
			bound_comp = neg_comp;
		}
	}
	residual->complementarity_inf = fmax(bound_comp,a4sqp_core_row_complementarity_inf(view,row_dual,0.0));
	residual->kkt_error = residual->primal_inf;
	if(residual->dual_inf > residual->kkt_error){
		residual->kkt_error = residual->dual_inf;
	}
	if(residual->complementarity_inf > residual->kkt_error){
		residual->kkt_error = residual->complementarity_inf;
	}
	return residual->kkt_error;
}

real64 a4sqp_core_kkt_error(
	const struct A4SqpView *view,
	int has_objective,
	const real64 *row_dual,
	real64 active_tol,
	struct A4SqpKktResidual *residual
){
	struct A4SqpCoreView core;
	a4sqp_view_get_core(view,&core);
	core.has_objective = has_objective;
	return a4sqp_core_kkt_error_for_view(&core,row_dual,active_tol,residual);
}

void a4sqp_core_multiplier_estimate_init(
	struct A4SqpCoreMultiplierEstimate *estimate
){
	if(estimate == NULL){
		return;
	}
	memset(estimate,0,sizeof(*estimate));
}

void a4sqp_core_multiplier_estimate_destroy(
	struct A4SqpCoreMultiplierEstimate *estimate
){
	if(estimate == NULL){
		return;
	}
	A4SQP_FREE(estimate->lambda);
	estimate->lambda = NULL;
	estimate->n = 0;
	estimate->ready = 0;
	estimate->good_count = 0;
	estimate->required_count = 0;
	estimate->elastic_max = 0.0;
}

int a4sqp_core_multiplier_estimate_sync(
	struct A4SqpCoreMultiplierEstimate *estimate,
	int32 n
){
	if(estimate == NULL || n < 0){
		return 1;
	}
	if(estimate->n == n && (n == 0 || estimate->lambda != NULL)){
		return 0;
	}
	a4sqp_core_multiplier_estimate_destroy(estimate);
	if(n > 0){
		estimate->lambda = A4SQP_NEW_ARRAY_CLEAR(real64,n);
		if(estimate->lambda == NULL){
			return 1;
		}
	}
	estimate->n = n;
	return 0;
}

void a4sqp_core_multiplier_estimate_reset(
	struct A4SqpCoreMultiplierEstimate *estimate
){
	if(estimate == NULL){
		return;
	}
	if(estimate->lambda != NULL && estimate->n > 0){
		memset(estimate->lambda,0,sizeof(real64) * (size_t)estimate->n);
	}
	estimate->ready = 0;
	estimate->good_count = 0;
	estimate->required_count = 0;
	estimate->elastic_max = 0.0;
}

int a4sqp_core_multiplier_estimate_update(
	struct A4SqpCoreMultiplierEstimate *estimate,
	const struct A4SqpCoreView *view,
	const struct A4SqpQp *qp,
	const struct A4SqpCoreMultiplierOptions *options
){
	int32 row;
	int32 good_count = 0;
	int32 required_count = 0;
	real64 elastic_max = 0.0;
	real64 feas_tol;
	real64 active_tol;
	real64 near_tol;
	real64 elastic_penalty;
	const real64 *row_dual_scale = NULL;
	if(
		estimate == NULL
		|| view == NULL
		|| qp == NULL
		|| view->n_rel <= 0
		|| qp->row_dual == NULL
		|| qp->col_value == NULL
		|| qp->num_row != view->n_rel
	){
		return 1;
	}
	if(a4sqp_core_multiplier_estimate_sync(estimate,view->n_rel)){
		return 1;
	}
	feas_tol = options != NULL ? options->feas_tol : 1e-6;
	if(!isfinite(feas_tol) || feas_tol <= 0.0){
		feas_tol = 1e-6;
	}
	elastic_penalty = options != NULL ? options->elastic_penalty : A4SQP_QP_DEFAULT_ELASTIC_PENALTY;
	if(!isfinite(elastic_penalty) || elastic_penalty <= 0.0){
		elastic_penalty = A4SQP_QP_DEFAULT_ELASTIC_PENALTY;
	}
	row_dual_scale = options != NULL ? options->row_dual_scale : NULL;
	active_tol = fmax(10.0 * feas_tol,1e-8);
	near_tol = fmax(100.0 * feas_tol,10.0 * active_tol);
	for(row = 0; row < view->n_rel; ++row){
		enum A4SqpRowActivity activity;
		int32 lower_col = view->n_var + 2 * row;
		int32 upper_col = lower_col + 1;
		real64 lower_elastic = 0.0;
		real64 upper_elastic = 0.0;
		real64 elastic = 0.0;
		real64 raw_scaled = 0.0;
		real64 sample = 0.0;
		real64 scale = row_dual_scale != NULL ? row_dual_scale[row] : 1.0;
		real64 previous = estimate->lambda != NULL ? estimate->lambda[row] : 0.0;
		real64 next = 0.0;
		int good = 1;
		int required = 0;
		activity = a4sqp_core_row_activity_for_view(view,row,active_tol,near_tol);
		required = activity != A4SQP_ROW_INACTIVE;
		if(required){
			++required_count;
		}
		if(lower_col >= 0 && lower_col < qp->num_col){
			lower_elastic = fabs(qp->col_value[lower_col]);
		}
		if(upper_col >= 0 && upper_col < qp->num_col){
			upper_elastic = fabs(qp->col_value[upper_col]);
		}
		elastic = lower_elastic > upper_elastic ? lower_elastic : upper_elastic;
		if(elastic > elastic_max){
			elastic_max = elastic;
		}
		raw_scaled = qp->row_dual[row];
		if(!isfinite(raw_scaled)){
			raw_scaled = 0.0;
			good = 0;
		}
		if(!isfinite(scale)){
			scale = 1.0;
			good = 0;
		}
		sample = raw_scaled * scale;
		if(!isfinite(sample)){
			sample = 0.0;
			good = 0;
		}
		if(elastic > 10.0 * feas_tol){
			good = 0;
		}
		if(fabs(raw_scaled) >= 0.95 * elastic_penalty){
			good = 0;
		}
		switch(activity){
		case A4SQP_ROW_EQUALITY:
			next = good ? sample : (estimate->ready ? 0.90 * previous : 0.0);
			if(good && estimate->ready){
				next = 0.75 * previous + 0.25 * sample;
			}
			break;
		case A4SQP_ROW_ACTIVE:
			next = good ? sample : (estimate->ready ? 0.80 * previous : 0.0);
			if(good && estimate->ready){
				next = 0.65 * previous + 0.35 * sample;
			}
			break;
		case A4SQP_ROW_NEAR_ACTIVE:
			next = good ? sample : (estimate->ready ? 0.85 * previous : 0.0);
			if(good && estimate->ready){
				next = 0.85 * previous + 0.15 * sample;
			}
			break;
		case A4SQP_ROW_INACTIVE:
		default:
			if(good && fabs(sample) <= near_tol){
				next = estimate->ready ? 0.20 * previous + 0.10 * sample : sample;
			}else{
				next = estimate->ready ? 0.20 * previous : 0.0;
			}
			break;
		}
		if(required){
			if(good){
				++good_count;
			}
		}else if(fabs(next) <= near_tol){
			++good_count;
		}
		if(!isfinite(next) || fabs(next) <= 1e-16){
			next = 0.0;
		}
		estimate->lambda[row] = next;
	}
	estimate->elastic_max = elastic_max;
	estimate->ready = 1;
	estimate->good_count = good_count;
	estimate->required_count = required_count;
	return 0;
}

int a4sqp_core_multiplier_estimate_update_view(
	struct A4SqpCoreMultiplierEstimate *estimate,
	const struct A4SqpView *view,
	const struct A4SqpQp *qp,
	const struct A4SqpCoreMultiplierOptions *options
){
	struct A4SqpCoreView core;
	if(view == NULL){
		return 1;
	}
	a4sqp_view_get_core(view,&core);
	return a4sqp_core_multiplier_estimate_update(estimate,&core,qp,options);
}

int a4sqp_core_solve_dense_system(real64 *a, real64 *b, int32 n, enum A4SqpDenseSolveMode mode){
	/* Preserve the normal-equation solver's smaller pivot cutoff and full
	 * elimination. SQP skips zero multipliers and rejects non-finite solutions. */
	const int sqp = mode == A4SQP_DENSE_SQP;
	const real64 pivot_tol = sqp ? 1e-18 : 1e-20;
	int32 i;
	int32 j;
	int32 k;
	if(a == NULL || b == NULL || n < 0){
		return 1;
	}
	for(k = 0; k < n; ++k){
		int32 pivot = k;
		real64 pivot_abs = fabs(a[(size_t)k * (size_t)n + (size_t)k]);
		for(i = k + 1; i < n; ++i){
			real64 candidate = fabs(a[(size_t)i * (size_t)n + (size_t)k]);
			if(candidate > pivot_abs){
				pivot = i;
				pivot_abs = candidate;
			}
		}
		if(pivot_abs <= pivot_tol || !isfinite(pivot_abs)){
			return 1;
		}
		if(pivot != k){
			for(j = k; j < n; ++j){
				real64 tmp = a[(size_t)k * (size_t)n + (size_t)j];
				a[(size_t)k * (size_t)n + (size_t)j] = a[(size_t)pivot * (size_t)n + (size_t)j];
				a[(size_t)pivot * (size_t)n + (size_t)j] = tmp;
			}
			{
				real64 tmp = b[k];
				b[k] = b[pivot];
				b[pivot] = tmp;
			}
		}
		for(i = k + 1; i < n; ++i){
			real64 factor = a[(size_t)i * (size_t)n + (size_t)k] / a[(size_t)k * (size_t)n + (size_t)k];
			if(sqp && factor == 0.0){
				continue;
			}
			a[(size_t)i * (size_t)n + (size_t)k] = 0.0;
			for(j = k + 1; j < n; ++j){
				a[(size_t)i * (size_t)n + (size_t)j] -= factor * a[(size_t)k * (size_t)n + (size_t)j];
			}
			b[i] -= factor * b[k];
		}
	}
	for(i = n - 1; i >= 0; --i){
		real64 sum = b[i];
		for(j = i + 1; j < n; ++j){
			sum -= a[(size_t)i * (size_t)n + (size_t)j] * b[j];
		}
		b[i] = sum / a[(size_t)i * (size_t)n + (size_t)i];
		if(sqp && !isfinite(b[i])){
			return 1;
		}
	}
	return 0;
}

/* Positions of the active Jacobian entries, grouped by variable. Keep
 * the original order within each column, including any repeated entries. */
struct A4SqpActiveEntry {
	int32 row;  /* Index into active[]. */
	int32 pos;  /* Index into scaled_jac_value[]. */
};

struct A4SqpActiveColumns {
	int32 *start;
	struct A4SqpActiveEntry *entry;
	int32 nnz;
};

static int a4sqp_core_active_columns(
	struct A4SqpActiveColumns *cols, const struct A4SqpCoreView *view,
	const int32 *active, int32 nactive
){
	int32 *start = A4SQP_NEW_ARRAY_CLEAR(int32,(size_t)view->n_var + 1);
	if(!start)return 1;
	cols->start = start;
	for(int32 i = 0; i < nactive; ++i){
		int32 row = active[i];
		for(int32 k = view->jac_row_start[row]; k < view->jac_row_start[row+1]; ++k){
			int32 col = view->jac_col_index[k];
			if(col >= 0 && col < view->n_var && isfinite(view->scaled_jac_value[k]))++start[col];
		}
	}
	/* Cumulative ends become starts as the columns are filled backwards. */
	for(int32 j = 0; j < view->n_var; ++j)start[j+1] += start[j];
	cols->nnz = start[view->n_var];
	if(!cols->nnz)return 0;
	cols->entry = A4SQP_NEW_ARRAY(struct A4SqpActiveEntry,cols->nnz);
	if(!cols->entry)return 1;
	for(int32 i = nactive; i-- > 0;){
		int32 row = active[i];
		for(int32 k = view->jac_row_start[row+1]; k-- > view->jac_row_start[row];){
			int32 col = view->jac_col_index[k];
			if(col < 0 || col >= view->n_var || !isfinite(view->scaled_jac_value[k]))continue;
			int32 end = start[col];
			if(end <= 0 || end > cols->nnz)return 1;
			start[col] = end - 1;
			cols->entry[end-1] = (struct A4SqpActiveEntry){i,k};
		}
	}
	return 0;
}

/* Factor the selected columns of the active Jacobian A = QR, then solve
 * A^T lambda = -g with the minimum-norm lambda = Q y, R^T y = -g.
 * Store the nonzeros of Q in row order. The jth column of R is needed
 * only for the jth forward substitution, so we need one work vector. */
static int a4sqp_core_multiplier_estimate_solve_column_qr(
	struct A4SqpCoreMultiplierEstimate *estimate,
	const struct A4SqpCoreView *view,
	const int32 *active,
	int32 active_count,
	const int *selected_var,
	const struct A4SqpActiveColumns *cols
){
	int32 count = 0;
	int status = 1;
	for(int32 i = 0; i < view->n_var; ++i)count += selected_var[i] != 0;
	if(!count || count > active_count)return 1;

	int32 j = 0;
	struct A4SqpNormal *q = A4SQP_NEW_ARRAY(struct A4SqpNormal,count);
	real64 *work = A4SQP_NEW_ARRAY(real64,active_count);
	real64 *r = A4SQP_NEW_ARRAY(real64,count);
	real64 *y = A4SQP_NEW_ARRAY(real64,count);
	if(!q || !work || !r || !y)goto cleanup;
	for(int32 col = 0; col < view->n_var; ++col){
		if(!selected_var[col])continue;
		memset(work,0,(size_t)active_count * sizeof(*work));
		/* As in the original row lookup, use the first finite entry. */
		int32 begin = cols->start[col], end = cols->start[col+1];
		if(begin < 0 || end < begin || end > cols->nnz)goto cleanup;
		for(int32 t = end; t-- > begin;){
			const struct A4SqpActiveEntry *entry = &cols->entry[t];
			work[entry->row] = view->scaled_jac_value[entry->pos];
		}
		/* Modified Gram-Schmidt with one reorthogonalisation pass. */
		for(int pass = 0; pass < 2; ++pass){
			for(int32 k = 0; k < j; ++k){
				real64 dot = a4sqp_core_project_normal(&q[k],work,active_count);
				r[k] = pass ? r[k] + dot : dot;
			}
		}
		real64 norm = 0.0;
		for(int32 i = 0; i < active_count; ++i)norm += work[i] * work[i];
		norm = sqrt(norm);
		if(!isfinite(norm) || norm <= 1e-14)goto cleanup;
		real64 sum = -view->scaled_obj_gradient[col];
		for(int32 k = 0; k < j; ++k)sum -= r[k] * y[k];
		y[j] = sum / norm;
		if(!isfinite(y[j]))goto cleanup;

		for(int32 i = 0; i < active_count; ++i)work[i] /= norm;
		if(a4sqp_core_save_normal(&q[j],work,active_count))goto cleanup;
		++j;
	}
	memset(estimate->lambda,0,(size_t)estimate->n * sizeof(*estimate->lambda));
	for(int32 k = 0; k < count; ++k){
		const struct A4SqpNormal *v = &q[k];
		for(int32 t = 0; t < v->count; ++t){
			int32 index = v->index ? v->index[t] : t;
			if(index < 0 || index >= active_count)goto cleanup;
			int32 row = active[index];
			estimate->lambda[row] += v->value[t] * y[k];
		}
	}
	status = 0;
cleanup:
	a4sqp_core_free_basis(q,j);
	A4SQP_FREE(work);
	A4SQP_FREE(r);
	A4SQP_FREE(y);
	return status;
}

/* Regularised least squares when there are too many selected variables
 * for an exact fit or QR encounters a dependent column. Only rows that
 * share a selected variable can contribute to the normal matrix. */
static int a4sqp_core_multiplier_normal(
	struct A4SqpCoreMultiplierEstimate *estimate, const struct A4SqpCoreView *view,
	const int32 *active, int32 count, const int *selected,
	const struct A4SqpActiveColumns *cols, real64 *normal, real64 *rhs
){
	memset(normal,0,(size_t)count * count * sizeof(*normal));
	for(int32 i = 0; i < count; ++i){
		int32 row = active[i];
		real64 *a = normal + (size_t)i * count;
		rhs[i] = 0.0;
		for(int32 k = view->jac_row_start[row]; k < view->jac_row_start[row+1]; ++k){
			int32 col = view->jac_col_index[k];
			real64 value = view->scaled_jac_value[k];
			if(col < 0 || col >= view->n_var || !selected[col] || !isfinite(value))continue;
			rhs[i] -= value * view->scaled_obj_gradient[col];
			int32 begin = cols->start[col], end = cols->start[col+1];
			if(begin < 0 || end < begin || end > cols->nnz)return 1;
			for(int32 t = begin; t < end; ++t){
				const struct A4SqpActiveEntry *entry = &cols->entry[t];
				a[entry->row] += value * view->scaled_jac_value[entry->pos];
			}
		}
		a[i] += 1e-14;
	}
	if(a4sqp_core_solve_dense_system(normal,rhs,count,A4SQP_DENSE_SQP))return 1;
	memset(estimate->lambda,0,(size_t)estimate->n * sizeof(*estimate->lambda));
	for(int32 i = 0; i < count; ++i)estimate->lambda[active[i]] = rhs[i];
	return 0;
}

int a4sqp_core_multiplier_estimate_recover_stationarity(
	struct A4SqpCoreMultiplierEstimate *estimate,
	const struct A4SqpCoreView *view,
	real64 active_tol
){
	int32 row;
	int32 i;
	int status = 1;
	struct A4SqpActiveColumns cols = {0};
	int32 active_count = 0;
	int32 *active = NULL;
	int *selected_var = NULL;
	real64 *normal = NULL;
	real64 *rhs = NULL;
	real64 *lag_grad = NULL;
	real64 near_tol;
	if(
		estimate == NULL
		|| view == NULL
		|| view->n_rel <= 0
		|| view->n_var <= 0
		|| view->scaled_obj_gradient == NULL
		|| view->jac_row_start == NULL
		|| view->jac_col_index == NULL
		|| view->scaled_jac_value == NULL
	){
		return 1;
	}
	if(!isfinite(active_tol) || active_tol <= 0.0){
		active_tol = 1e-7;
	}
	near_tol = fmax(10.0 * active_tol,1e-8);
	if(a4sqp_core_multiplier_estimate_sync(estimate,view->n_rel)){
		return 1;
	}
	estimate->ready = 0;
	memset(estimate->lambda,0,(size_t)estimate->n * sizeof(*estimate->lambda));
	active = A4SQP_NEW_ARRAY_OR_NULL(int32,view->n_rel);
	selected_var = A4SQP_NEW_ARRAY_OR_NULL(int,view->n_var);
	lag_grad = A4SQP_NEW_ARRAY_OR_NULL(real64,view->n_var);
	if(!active || !selected_var || !lag_grad)goto cleanup;
	for(i = 0; i < view->n_var; ++i){
		real64 value = view->scaled_var_value != NULL ? view->scaled_var_value[i] : 0.0;
		real64 lower = view->scaled_var_lower != NULL ? view->scaled_var_lower[i] : A4SQP_NO_LOWER_BOUND;
		real64 upper = view->scaled_var_upper != NULL ? view->scaled_var_upper[i] : A4SQP_NO_UPPER_BOUND;
		int at_lower = !a4sqp_core_is_lower_inf(lower) && value <= lower + active_tol;
		int at_upper = !a4sqp_core_is_upper_inf(upper) && value >= upper - active_tol;
		selected_var[i] = !(at_lower || at_upper);
	}
	for(row = 0; row < view->n_rel; ++row){
		enum A4SqpRowActivity activity;
		/* Monotone row offsets bound the total active count by jac_nnz. */
		if(view->jac_row_start[row] < 0 || view->jac_row_start[row] > view->jac_row_start[row+1]
			|| view->jac_row_start[row+1] > view->jac_nnz)goto cleanup;
		activity = a4sqp_core_row_activity_for_view(view,row,active_tol,near_tol);
		if(activity == A4SQP_ROW_EQUALITY || activity == A4SQP_ROW_ACTIVE){
			active[active_count++] = row;
		}
	}
	if(active_count && a4sqp_core_active_columns(&cols,view,active,active_count))goto cleanup;
	/* An empty active Jacobian already has the minimum-norm fit, lambda = 0. */
	int refit = cols.entry != NULL;
	/* Each further fit admits at least one previously excluded column. */
	while(refit){
		refit = 0;
		if(a4sqp_core_multiplier_estimate_solve_column_qr(estimate,view,active,active_count,selected_var,&cols)){
			if(!normal){
				if(!a4sqp_dense_square_fits(active_count))goto cleanup;
				normal = A4SQP_NEW_ARRAY(real64,(size_t)active_count * active_count);
				rhs = A4SQP_NEW_ARRAY(real64,active_count);
				if(!normal || !rhs)goto cleanup;
			}
			if(a4sqp_core_multiplier_normal(estimate,view,active,active_count,selected_var,&cols,normal,rhs)){
				goto cleanup;
			}
		}
		if(a4sqp_core_lagrangian_gradient_for_view(view,estimate->lambda,1.0,lag_grad))goto cleanup;
		for(i = 0; i < view->n_var; ++i){
			real64 value = view->scaled_var_value != NULL ? view->scaled_var_value[i] : 0.0;
			real64 lower = view->scaled_var_lower != NULL ? view->scaled_var_lower[i] : A4SQP_NO_LOWER_BOUND;
			real64 upper = view->scaled_var_upper != NULL ? view->scaled_var_upper[i] : A4SQP_NO_UPPER_BOUND;
			real64 residual;
			int at_lower = !a4sqp_core_is_lower_inf(lower) && value <= lower + active_tol;
			int at_upper = !a4sqp_core_is_upper_inf(upper) && value >= upper - active_tol;
			if(selected_var[i] || !(at_lower || at_upper)){
				continue;
			}
			residual = a4sqp_core_bound_stationarity_residual(lag_grad[i],value,lower,upper,active_tol,NULL);
			if(residual > active_tol){
				selected_var[i] = 1;
				refit = 1;
			}
		}
	}
	estimate->ready = 1;
	estimate->good_count = active_count;
	estimate->required_count = active_count;
	status = 0;
cleanup:
	A4SQP_FREE(cols.start);
	A4SQP_FREE(cols.entry);
	A4SQP_FREE(active);
	A4SQP_FREE(selected_var);
	A4SQP_FREE(lag_grad);
	A4SQP_FREE(normal);
	A4SQP_FREE(rhs);
	return status;
}

int a4sqp_core_bound_stats_for_view(
	const struct A4SqpCoreView *view,
	const real64 *row_dual,
	real64 row_sign,
	real64 active_tol,
	struct A4SqpCoreBoundStats *stats
){
	real64 *lag_grad = NULL;
	int32 i;
	if(stats == NULL){
		return 1;
	}
	memset(stats,0,sizeof(*stats));
	stats->worst_index = -1;
	if(view == NULL || view->n_var <= 0){
		return 0;
	}
	lag_grad = A4SQP_NEW_ARRAY_CLEAR(real64,view->n_var);
	if(lag_grad == NULL){
		return 1;
	}
	if(a4sqp_core_lagrangian_gradient_for_view(view,row_dual,row_sign,lag_grad)){
		A4SQP_FREE(lag_grad);
		return 1;
	}
	for(i = 0; i < view->n_var; ++i){
		real64 value = view->scaled_var_value != NULL ? view->scaled_var_value[i] : 0.0;
		real64 lower = view->scaled_var_lower != NULL ? view->scaled_var_lower[i] : A4SQP_NO_LOWER_BOUND;
		real64 upper = view->scaled_var_upper != NULL ? view->scaled_var_upper[i] : A4SQP_NO_UPPER_BOUND;
		int at_lower = !a4sqp_core_is_lower_inf(lower) && value <= lower + active_tol;
		int at_upper = !a4sqp_core_is_upper_inf(upper) && value >= upper - active_tol;
		real64 residual;
		if(at_lower && at_upper){
			++stats->fixed_active;
		}else{
			if(at_lower){
				++stats->lower_active;
			}
			if(at_upper){
				++stats->upper_active;
			}
		}
		residual = a4sqp_core_bound_stationarity_residual(lag_grad[i],value,lower,upper,active_tol,NULL);
		if(residual > stats->stationarity_inf){
			stats->stationarity_inf = residual;
			stats->worst_index = i;
			stats->worst_lagrangian_gradient = lag_grad[i];
		}
	}
	A4SQP_FREE(lag_grad);
	return 0;
}

int a4sqp_core_bound_stats(
	const struct A4SqpView *view,
	int has_objective,
	const real64 *row_dual,
	real64 row_sign,
	real64 active_tol,
	struct A4SqpCoreBoundStats *stats
){
	struct A4SqpCoreView core;
	if(view == NULL){
		if(stats != NULL){
			memset(stats,0,sizeof(*stats));
			stats->worst_index = -1;
		}
		return 1;
	}
	a4sqp_view_get_core(view,&core);
	core.has_objective = has_objective;
	return a4sqp_core_bound_stats_for_view(&core,row_dual,row_sign,active_tol,stats);
}

int a4sqp_core_rel_stats_for_view(
	const struct A4SqpCoreView *view,
	real64 active_tol,
	real64 near_tol,
	struct A4SqpCoreRelStats *stats
){
	int32 row;
	if(stats == NULL){
		return 1;
	}
	memset(stats,0,sizeof(*stats));
	if(view == NULL || view->n_rel <= 0){
		return 0;
	}
	if(!isfinite(active_tol) || active_tol <= 0.0){
		active_tol = 1e-7;
	}
	if(!isfinite(near_tol) || near_tol < active_tol){
		near_tol = fmax(10.0 * active_tol,1e-8);
	}
	for(row = 0; row < view->n_rel; ++row){
		switch(a4sqp_core_row_activity_for_view(view,row,active_tol,near_tol)){
		case A4SQP_ROW_EQUALITY:
			++stats->equality;
			break;
		case A4SQP_ROW_ACTIVE:
			++stats->active;
			break;
		case A4SQP_ROW_NEAR_ACTIVE:
			++stats->near_active;
			break;
		case A4SQP_ROW_INACTIVE:
		default:
			++stats->inactive;
			break;
		}
	}
	return 0;
}

int a4sqp_core_rel_stats(
	const struct A4SqpView *view,
	real64 active_tol,
	real64 near_tol,
	struct A4SqpCoreRelStats *stats
){
	struct A4SqpCoreView core;
	if(view == NULL){
		if(stats != NULL){
			memset(stats,0,sizeof(*stats));
		}
		return 1;
	}
	a4sqp_view_get_core(view,&core);
	return a4sqp_core_rel_stats_for_view(&core,active_tol,near_tol,stats);
}

real64 a4sqp_core_qp_elastic_sum(const struct A4SqpQp *qp){
	int32 c;
	real64 violation = 0.0;
	if(qp == NULL){
		return 0.0;
	}
	for(c = 0; c < qp->num_col; ++c){
		if(qp->col_kind[c] == A4SQP_QP_COL_ELASTIC_LOWER
			|| qp->col_kind[c] == A4SQP_QP_COL_ELASTIC_UPPER
		){
			violation += qp->col_value[c];
		}
	}
	return violation;
}

real64 a4sqp_core_qp_elastic_max(const struct A4SqpQp *qp){
	int32 c;
	real64 maxv = 0.0;
	if(qp == NULL){
		return 0.0;
	}
	for(c = 0; c < qp->num_col; ++c){
		if(qp->col_kind[c] == A4SQP_QP_COL_ELASTIC_LOWER
			|| qp->col_kind[c] == A4SQP_QP_COL_ELASTIC_UPPER
		){
			if(fabs(qp->col_value[c]) > maxv){
				maxv = fabs(qp->col_value[c]);
			}
		}
	}
	return maxv;
}

void a4sqp_core_restoration_state_init(struct A4SqpCoreRestorationState *state){
	if(state == NULL){
		return;
	}
	state->best_violation = HUGE_VAL;
	state->entry_violation = HUGE_VAL;
	state->stall_count = 0;
	state->restoration_iter = 0;
	state->entry_count = 0;
	state->active = 0;
	state->handoff = 0;
	state->reentry_hysteresis = 0;
	state->phase = A4SQP_CORE_PHASE_REGULAR;
}

static real64 a4sqp_core_restoration_entry_tol(real64 feas_tol){
	if(!isfinite(feas_tol) || feas_tol <= 0.0){
		return 0.0;
	}
	return 10.0 * feas_tol;
}

static int a4sqp_core_restoration_materially_infeasible(real64 max_violation, real64 feas_tol){
	return isfinite(max_violation) && max_violation > a4sqp_core_restoration_entry_tol(feas_tol);
}

static int a4sqp_core_view_has_finite_var_bound(const struct A4SqpCoreView *view){
	int32 i;
	if(view == NULL){
		return 0;
	}
	for(i = 0; i < view->n_var; ++i){
		if(
			(view->scaled_var_lower != NULL && !a4sqp_core_is_lower_inf(view->scaled_var_lower[i]))
			|| (view->scaled_var_upper != NULL && !a4sqp_core_is_upper_inf(view->scaled_var_upper[i]))
		){
			return 1;
		}
	}
	return 0;
}

void a4sqp_core_restoration_force_entry(
	struct A4SqpCoreRestorationState *state,
	real64 max_violation
){
	if(state == NULL){
		return;
	}
	state->best_violation = max_violation;
	state->entry_violation = max_violation;
	state->stall_count = 0;
	state->restoration_iter = 1;
	++state->entry_count;
	state->active = 1;
	state->handoff = 0;
	state->reentry_hysteresis = 0;
	state->phase = A4SQP_CORE_PHASE_RESTORATION;
}

static int a4sqp_core_restoration_choose(
	const struct A4SqpCoreView *view,
	const struct A4SqpCoreRestorationOptions *options,
	real64 feas_tol,
	struct A4SqpCoreRestorationState *state
){
	real64 max_violation = 0.0;
	real64 exit_tol;
	real64 handoff_reduction;
	real64 reentry_factor;
	real64 improve;
	real64 entry_tol;
	int trigger_iter;
	int immediate_trigger;
	int was_restoring;
	if(state == NULL){
		return 0;
	}
	if(options == NULL || !options->enable || view == NULL || view->n_rel <= 0){
		a4sqp_core_restoration_state_init(state);
		return 0;
	}
	(void)a4sqp_core_violation(view,&max_violation,NULL);
	exit_tol = feas_tol;
	handoff_reduction = options->handoff_reduction;
	if(!isfinite(handoff_reduction) || handoff_reduction < 0.0 || handoff_reduction >= 1.0){
		handoff_reduction = 0.0;
	}
	reentry_factor = options->reentry_factor;
	if(!isfinite(reentry_factor) || reentry_factor < 1.0){
		reentry_factor = 1.0;
	}
	improve = options->improve;
	if(!isfinite(improve) || improve < 0.0 || improve >= 1.0){
		improve = 1e-3;
	}
	immediate_trigger = options->trigger_iter <= 0;
	trigger_iter = options->trigger_iter;
	if(immediate_trigger){
		trigger_iter = 3;
	}
	/*
	 * Unbounded equality-dominated problems often need regular SQP stationarity
	 * work more than feasibility-only restoration. Delay restoration there, while
	 * still allowing faster rescue on bound-constrained or line-search-failed cases.
	 */
	if(!a4sqp_core_view_has_finite_var_bound(view) && trigger_iter < 10){
		trigger_iter = 10;
	}
	entry_tol = a4sqp_core_restoration_entry_tol(exit_tol);
	was_restoring = state->phase == A4SQP_CORE_PHASE_RESTORATION || state->active;
	if(max_violation <= exit_tol){
		if(was_restoring){
			state->best_violation = max_violation;
			state->entry_violation = HUGE_VAL;
			state->stall_count = 0;
			state->restoration_iter = 0;
			state->active = 0;
			state->handoff = 0;
			state->reentry_hysteresis = 1;
			state->phase = A4SQP_CORE_PHASE_RESTORATION_EXIT;
		}else{
			a4sqp_core_restoration_state_init(state);
		}
		return 0;
	}
	if(state->phase == A4SQP_CORE_PHASE_RESTORATION_EXIT){
		state->best_violation = max_violation;
		state->entry_violation = HUGE_VAL;
		state->stall_count = 0;
		state->restoration_iter = 0;
		state->active = 0;
		state->handoff = 0;
		state->reentry_hysteresis = 1;
		state->phase = A4SQP_CORE_PHASE_REGULAR;
		return 0;
	}
	/* Allow one re-entry for problems that need a short restoration sequence,
	 * then require material worsening before further restoration cycles.
	 */
	if(state->reentry_hysteresis && state->entry_count >= 2){
		real64 reentry_tol = entry_tol;
		if(isfinite(state->best_violation) && state->best_violation > 0.0){
			real64 best_reentry_tol = reentry_factor * state->best_violation;
			if(best_reentry_tol > reentry_tol){
				reentry_tol = best_reentry_tol;
			}
		}
		if(max_violation <= reentry_tol){
			if(!isfinite(state->best_violation) || max_violation < state->best_violation){
				state->best_violation = max_violation;
			}
			state->entry_violation = HUGE_VAL;
			state->stall_count = 0;
			state->restoration_iter = 0;
			state->active = 0;
			state->handoff = 0;
			state->phase = A4SQP_CORE_PHASE_REGULAR;
			return 0;
		}
		state->reentry_hysteresis = 0;
	}else if(state->reentry_hysteresis){
		state->reentry_hysteresis = 0;
	}
	if(was_restoring){
		++state->restoration_iter;
		if(
			!isfinite(state->best_violation)
			|| max_violation <= (1.0 - improve) * state->best_violation
		){
			state->best_violation = max_violation;
			state->stall_count = 0;
		}else{
			++state->stall_count;
		}
		if(
			handoff_reduction > 0.0
			&& isfinite(state->entry_violation)
			&& state->entry_violation > exit_tol
			&& max_violation <= (1.0 - handoff_reduction) * state->entry_violation
		){
			state->active = 0;
			state->handoff = 1;
			state->phase = A4SQP_CORE_PHASE_RESTORATION_EXIT;
			return 0;
		}
		if(options->max_iter > 0 && state->restoration_iter >= options->max_iter){
			state->active = 0;
			state->handoff = 1;
			state->phase = A4SQP_CORE_PHASE_RESTORATION_EXIT;
			return 0;
		}
		state->active = 1;
		state->handoff = 0;
		state->phase = A4SQP_CORE_PHASE_RESTORATION;
		return 1;
	}
	if(!a4sqp_core_restoration_materially_infeasible(max_violation,exit_tol)){
		state->best_violation = max_violation;
		state->entry_violation = HUGE_VAL;
		state->stall_count = 0;
		state->restoration_iter = 0;
		state->active = 0;
		state->handoff = 0;
		state->reentry_hysteresis = 0;
		state->phase = A4SQP_CORE_PHASE_REGULAR;
		return 0;
	}
	if(immediate_trigger){
		state->stall_count = 0;
		state->restoration_iter = 1;
		++state->entry_count;
		state->entry_violation = max_violation;
		state->best_violation = max_violation;
		state->active = 1;
		state->handoff = 0;
		state->reentry_hysteresis = 0;
		state->phase = A4SQP_CORE_PHASE_RESTORATION;
		return 1;
	}
	if(
		!isfinite(state->best_violation)
		|| max_violation <= (1.0 - improve) * state->best_violation
	){
		state->best_violation = max_violation;
		state->entry_violation = HUGE_VAL;
		state->stall_count = 0;
		state->restoration_iter = 0;
		state->active = 0;
		state->handoff = 0;
		state->reentry_hysteresis = 0;
		state->phase = A4SQP_CORE_PHASE_REGULAR;
		return 0;
	}
	++state->stall_count;
	state->active = state->stall_count >= trigger_iter;
	if(state->active){
		state->restoration_iter = 1;
		++state->entry_count;
		state->entry_violation = max_violation;
		state->best_violation = max_violation;
		state->reentry_hysteresis = 0;
	}
	state->handoff = 0;
	state->phase = state->active ? A4SQP_CORE_PHASE_RESTORATION : A4SQP_CORE_PHASE_REGULAR;
	return state->active;
}

enum A4SqpRowActivity a4sqp_core_row_activity_for_view(
	const struct A4SqpCoreView *view,
	int32 row,
	real64 active_tol,
	real64 near_tol
){
	real64 lower_gap = HUGE_VAL;
	real64 upper_gap = HUGE_VAL;
	if(view == NULL || row < 0 || row >= view->n_rel){
		return A4SQP_ROW_INACTIVE;
	}
	if(view->rel_kind != NULL && view->rel_kind[row] == A4SQP_REL_KIND_EQUALITY){
		return A4SQP_ROW_EQUALITY;
	}
	if(
		!a4sqp_core_is_lower_inf(view->scaled_rel_lower[row])
		&& isfinite(view->scaled_rel_residual[row])
	){
		lower_gap = view->scaled_rel_residual[row] - view->scaled_rel_lower[row];
	}
	if(
		!a4sqp_core_is_upper_inf(view->scaled_rel_upper[row])
		&& isfinite(view->scaled_rel_residual[row])
	){
		upper_gap = view->scaled_rel_upper[row] - view->scaled_rel_residual[row];
	}
	if(lower_gap <= active_tol || upper_gap <= active_tol){
		return A4SQP_ROW_ACTIVE;
	}
	if(lower_gap <= near_tol || upper_gap <= near_tol){
		return A4SQP_ROW_NEAR_ACTIVE;
	}
	return A4SQP_ROW_INACTIVE;
}

enum A4SqpRowActivity a4sqp_core_row_activity(
	const struct A4SqpView *view,
	int32 row,
	real64 active_tol,
	real64 near_tol
){
	struct A4SqpCoreView core;
	a4sqp_view_get_core(view,&core);
	return a4sqp_core_row_activity_for_view(&core,row,active_tol,near_tol);
}

int a4sqp_core_convergence_satisfied(const struct A4SqpConvergencePolicy *policy,
	int n_rel, real64 maxvio, real64 pg){
	real64 feas_tol = policy->feas_tol;
	real64 step_tol = policy->step_tol;
	real64 opt_tol = step_tol > feas_tol ? step_tol : feas_tol;
	if(policy->has_objective && n_rel == 0){
		return maxvio <= feas_tol && pg <= feas_tol;
	}
	if(policy->has_objective){
		return maxvio <= feas_tol
			&& (
				pg <= opt_tol
				|| (
					policy->constrained_objective_allows_small_step
					&& policy->last_step_norm <= step_tol
				)
			);
	}
	return maxvio <= feas_tol && policy->last_step_norm <= step_tol;
}

int a4sqp_core_has_converged_for_view(
	const struct A4SqpCoreView *view,
	const struct A4SqpConvergencePolicy *policy,
	real64 *max_violation,
	real64 *projected_gradient_inf,
	int32 *worst_rel
){
	real64 maxvio = 0.0;
	real64 pg = 0.0;
	if(view == NULL || policy == NULL){
		return 0;
	}
	a4sqp_core_violation(view,&maxvio,worst_rel);
	{
		struct A4SqpCoreView stationarity_view = *view;
		stationarity_view.has_objective = policy->has_objective;
		pg = a4sqp_core_projected_gradient_inf_for_view(&stationarity_view,policy->feas_tol);
	}
	if(max_violation != NULL){
		*max_violation = maxvio;
	}
	if(projected_gradient_inf != NULL){
		*projected_gradient_inf = pg;
	}
	return a4sqp_core_convergence_satisfied(policy,view->n_rel,maxvio,pg);
}

int a4sqp_core_has_converged(
	const struct A4SqpView *view,
	const struct A4SqpConvergencePolicy *policy,
	real64 *max_violation,
	real64 *projected_gradient_inf,
	int32 *worst_rel
){
	struct A4SqpCoreView core;
	a4sqp_view_get_core(view,&core);
	return a4sqp_core_has_converged_for_view(&core,policy,max_violation,projected_gradient_inf,worst_rel);
}

static int a4sqp_core_make_unconstrained_gradient_step(
	const struct A4SqpCoreView *core,
	const struct A4SqpLineSearchOptions *options,
	real64 *physical_step,
	real64 *step_norm2,
	real64 *scaled_step_inf,
	struct A4SqpLineSearchResult *result
){
	real64 grad_inf = 0.0;
	real64 pred = 0.0;
	int32 i;
	if(
		core == NULL
		|| options == NULL
		|| physical_step == NULL
		|| step_norm2 == NULL
		|| scaled_step_inf == NULL
		|| result == NULL
		|| !core->has_objective
		|| core->n_rel > 0
		|| core->scaled_obj_gradient == NULL
		|| core->var_scale == NULL
	){
		return 1;
	}
	for(i = 0; i < core->n_var; ++i){
		real64 g = core->scaled_obj_gradient[i];
		if(fabs(g) > grad_inf){
			grad_inf = fabs(g);
		}
	}
	if(grad_inf <= 0.0 || !isfinite(grad_inf)){
		return 1;
	}
	*step_norm2 = 0.0;
	*scaled_step_inf = 0.0;
	for(i = 0; i < core->n_var; ++i){
		real64 scaled_step = -core->scaled_obj_gradient[i] / fmax(1.0,grad_inf);
		/* The fallback bypasses the QP, so enforce the same variable bounds. */
		if(core->scaled_var_lower && !a4sqp_core_is_lower_inf(core->scaled_var_lower[i])){
			scaled_step = fmax(scaled_step,core->scaled_var_lower[i] - core->scaled_var_value[i]);
		}
		if(core->scaled_var_upper && !a4sqp_core_is_upper_inf(core->scaled_var_upper[i])){
			scaled_step = fmin(scaled_step,core->scaled_var_upper[i] - core->scaled_var_value[i]);
		}
		physical_step[i] = core->var_scale[i] * scaled_step;
		pred += core->scaled_obj_gradient[i] * (-scaled_step);
		*step_norm2 += physical_step[i] * physical_step[i];
		if(fabs(scaled_step) > *scaled_step_inf){
			*scaled_step_inf = fabs(scaled_step);
		}
	}
	if(pred <= options->merit_tol || !isfinite(pred)){
		return 1;
	}
	result->predicted_reduction = pred;
	result->model_merit_after = result->merit_before - pred;
	result->step_norm = sqrt(*step_norm2);
	result->scaled_step_inf = *scaled_step_inf;
	return 0;
}

/* When objective subtraction loses the last few bits, integrate the
 * directional derivative along the step using the trapezoidal rule.
 * Only use the estimate if the gradient also contracts substantially. */
static real64 a4sqp_core_gradient_decrease(
	const real64 *before,
	const real64 *after,
	const real64 *step,
	int n
){
	real64 old_norm = 0.0, new_norm = 0.0;
	real64 old_slope = 0.0, new_slope = 0.0;
	int i;
	if(after == NULL){
		return 0.0;
	}
	for(i = 0; i < n; ++i){
		if(!isfinite(before[i]) || !isfinite(after[i])){
			return 0.0;
		}
		old_norm = fmax(old_norm,fabs(before[i]));
		new_norm = fmax(new_norm,fabs(after[i]));
		old_slope += before[i] * step[i];
		new_slope += after[i] * step[i];
	}
	if(old_slope < 0.0 && new_norm <= 0.5 * old_norm){
		return -0.5 * (old_slope + new_slope);
	}
	return 0.0;
}

struct A4SqpTrialMetrics {
	real64 violation, max_violation;
	real64 decrease, required, ratio;
};

static struct A4SqpTrialMetrics a4sqp_core_measure_trial(
	const struct A4SqpCoreView *view, const struct A4SqpLineSearchOptions *options,
	real64 alpha, struct A4SqpLineSearchResult *result
){
	struct A4SqpTrialMetrics trial;
	result->merit_after = a4sqp_core_merit(view,options->elastic_penalty);
	trial.violation = a4sqp_core_violation(view,&trial.max_violation,NULL);
	trial.decrease = result->merit_before - result->merit_after;
	trial.required = options->armijo_coeff * alpha * result->predicted_reduction;
	if(trial.required < 0.0)trial.required = 0.0;
	real64 predicted = alpha * result->predicted_reduction;
	trial.ratio = predicted > options->merit_tol ? trial.decrease / predicted : 0.0;
	return trial;
}

static int a4sqp_core_accept_trial(const struct A4SqpLineSearchOptions *options,
	const struct A4SqpTrialMetrics *trial, int constrained, real64 violation,
	real64 max_violation, int corrected
){
	int infeasible = constrained && violation > options->feas_tol;
	if(options->restoration && infeasible
		&& (trial->violation <= (1.0 - options->restoration_margin) * violation
			|| trial->max_violation <= (1.0 - options->restoration_margin) * max_violation))return 1;
	if(trial->decrease >= trial->required && trial->ratio >= options->trust_accept)return 1;
	if(!options->filter_accept || !(trial->decrease > options->merit_tol))return 0;
	/* A correction may start at a feasible point and allow a small increase. */
	if(corrected)return trial->violation <= fmax(options->feas_tol,(1.0 + options->filter_margin) * violation);
	return infeasible && (trial->violation <= (1.0 - options->filter_margin) * violation
		|| trial->max_violation <= (1.0 - options->filter_margin) * max_violation);
}

static void a4sqp_core_line_search_record_accept(
	const struct A4SqpCoreView *core,
	const real64 *old_x,
	const real64 *x,
	real64 alpha,
	real64 trust_ratio,
	struct A4SqpLineSearchResult *result
);

static int a4sqp_core_try_second_order_correction(
	struct A4SqpView *view,
	const struct A4SqpLineSearchOptions *options,
	const struct A4SqpVectorLineSearchOps *ops,
	void *ctx,
	real64 *x,
	const real64 *linearization_scaled_jac_value,
	real64 radius_hint
);

/* Both the QP and the correction enforce variable bounds in scaled
 * coordinates, to numerical precision. Keep the physical point inside
 * the box before evaluating it, including a trial accepted without SOC. */
real64 a4sqp_core_bounded_trial(const struct A4SqpView *view, int32 i, real64 value){
	if(!isfinite(value))return value;
	if(view->var_lower && value < view->var_lower[i] && !a4sqp_core_is_lower_inf(view->var_lower[i])){
		return view->var_lower[i];
	}
	if(view->var_upper && value > view->var_upper[i] && !a4sqp_core_is_upper_inf(view->var_upper[i])){
		return view->var_upper[i];
	}
	return value;
}

int a4sqp_core_line_search_vector(
	struct A4SqpView *view,
	const struct A4SqpQp *qp,
	const struct A4SqpLineSearchOptions *options,
	const struct A4SqpVectorLineSearchOps *ops,
	void *ctx,
	real64 *x,
	int has_objective,
	struct A4SqpLineSearchResult *result
){
	struct A4SqpCoreView core;
	struct A4SqpCoreView current;
	real64 *old_x = NULL;
	real64 *old_scaled_x = NULL;
	real64 *old_scaled_grad = NULL;
	real64 *old_scaled_jac = NULL;
	real64 *physical_step = NULL;
	real64 alpha = 1.0;
	real64 step_norm2 = 0.0;
	real64 scaled_step_inf = 0.0;
	real64 violation_before = 0.0;
	real64 max_violation_before = 0.0;
	real64 roundoff = 0.0;
	int32 i;
	int trial;
	int accepted = 0;
	int using_fallback_direction = 0;
	int n;
	if(result == NULL){
		return 1;
	}
	memset(result,0,sizeof(*result));
	if(view == NULL || qp == NULL || options == NULL || ops == NULL || x == NULL || view->n_var <= 0){
		return 1;
	}
	if(ops->evaluate == NULL){
		return 1;
	}
	a4sqp_view_get_core(view,&core);
	core.has_objective = has_objective;
	n = core.n_var;
	old_x = A4SQP_NEW_ARRAY_OR_NULL(real64,n);
	old_scaled_x = A4SQP_NEW_ARRAY_OR_NULL(real64,n);
	old_scaled_grad = A4SQP_NEW_ARRAY_OR_NULL(real64,n);
	const int use_soc = options->second_order_correction && !options->restoration && core.n_rel > 0;
	const int save_jac = use_soc && core.jac_nnz > 0 && core.scaled_jac_value != NULL;
	if(save_jac){
		old_scaled_jac = A4SQP_NEW_ARRAY_OR_NULL(real64,core.jac_nnz);
	}
	physical_step = A4SQP_NEW_ARRAY_OR_NULL(real64,n);
	if(old_x == NULL || old_scaled_x == NULL || old_scaled_grad == NULL || physical_step == NULL
		|| (save_jac && old_scaled_jac == NULL)
	){
		A4SQP_FREE(old_x);
		A4SQP_FREE(old_scaled_x);
		A4SQP_FREE(old_scaled_grad);
		A4SQP_FREE(old_scaled_jac);
		A4SQP_FREE(physical_step);
		return 1;
	}
	if(old_scaled_jac != NULL){
		memcpy(old_scaled_jac,core.scaled_jac_value,(size_t)core.jac_nnz * sizeof(*old_scaled_jac));
	}
	for(i = 0; i < n; ++i){
		real64 qstep = qp->col_value[i];
		old_x[i] = x[i];
		old_scaled_x[i] = core.scaled_var_value[i];
		old_scaled_grad[i] = core.scaled_obj_gradient != NULL ? core.scaled_obj_gradient[i] : 0.0;
		physical_step[i] = core.var_scale[i] * qstep;
		step_norm2 += physical_step[i] * physical_step[i];
		if(fabs(qstep) > scaled_step_inf){
			scaled_step_inf = fabs(qstep);
		}
	}
	result->merit_before = a4sqp_core_merit(&core,options->elastic_penalty);
	violation_before = a4sqp_core_violation(&core,&max_violation_before,NULL);
	result->model_merit_after = (core.has_objective ? core.obj_value : 0.0) + qp->objective_value;
	result->predicted_reduction = result->merit_before - result->model_merit_after;
	if(core.has_objective && core.n_rel == 0 && qp->objective_value < 0.0){
		/* Keep a tiny predicted improvement before adding it to the objective
		 * rounds it away. A full unconstrained step can be checked by gradient. */
		real64 uncertainty = 8.0 * DBL_EPSILON * fabs(core.obj_value);
		if(isfinite(uncertainty) && -qp->objective_value <= uncertainty
			&& !a4sqp_core_view_has_finite_var_bound(&core)){
			roundoff = uncertainty;
			result->predicted_reduction = -qp->objective_value;
		}
	}
	result->step_norm = sqrt(step_norm2);
	result->scaled_step_inf = scaled_step_inf;
	/* Test the proposed displacement here. An additive objective constant
	 * can change the merit magnitude without changing the QP step. */
	if(view->n_rel > 0 && result->step_norm <= options->step_tol){
		real64 max_violation = 0.0;
		(void)a4sqp_core_violation(&core,&max_violation,NULL);
		if(max_violation <= options->feas_tol){
			accepted = 1;
			result->accepted = 1;
			result->merit_after = result->merit_before;
			result->alpha = 0.0;
			result->trust_ratio = 1.0;
			goto cleanup;
		}
	}
retry_line_search:
	if(roundoff == 0.0 && fabs(result->predicted_reduction) <= options->merit_tol){
		if(!using_fallback_direction && !a4sqp_core_make_unconstrained_gradient_step(
			&core,
			options,
			physical_step,
			&step_norm2,
			&scaled_step_inf,
			result
		)){
			using_fallback_direction = 1;
			alpha = 1.0;
		}else{
			goto cleanup;
		}
	}
	for(trial = 0; trial < options->max_backtrack; ++trial){
		++result->trials;
		for(i = 0; i < n; ++i){
			x[i] = old_x[i] + alpha * physical_step[i];
			/* Converting a scaled step back to physical units can land a
			 * few ulps outside an active bound. Repair that before model
			 * evaluation and POST. Only SOC projects larger violations. */
			const real64 bounded = a4sqp_core_bounded_trial(view,i,x[i]);
			if(use_soc || (bounded != x[i] && fabs(bounded - x[i]) <= 4.0 * DBL_EPSILON * fabs(bounded))){
				x[i] = bounded;
			}
		}
		if(ops->evaluate(ctx,x,view,A4SQP_VIEW_TRIAL)){
			alpha *= 0.5;
			continue;
		}
		a4sqp_view_get_core(view,&current);
		if(current.n_var != n)break;
		current.has_objective = core.has_objective;
		struct A4SqpTrialMetrics metrics = a4sqp_core_measure_trial(&current,options,alpha,result);
		if(alpha == 1.0 && roundoff > 0.0 && fabs(metrics.decrease) <= roundoff){
			if(ops->evaluate(ctx,x,view,A4SQP_VIEW_COMPLETE)){
				alpha *= 0.5;
				continue;
			}
			real64 estimate = a4sqp_core_gradient_decrease(old_scaled_grad,
				view->scaled_obj_gradient,qp->col_value,n);
			if(isfinite(estimate) && estimate > 0.0){
				metrics.decrease = estimate;
				metrics.ratio = estimate / result->predicted_reduction;
			}
		}
		int corrected = 0;
		accepted = a4sqp_core_accept_trial(options,&metrics,view->n_rel > 0,
			violation_before,max_violation_before,0);
		if(!accepted && use_soc && max_violation_before <= fmax(1e4 * options->feas_tol,1e-3)
			&& a4sqp_core_try_second_order_correction(view,options,ops,ctx,x,
				old_scaled_jac,fmax(1.0,alpha * scaled_step_inf)) == 0
		){
			corrected = 1;
			a4sqp_view_get_core(view,&current);
			if(current.n_var != n)break;
			current.has_objective = core.has_objective;
			metrics = a4sqp_core_measure_trial(&current,options,alpha,result);
			accepted = a4sqp_core_accept_trial(options,&metrics,view->n_rel > 0,
				violation_before,max_violation_before,1);
		}
		/* A derivative error still rejects the trial, before committing any
		 * updates to the Hessian or reporting the point as accepted. */
		if(accepted && ops->evaluate(ctx,x,view,A4SQP_VIEW_COMPLETE))accepted = 0;
		if(accepted){
			if(ops->accepted != NULL){
				ops->accepted(ctx,old_scaled_x,old_scaled_grad,options->restoration);
			}
			if(corrected){
				a4sqp_core_line_search_record_accept(&current,old_x,x,alpha,metrics.ratio,result);
			}else{
				/* Preserve small displacements that round away when added to x. */
				real64 trial_step_norm2 = 0.0;
				for(i = 0; i < n; ++i){
					real64 s = alpha * physical_step[i];
					trial_step_norm2 += s * s;
				}
				result->accepted = 1;
				result->alpha = alpha;
				result->step_norm = sqrt(trial_step_norm2);
				result->trust_ratio = metrics.ratio;
				result->scaled_step_inf = alpha * scaled_step_inf;
			}
			break;
		}
		alpha *= 0.5;
	}
	if(!accepted){
		memcpy(x,old_x,(size_t)n * sizeof(*x));
		if(ops->evaluate(ctx,x,view,A4SQP_VIEW_FULL))goto cleanup;
		if(!using_fallback_direction){
			a4sqp_view_get_core(view,&core);
			/* The fallback reuses the original n-element step buffer. */
			if(core.n_var != n)goto cleanup;
			core.has_objective = has_objective;
			roundoff = 0.0;
			if(!a4sqp_core_make_unconstrained_gradient_step(
				&core,
				options,
				physical_step,
				&step_norm2,
				&scaled_step_inf,
				result
			)){
				using_fallback_direction = 1;
				alpha = 1.0;
				goto retry_line_search;
			}
		}
	}

cleanup:
	A4SQP_FREE(old_x);
	A4SQP_FREE(old_scaled_x);
	A4SQP_FREE(old_scaled_grad);
	A4SQP_FREE(old_scaled_jac);
	A4SQP_FREE(physical_step);
	return accepted ? 0 : 1;
}

static int a4sqp_core_step_may_retry(
	const struct A4SqpView *view,
	int attempt,
	const struct A4SqpCoreStepOptions *options,
	real64 *trust_radius,
	struct A4SqpCoreStepStats *stats,
	int force_unconstrained_trust
){
	if(view == NULL || options == NULL || trust_radius == NULL || attempt >= options->trust_qp_retries){
		return 0;
	}
	if(view->n_rel <= 0 && !options->trust_unconstrained && !force_unconstrained_trust){
		return 0;
	}
	if(!a4sqp_trust_shrink_radius(trust_radius,&options->trust)){
		return 0;
	}
	if(stats != NULL){
		++stats->trust_shrinks;
	}
	return 1;
}

static void a4sqp_core_step_record_zero_accept(
	struct A4SqpLineSearchResult *result,
	real64 current_merit
){
	if(result == NULL){
		return;
	}
	memset(result,0,sizeof(*result));
	result->accepted = 1;
	result->merit_before = current_merit;
	result->merit_after = current_merit;
	result->model_merit_after = current_merit;
	result->predicted_reduction = 0.0;
	result->alpha = 0.0;
	result->step_norm = 0.0;
	result->trust_ratio = 1.0;
	result->scaled_step_inf = 0.0;
}

static void a4sqp_core_line_search_record_accept(
	const struct A4SqpCoreView *core,
	const real64 *old_x,
	const real64 *x,
	real64 alpha,
	real64 trust_ratio,
	struct A4SqpLineSearchResult *result
){
	real64 step_norm2 = 0.0;
	real64 scaled_step_inf = 0.0;
	int32 i;
	if(core == NULL || old_x == NULL || x == NULL || result == NULL){
		return;
	}
	for(i = 0; i < core->n_var; ++i){
		real64 step = x[i] - old_x[i];
		real64 scale = core->var_scale != NULL ? core->var_scale[i] : 1.0;
		real64 scaled_step = scale != 0.0 ? step / scale : step;
		step_norm2 += step * step;
		if(fabs(scaled_step) > scaled_step_inf){
			scaled_step_inf = fabs(scaled_step);
		}
	}
	result->accepted = 1;
	result->alpha = alpha;
	result->step_norm = sqrt(step_norm2);
	result->trust_ratio = trust_ratio;
	result->scaled_step_inf = scaled_step_inf;
}

static real64 a4sqp_core_signed_violation(real64 residual, real64 lower, real64 upper, int equality){
	if(!isfinite(residual)){
		return 0.0;
	}
	if(equality){
		real64 target = 0.0;
		if(!a4sqp_core_is_lower_inf(lower) && !a4sqp_core_is_upper_inf(upper)){
			target = 0.5 * (lower + upper);
		}else if(!a4sqp_core_is_lower_inf(lower)){
			target = lower;
		}else if(!a4sqp_core_is_upper_inf(upper)){
			target = upper;
		}
		return residual - target;
	}
	if(!a4sqp_core_is_lower_inf(lower) && residual < lower){
		return residual - lower;
	}
	if(!a4sqp_core_is_upper_inf(upper) && residual > upper){
		return residual - upper;
	}
	return 0.0;
}

static real64 a4sqp_core_signed_row_violation(const struct A4SqpCoreView *view, int32 row){
	if(view == NULL || row < 0 || row >= view->n_rel || view->scaled_rel_residual == NULL){
		return 0.0;
	}
	return a4sqp_core_signed_violation(view->scaled_rel_residual[row],
		view->scaled_rel_lower[row],view->scaled_rel_upper[row],
		view->rel_kind != NULL && view->rel_kind[row] == A4SQP_REL_KIND_EQUALITY);
}

static real64 a4sqp_core_signed_row_violation_unscaled(const struct A4SqpCoreView *view, int32 row){
	if(view == NULL || row < 0 || row >= view->n_rel || view->rel_residual == NULL){
		return 0.0;
	}
	return a4sqp_core_signed_violation(view->rel_residual[row],
		view->rel_lower[row],view->rel_upper[row],
		view->rel_kind != NULL && view->rel_kind[row] == A4SQP_REL_KIND_EQUALITY);
}

static real64 a4sqp_core_violation_squares_unscaled(
	const struct A4SqpCoreView *view,
	real64 *max_abs_violation
){
	int32 row;
	real64 merit = 0.0;
	real64 vmax = 0.0;
	if(view == NULL){
		if(max_abs_violation != NULL){
			*max_abs_violation = 0.0;
		}
		return 0.0;
	}
	for(row = 0; row < view->n_rel; ++row){
		real64 signed_violation = a4sqp_core_signed_row_violation_unscaled(view,row);
		real64 abs_violation = fabs(signed_violation);
		merit += 0.5 * signed_violation * signed_violation;
		if(abs_violation > vmax){
			vmax = abs_violation;
		}
	}
	if(max_abs_violation != NULL){
		*max_abs_violation = vmax;
	}
	return merit;
}

static real64 a4sqp_core_sparse_row_dot(
	const struct A4SqpCoreView *view,
	int32 row_a,
	int32 row_b
){
	int32 ia;
	real64 dot = 0.0;
	if(
		view == NULL
		|| row_a < 0
		|| row_b < 0
		|| row_a >= view->n_rel
		|| row_b >= view->n_rel
		|| view->jac_row_start == NULL
		|| view->jac_col_index == NULL
		|| view->scaled_jac_value == NULL
	){
		return 0.0;
	}
	for(ia = view->jac_row_start[row_a]; ia < view->jac_row_start[row_a + 1]; ++ia){
		int32 ib;
		int32 ca = view->jac_col_index[ia];
		for(ib = view->jac_row_start[row_b]; ib < view->jac_row_start[row_b + 1]; ++ib){
			int32 cb = view->jac_col_index[ib];
			if(ca != cb){
				continue;
			}
			{
			real64 va = view->scaled_jac_value[ia];
			real64 vb = view->scaled_jac_value[ib];
			if(isfinite(va) && isfinite(vb)){
				dot += va * vb;
			}
			}
		}
	}
	return dot;
}

int a4sqp_core_solve_spd_cholesky(real64 *a, real64 *b, int32 n){
	int32 i;
	int32 j;
	if(a == NULL || b == NULL || n <= 0){
		return 1;
	}
	for(i = 0; i < n; ++i){
		for(j = 0; j <= i; ++j){
			real64 sum = a[(size_t)i * (size_t)n + (size_t)j];
			int32 k;
			for(k = 0; k < j; ++k){
				sum -= a[(size_t)i * (size_t)n + (size_t)k] * a[(size_t)j * (size_t)n + (size_t)k];
			}
			if(i == j){
				if(sum <= 0.0 || !isfinite(sum)){
					return 1;
				}
				a[(size_t)i * (size_t)n + (size_t)j] = sqrt(sum);
			}else{
				real64 diag = a[(size_t)j * (size_t)n + (size_t)j];
				if(diag == 0.0 || !isfinite(diag)){
					return 1;
				}
				a[(size_t)i * (size_t)n + (size_t)j] = sum / diag;
			}
		}
		for(j = i + 1; j < n; ++j){
			a[(size_t)i * (size_t)n + (size_t)j] = 0.0;
		}
	}
	for(i = 0; i < n; ++i){
		real64 sum = b[i];
		for(j = 0; j < i; ++j){
			sum -= a[(size_t)i * (size_t)n + (size_t)j] * b[j];
		}
		b[i] = sum / a[(size_t)i * (size_t)n + (size_t)i];
	}
	for(i = n - 1; i >= 0; --i){
		real64 sum = b[i];
		for(j = i + 1; j < n; ++j){
			sum -= a[(size_t)j * (size_t)n + (size_t)i] * b[j];
		}
		b[i] = sum / a[(size_t)i * (size_t)n + (size_t)i];
	}
	return 0;
}

static int a4sqp_core_least_norm_feasibility_correction(
	const struct A4SqpCoreView *core,
	real64 radius,
	int preserve_equalities,
	real64 *scaled_step
){
	int32 *rows = NULL;
	real64 *rhs0 = NULL;
	real64 *rhs = NULL;
	real64 *gram0 = NULL;
	real64 *gram = NULL;
	int32 row_count = 0;
	real64 trace = 0.0;
	real64 reg_base;
	real64 step_inf = 0.0;
	int attempt;
	int32 row;
	int32 i;

	if(
		core == NULL
		|| scaled_step == NULL
		|| core->n_var <= 0
		|| core->n_rel <= 0
		|| core->jac_row_start == NULL
		|| core->jac_col_index == NULL
		|| core->scaled_jac_value == NULL
	){
		return 1;
	}
	rows = A4SQP_NEW_ARRAY_OR_NULL(int32,core->n_rel);
	rhs0 = A4SQP_NEW_ARRAY_OR_NULL(real64,core->n_rel);
	rhs = A4SQP_NEW_ARRAY_OR_NULL(real64,core->n_rel);
	if(rows == NULL || rhs0 == NULL || rhs == NULL){
		goto fail;
	}
	for(row = 0; row < core->n_rel; ++row){
		real64 signed_violation = a4sqp_core_signed_row_violation(core,row);
		real64 row_norm2;
		/* A second-order correction must also satisfy J d = 0 on rows
		 * that the QP trial already satisfies. Otherwise the correction
		 * can move a phase slack away from zero to fix another balance. */
		int keep = preserve_equalities && core->rel_kind && core->rel_kind[row] == A4SQP_REL_KIND_EQUALITY;
		if(!isfinite(signed_violation) || (signed_violation == 0.0 && !keep)){
			continue;
		}
		row_norm2 = a4sqp_core_sparse_row_dot(core,row,row);
		if(row_norm2 <= 1e-24 || !isfinite(row_norm2)){
			continue;
		}
		rows[row_count] = row;
		rhs0[row_count] = -signed_violation;
		trace += row_norm2;
		++row_count;
	}
	if(row_count <= 0 || !a4sqp_dense_square_fits(row_count)){
		goto fail;
	}
	gram0 = A4SQP_NEW_ARRAY_OR_NULL(real64,(size_t)row_count * (size_t)row_count);
	gram = A4SQP_NEW_ARRAY_OR_NULL(real64,(size_t)row_count * (size_t)row_count);
	if(gram0 == NULL || gram == NULL){
		goto fail;
	}
	for(i = 0; i < row_count; ++i){
		int32 j;
		for(j = 0; j <= i; ++j){
			real64 dot = a4sqp_core_sparse_row_dot(core,rows[i],rows[j]);
			gram0[(size_t)i * (size_t)row_count + (size_t)j] = dot;
			gram0[(size_t)j * (size_t)row_count + (size_t)i] = dot;
		}
	}
	reg_base = fmax(1e-12,1e-10 * fmax(1.0,trace / (real64)row_count));
	/* A diagonal shift relaxes even the zero right-hand sides. Try
	 * the unshifted correction first when full row rank is possible.
	 * Keep the regularised solves for dependent rows and restoration. */
	const int direct = preserve_equalities && row_count <= core->n_var;
	for(attempt = direct ? 0 : 1; attempt <= 6; ++attempt){
		real64 reg = attempt == 0 ? 0.0 : reg_base * pow(100.0,(real64)(attempt - 1));
		memcpy(gram,gram0,(size_t)row_count * (size_t)row_count * sizeof(*gram));
		memcpy(rhs,rhs0,(size_t)row_count * sizeof(*rhs));
		for(i = 0; i < row_count; ++i){
			gram[(size_t)i * (size_t)row_count + (size_t)i] += reg;
		}
		if(!a4sqp_core_solve_spd_cholesky(gram,rhs,row_count)){
			break;
		}
	}
	if(attempt > 6){
		goto fail;
	}
	memset(scaled_step,0,(size_t)core->n_var * sizeof(*scaled_step));
	for(i = 0; i < row_count; ++i){
		int32 k;
		row = rows[i];
		for(k = core->jac_row_start[row]; k < core->jac_row_start[row + 1]; ++k){
			int32 col = core->jac_col_index[k];
			real64 value = core->scaled_jac_value[k];
			if(col >= 0 && col < core->n_var && isfinite(value)){
				scaled_step[col] += value * rhs[i];
			}
		}
	}
	for(i = 0; i < core->n_var; ++i){
		real64 value = fabs(scaled_step[i]);
		if(value > step_inf){
			step_inf = value;
		}
	}
	if(step_inf <= 0.0 || !isfinite(step_inf)){
		goto fail;
	}
	if(isfinite(radius) && radius > 0.0 && step_inf > radius){
		real64 scale = radius / step_inf;
		for(i = 0; i < core->n_var; ++i){
			scaled_step[i] *= scale;
		}
	}
	A4SQP_FREE(rows);
	A4SQP_FREE(rhs0);
	A4SQP_FREE(rhs);
	A4SQP_FREE(gram0);
	A4SQP_FREE(gram);
	return 0;

fail:
	A4SQP_FREE(rows);
	A4SQP_FREE(rhs0);
	A4SQP_FREE(rhs);
	A4SQP_FREE(gram0);
	A4SQP_FREE(gram);
	return 1;
}

static int a4sqp_core_try_second_order_correction(
	struct A4SqpView *view,
	const struct A4SqpLineSearchOptions *options,
	const struct A4SqpVectorLineSearchOps *ops,
	void *ctx,
	real64 *x,
	const real64 *linearization_scaled_jac_value,
	real64 radius_hint
){
	struct A4SqpCoreView core;
	struct A4SqpCoreView trial_core;
	real64 *base_x = NULL;
	real64 *scaled_step = NULL;
	real64 *physical_step = NULL;
	real64 phi_current;
	real64 max_current;
	int max_inner;
	int accepted = 0;
	int32 i;

	if(
		view == NULL
		|| options == NULL
		|| ops == NULL
		|| ops->evaluate == NULL
		|| x == NULL
	){
		return 1;
	}
	a4sqp_view_get_core(view,&core);
	if(core.n_var <= 0 || core.n_rel <= 0){
		return 1;
	}
	phi_current = a4sqp_core_violation_squares_unscaled(&core,&max_current);
	if(phi_current <= 0.0 || max_current <= options->feas_tol || !isfinite(phi_current)){
		return 1;
	}
	/* Only an infeasible trial needs the row layout and scales for a correction. */
	if(ops->evaluate(ctx,x,view,A4SQP_VIEW_COMPLETE))return 1;
	const int32 n = core.n_var;
	base_x = A4SQP_NEW_ARRAY(real64,n);
	scaled_step = A4SQP_NEW_ARRAY(real64,n);
	physical_step = A4SQP_NEW_ARRAY(real64,n);
	if(base_x == NULL || scaled_step == NULL || physical_step == NULL){
		goto cleanup;
	}
	for(i = 0; i < core.n_var; ++i){
		base_x[i] = x[i];
	}
	max_inner = options->soc_max_iter > 0 ? options->soc_max_iter : 2;

	for(i = 0; i < max_inner; ++i){
		real64 step_inf = 0.0;
		real64 radius = (isfinite(radius_hint) && radius_hint > 0.0) ? radius_hint : 1.0;
		int inner_accepted = 0;
		int32 col;
		int bt;
		a4sqp_view_get_core(view,&core);
		if(core.n_var != n || core.n_rel <= 0 || core.jac_row_start == NULL || core.jac_col_index == NULL || core.scaled_jac_value == NULL){
			break;
		}
		if(linearization_scaled_jac_value != NULL){
			core.scaled_jac_value = linearization_scaled_jac_value;
		}
		if(a4sqp_core_least_norm_feasibility_correction(&core,radius,1,scaled_step)){
			break;
		}
		for(col = 0; col < core.n_var; ++col){
			real64 value = fabs(scaled_step[col]);
			if(value > step_inf){
				step_inf = value;
			}
		}
		if(step_inf <= 0.0 || !isfinite(step_inf)){
			break;
		}
		step_inf = 0.0;
		for(col = 0; col < core.n_var; ++col){
			real64 step = scaled_step[col];
			real64 value = core.scaled_var_value != NULL ? core.scaled_var_value[col] : 0.0;
			real64 lower = core.scaled_var_lower != NULL ? core.scaled_var_lower[col] : A4SQP_NO_LOWER_BOUND;
			real64 upper = core.scaled_var_upper != NULL ? core.scaled_var_upper[col] : A4SQP_NO_UPPER_BOUND;
			if(!a4sqp_core_is_lower_inf(lower) && value + step < lower){
				step = lower - value;
			}
			if(!a4sqp_core_is_upper_inf(upper) && value + step > upper){
				step = upper - value;
			}
			scaled_step[col] = step;
			physical_step[col] = (core.var_scale != NULL ? core.var_scale[col] : 1.0) * step;
			if(fabs(step) > step_inf){
				step_inf = fabs(step);
			}
		}
		if(step_inf <= 0.0){
			break;
		}
		for(bt = 0; bt < options->max_backtrack; ++bt){
			real64 alpha = ldexp(1.0,-bt);
			real64 phi_after;
			real64 max_after;
			int32 j;
			for(j = 0; j < core.n_var; ++j){
				x[j] = a4sqp_core_bounded_trial(view,j,base_x[j] + alpha * physical_step[j]);
			}
			if(ops->evaluate(ctx,x,view,A4SQP_VIEW_VIOLATION)){
				continue;
			}
			a4sqp_view_get_core(view,&trial_core);
			if(trial_core.n_var != n)continue;
			phi_after = a4sqp_core_violation_squares_unscaled(&trial_core,&max_after);
			if(
				isfinite(phi_after)
				&& (
					max_after <= options->feas_tol
					|| phi_after <= (1.0 - options->restoration_margin) * phi_current
					|| max_after <= (1.0 - options->restoration_margin) * max_current
				)
				&& !ops->evaluate(ctx,x,view,A4SQP_VIEW_COMPLETE)
			){
				for(j = 0; j < core.n_var; ++j){
					base_x[j] = x[j];
				}
				phi_current = phi_after;
				max_current = max_after;
				inner_accepted = 1;
				accepted = 1;
				break;
			}
		}
		if(!inner_accepted){
			/* Discard the failed sweep. The caller uses both x and the
			 * evaluated view when it checks the corrected step's merit. */
			memcpy(x,base_x,(size_t)core.n_var * sizeof(*x));
			if(ops->evaluate(ctx,x,view,A4SQP_VIEW_FULL) || view->n_var != n) accepted = 0;
			break;
		}
		if(max_current <= options->feas_tol){
			break;
		}
	}

cleanup:
	A4SQP_FREE(base_x);
	A4SQP_FREE(scaled_step);
	A4SQP_FREE(physical_step);
	return accepted ? 0 : 1;
}

int a4sqp_core_nonlinear_restoration_step(
	struct A4SqpView *view,
	const struct A4SqpLineSearchOptions *line_options,
	const struct A4SqpVectorLineSearchOps *line_ops,
	void *ctx,
	real64 *x,
	real64 trust_radius,
	struct A4SqpLineSearchResult *result
){
	struct A4SqpCoreView core;
	struct A4SqpCoreView trial_core;
	real64 *start_x = NULL;
	real64 *base_x = NULL;
	real64 *start_scaled_x = NULL;
	real64 *start_scaled_grad = NULL;
	real64 *scaled_step = NULL;
	real64 *physical_step = NULL;
	real64 phi_start;
	real64 max_start;
	real64 phi_current;
	real64 max_current;
	real64 phi_final;
	real64 max_final;
	real64 last_alpha = 0.0;
	real64 net_step_norm2 = 0.0;
	real64 net_scaled_step_inf = 0.0;
	int total_trials = 0;
	int accepted = 0;
	int restore_failed = 0;
	int32 i;
	const int max_inner = 5;

	if(result == NULL){
		return 1;
	}
	if(
		view == NULL
		|| line_options == NULL
		|| line_ops == NULL
		|| line_ops->evaluate == NULL
		|| x == NULL
	){
		return 1;
	}
	a4sqp_view_get_core(view,&core);
	if(core.n_var <= 0 || core.n_rel <= 0 || core.jac_row_start == NULL || core.jac_col_index == NULL || core.scaled_jac_value == NULL){
		return 1;
	}
	phi_start = a4sqp_core_violation_squares_unscaled(&core,&max_start);
	if(phi_start <= 0.0 || !isfinite(phi_start)){
		return 1;
	}
	const int32 n = core.n_var;
	start_x = A4SQP_NEW_ARRAY(real64,n);
	base_x = A4SQP_NEW_ARRAY(real64,n);
	start_scaled_x = A4SQP_NEW_ARRAY(real64,n);
	start_scaled_grad = A4SQP_NEW_ARRAY(real64,n);
	scaled_step = A4SQP_NEW_ARRAY(real64,n);
	physical_step = A4SQP_NEW_ARRAY(real64,n);
	if(start_x == NULL || base_x == NULL || start_scaled_x == NULL || start_scaled_grad == NULL || scaled_step == NULL || physical_step == NULL){
		goto cleanup;
	}
	for(i = 0; i < core.n_var; ++i){
		start_x[i] = x[i];
		base_x[i] = x[i];
		start_scaled_x[i] = core.scaled_var_value != NULL ? core.scaled_var_value[i] : 0.0;
		start_scaled_grad[i] = core.scaled_obj_gradient != NULL ? core.scaled_obj_gradient[i] : 0.0;
	}
	phi_current = phi_start;
	max_current = max_start;

	for(i = 0; i < max_inner; ++i){
		real64 grad_inf = 0.0;
		real64 scaled_step_inf = 0.0;
		real64 radius;
		int inner_accepted = 0;
		int32 j;

		if(max_current <= line_options->feas_tol){
			break;
		}
		a4sqp_view_get_core(view,&core);
		if(core.n_var != n || core.n_rel <= 0 || core.jac_row_start == NULL || core.jac_col_index == NULL || core.scaled_jac_value == NULL){
			break;
		}
		radius = (trust_radius > 0.0 && isfinite(trust_radius)) ? trust_radius : 1.0;
		if(a4sqp_core_least_norm_feasibility_correction(&core,radius,0,scaled_step)){
			break;
		}
		for(j = 0; j < core.n_var; ++j){
			real64 value = fabs(scaled_step[j]);
			if(value > grad_inf){
				grad_inf = value;
			}
		}
		if(grad_inf <= 0.0 || !isfinite(grad_inf)){
			break;
		}
		for(j = 0; j < core.n_var; ++j){
			real64 step = scaled_step[j];
			real64 value = core.scaled_var_value != NULL ? core.scaled_var_value[j] : 0.0;
			real64 lower = core.scaled_var_lower != NULL ? core.scaled_var_lower[j] : A4SQP_NO_LOWER_BOUND;
			real64 upper = core.scaled_var_upper != NULL ? core.scaled_var_upper[j] : A4SQP_NO_UPPER_BOUND;
			if(!a4sqp_core_is_lower_inf(lower) && value + step < lower){
				step = lower - value;
			}
			if(!a4sqp_core_is_upper_inf(upper) && value + step > upper){
				step = upper - value;
			}
			scaled_step[j] = step;
			physical_step[j] = (core.var_scale != NULL ? core.var_scale[j] : 1.0) * step;
			if(fabs(step) > scaled_step_inf){
				scaled_step_inf = fabs(step);
			}
		}
		if(scaled_step_inf <= 0.0){
			break;
		}
		for(j = 0; j < line_options->max_backtrack; ++j){
			real64 alpha = ldexp(1.0,-j);
			real64 phi_after;
			real64 max_after;
			int32 k;
			for(k = 0; k < core.n_var; ++k){
				x[k] = base_x[k] + alpha * physical_step[k];
			}
			++total_trials;
			if(line_ops->evaluate(ctx,x,view,A4SQP_VIEW_VIOLATION)){
				continue;
			}
			a4sqp_view_get_core(view,&trial_core);
			if(trial_core.n_var != n)continue;
			phi_after = a4sqp_core_violation_squares_unscaled(&trial_core,&max_after);
			if(
				isfinite(phi_after)
				&& (
					phi_after <= (1.0 - line_options->restoration_margin) * phi_current
					|| max_after <= (1.0 - line_options->restoration_margin) * max_current
				)
				&& !line_ops->evaluate(ctx,x,view,A4SQP_VIEW_COMPLETE)
			){
				int32 k2;
				for(k2 = 0; k2 < core.n_var; ++k2){
					base_x[k2] = x[k2];
				}
				phi_current = phi_after;
				max_current = max_after;
				last_alpha = alpha;
				inner_accepted = 1;
				accepted = 1;
				break;
			}
		}
		if(!inner_accepted){
			/* With no improvement, cleanup restores the starting point. */
			if(!accepted)break;
			memcpy(x,base_x,(size_t)n * sizeof(*x));
			if(line_ops->evaluate(ctx,x,view,A4SQP_VIEW_FULL) || view->n_var != n){
				accepted = 0;
			}
			break;
		}
	}

cleanup:
	if(!accepted && total_trials > 0){
		for(i = 0; i < n; ++i){
			x[i] = start_x[i];
		}
		restore_failed = line_ops->evaluate(ctx,x,view,A4SQP_VIEW_FULL) || view->n_var != n;
	}else if(accepted){
		a4sqp_view_get_core(view,&core);
		for(i = 0; i < n; ++i){
			real64 step = x[i] - start_x[i];
			real64 scaled_step_value = core.var_scale != NULL && core.var_scale[i] != 0.0 ? step / core.var_scale[i] : step;
			net_step_norm2 += step * step;
			if(fabs(scaled_step_value) > net_scaled_step_inf){
				net_scaled_step_inf = fabs(scaled_step_value);
			}
		}
		a4sqp_view_get_core(view,&trial_core);
		phi_final = a4sqp_core_violation_squares_unscaled(&trial_core,&max_final);
		(void)max_final;
		if(line_ops->accepted != NULL){
			line_ops->accepted(ctx,start_scaled_x,start_scaled_grad,1);
		}
		memset(result,0,sizeof(*result));
		result->accepted = 1;
		result->trials = total_trials;
		result->merit_before = phi_start;
		result->merit_after = phi_final;
		result->model_merit_after = phi_final;
		result->predicted_reduction = phi_start;
		result->alpha = last_alpha;
		result->step_norm = sqrt(net_step_norm2);
		result->trust_ratio = phi_start > 0.0 ? (phi_start - phi_final) / phi_start : 0.0;
		result->scaled_step_inf = net_scaled_step_inf;
	}
	A4SQP_FREE(start_x);
	A4SQP_FREE(base_x);
	A4SQP_FREE(start_scaled_x);
	A4SQP_FREE(start_scaled_grad);
	A4SQP_FREE(scaled_step);
	A4SQP_FREE(physical_step);
	if(restore_failed) return -1;
	return accepted ? 0 : 1;
}

/* A second-order correction works best with a step that satisfies the
 * linearisation. Try that QP first, keeping every row and variable bound.
 * The two elastic columns per row come last and have no Hessian entries.
 * At zero their reduced costs are penalty - dual and penalty + dual.
 * If both are nonnegative, the step also solves the elastic QP. */
static int a4sqp_core_try_nonelastic_qp(
	struct A4SqpQp *qp, const struct A4SqpCoreStepOps *ops,
	void *ctx, real64 tol, struct A4SqpCoreStepStats *stats
){
	int32 n = qp->num_step_col;
	struct A4SqpQp trial = *qp;
	if(qp->num_elastic_pair != qp->num_row || qp->q_start[n] != qp->q_num_nz)return 0;
	trial.num_col = n;
	trial.num_elastic_pair = 0;
	trial.num_nz = qp->a_start[n];
	/* The trial shares the output arrays. A fallback overwrites them. */
	if(stats)++stats->qp_solves;
	if(ops->solve_qp(ctx,&trial) || !isfinite(trial.objective_value))return 0;
	/* Check feasibility with our matrix, including any small entries
	 * that the QP solver may have discarded during model assessment. */
	memset(trial.row_value,0,(size_t)trial.num_row * sizeof(*trial.row_value));
	for(int32 i = 0; i < n; ++i){
		real64 x = trial.col_value[i];
		if(!isfinite(x) || x < qp->col_lower[i] - tol || x > qp->col_upper[i] + tol)return 0;
		for(int32 k = trial.a_start[i]; k < trial.a_start[i+1]; ++k){
			trial.row_value[trial.a_index[k]] += trial.a_value[k] * x;
		}
	}
	for(int32 i = 0; i < qp->num_row; ++i){
		int32 j = n + 2*i;
		real64 value = trial.row_value[i], dual = trial.row_dual[i];
		if(!isfinite(value) || value < qp->row_lower[i] - tol || value > qp->row_upper[i] + tol
			|| !isfinite(dual) || dual > qp->col_cost[j] || -dual > qp->col_cost[j+1])return 0;
		qp->col_value[j] = qp->col_value[j+1] = 0.0;
		qp->col_dual[j] = qp->col_cost[j] - dual;
		qp->col_dual[j+1] = qp->col_cost[j+1] + dual;
	}
	qp->objective_value = trial.objective_value;
	qp->highs_status = trial.highs_status;
	qp->highs_model_status = trial.highs_model_status;
	return 1;
}

enum A4SqpCoreStepStatus a4sqp_core_solve_step(
	struct A4SqpView *view,
	struct A4SqpQp *qp,
	real64 *trust_radius,
	const struct A4SqpCoreStepOptions *options,
	const struct A4SqpCoreStepOps *ops,
	void *ctx,
	const struct A4SqpLineSearchOptions *line_search_options,
	const struct A4SqpVectorLineSearchOps *line_search_ops,
	real64 *x,
	int has_objective,
	struct A4SqpLineSearchResult *line_search_result,
	struct A4SqpCoreStepStats *stats
){
	int attempt;
	struct A4SqpStepHessian step_hess;
	enum A4SqpCoreStepStatus last_error = A4SQP_CORE_STEP_QP_ERROR;
	int effective_has_objective;
	int restoration_active = 0;
	enum A4SqpCorePhase previous_phase = A4SQP_CORE_PHASE_REGULAR;
	enum A4SqpCorePhase current_phase = A4SQP_CORE_PHASE_REGULAR;
	struct A4SqpCoreView initial_view;
	struct A4SqpLineSearchOptions effective_line_options;
	int force_unconstrained_trust = 0;
	int regular_failure_restoration_tried = 0;

	if(stats != NULL){
		memset(stats,0,sizeof(*stats));
	}
	if(view == NULL || qp == NULL || trust_radius == NULL || options == NULL || ops == NULL
		|| line_search_options == NULL || line_search_ops == NULL || x == NULL
	){
		return A4SQP_CORE_STEP_QP_ERROR;
	}
	if(ops->prepare_hessian == NULL || ops->solve_qp == NULL){
		return A4SQP_CORE_STEP_QP_ERROR;
	}
	if(options->restoration_state != NULL){
		previous_phase = options->restoration_state->phase;
	}
	a4sqp_view_get_core(view,&initial_view);
	restoration_active = a4sqp_core_restoration_choose(
		&initial_view,
		&options->restoration,
		options->feas_tol,
		options->restoration_state
	);
	if(options->restoration_state != NULL){
		current_phase = options->restoration_state->phase;
	}
	if(stats != NULL){
		stats->phase = current_phase;
		stats->phase_changed = current_phase != previous_phase;
		if(current_phase == A4SQP_CORE_PHASE_RESTORATION){
			++stats->restoration_iterations;
		}else{
			++stats->regular_iterations;
		}
		if(current_phase == A4SQP_CORE_PHASE_RESTORATION && previous_phase != A4SQP_CORE_PHASE_RESTORATION){
			++stats->restoration_entries;
		}
		if(current_phase == A4SQP_CORE_PHASE_RESTORATION_EXIT){
			++stats->restoration_exits;
			if(options->restoration_state->handoff){
				++stats->restoration_handoffs;
			}
		}
	}
	effective_has_objective = has_objective && !restoration_active;
	effective_line_options = *line_search_options;
	effective_line_options.restoration = restoration_active;
	effective_line_options.restoration_margin = options->restoration.margin;
	/* A small step can still close a gap with a large multiplier. Keep
	 * the actual distances in the QP and evaluate the proposed move. */
	int refine = options->refine_complementarity && effective_has_objective;
	if(refine)effective_line_options.step_tol = 0.0;

	memset(&step_hess,0,sizeof(step_hess));
	if(ops->prepare_hessian(ctx,&step_hess)){
		return A4SQP_CORE_STEP_HESSIAN_ERROR;
	}

	for(attempt = 0; attempt <= options->trust_qp_retries; ++attempt){
		struct A4SqpCoreView core_view;
		struct A4SqpQpBuildOptions qp_options;
		int use_trust_region;
		a4sqp_view_get_core(view,&core_view);
		use_trust_region = core_view.n_rel > 0 || options->trust_unconstrained || force_unconstrained_trust;
		memset(&qp_options,0,sizeof(qp_options));
		qp_options.trust_radius = use_trust_region ? *trust_radius : 0.0;
		qp_options.elastic_penalty = options->elastic_penalty;
		qp_options.feas_tol = refine ? 0.0 : options->feas_tol;
		qp_options.objective_weight = restoration_active ? 0.0 : 1.0;
		if(a4sqp_qp_build_from_core_view_options(
			qp,
			&core_view,
			&step_hess,
			&qp_options
		)){
			return A4SQP_CORE_STEP_QP_BUILD_ERROR;
		}
		/* Skip the extra solve when the linearisation cannot have full row rank. */
		int solved = effective_line_options.second_order_correction && effective_has_objective
			&& qp->num_row > 0 && qp->num_row <= qp->num_step_col
			&& a4sqp_core_try_nonelastic_qp(qp,ops,ctx,options->feas_tol,stats);
		if(!solved && stats)++stats->qp_solves;
		if(solved || ops->solve_qp(ctx,qp) == 0){
			real64 max_violation = 0.0;
			if(ops->after_qp_solve != NULL){
				ops->after_qp_solve(ctx,qp,restoration_active);
			}
			if(a4sqp_core_line_search_vector(
				view,
				qp,
				&effective_line_options,
				line_search_ops,
				ctx,
				x,
				effective_has_objective,
				line_search_result
			) == 0){
				if(
					restoration_active
					&& line_search_result != NULL
					&& line_search_result->accepted
					&& line_search_result->alpha > 0.0
					&& line_search_result->alpha <= 1.0 / 1024.0
				){
					struct A4SqpLineSearchResult nonlinear_result;
					memset(&nonlinear_result,0,sizeof(nonlinear_result));
					if(a4sqp_core_nonlinear_restoration_step(
						view,
						&effective_line_options,
						line_search_ops,
						ctx,
						x,
						*trust_radius,
						&nonlinear_result
					) == 0){
						*line_search_result = nonlinear_result;
					}
				}
				if(
					line_search_result != NULL
					&& line_search_result->accepted
					&& line_search_result->alpha > 0.0
				){
					(void)a4sqp_trust_update_after_accept(
						trust_radius,
						&options->trust,
						line_search_result->alpha,
						line_search_result->scaled_step_inf,
						line_search_result->trust_ratio,
						options->trust_tiny_alpha,
						options->trust_tiny_radius_factor
					);
				}
				return A4SQP_CORE_STEP_ACCEPTED;
			}
			last_error = A4SQP_CORE_STEP_LINE_SEARCH_ERROR;
			if(stats != NULL){
				++stats->line_search_failures;
			}
			if(view->n_rel > 0){
				struct A4SqpCoreView current_view;
				real64 current_merit;
				a4sqp_view_get_core(view,&current_view);
				current_view.has_objective = effective_has_objective;
				current_merit = a4sqp_core_merit(&current_view,options->elastic_penalty);
				(void)a4sqp_core_violation(&current_view,&max_violation,NULL);
				if(
					max_violation <= options->feas_tol
					&& a4sqp_core_qp_elastic_sum(qp) <= options->feas_tol
				){
					a4sqp_core_step_record_zero_accept(line_search_result,current_merit);
					return A4SQP_CORE_STEP_ACCEPTED;
				}
			}
				if(
					view->n_rel <= 0
					&& !options->trust_unconstrained
					&& !force_unconstrained_trust
					&& effective_has_objective
				){
					force_unconstrained_trust = 1;
					continue;
				}
				if(a4sqp_core_step_may_retry(view,attempt,options,trust_radius,stats,force_unconstrained_trust)){
					continue;
				}
			if(
				!restoration_active
				&& !regular_failure_restoration_tried
				&& options->restoration.enable
				&& view->n_rel > 0
				&& a4sqp_core_restoration_materially_infeasible(max_violation,options->feas_tol)
			){
				regular_failure_restoration_tried = 1;
				restoration_active = 1;
				effective_has_objective = 0;
				effective_line_options.restoration = 1;
				effective_line_options.restoration_margin = options->restoration.margin;
				a4sqp_core_restoration_force_entry(options->restoration_state,max_violation);
				if(stats != NULL){
					stats->phase = A4SQP_CORE_PHASE_RESTORATION;
					stats->phase_changed = 1;
					++stats->restoration_iterations;
					++stats->restoration_entries;
				}
				attempt = -1;
				continue;
			}
			return last_error;
		}
		last_error = A4SQP_CORE_STEP_QP_ERROR;
		if(stats != NULL){
			++stats->qp_failures;
		}
			if(
				view->n_rel <= 0
				&& !options->trust_unconstrained
				&& !force_unconstrained_trust
				&& effective_has_objective
			){
				force_unconstrained_trust = 1;
				continue;
			}
			if(a4sqp_core_step_may_retry(view,attempt,options,trust_radius,stats,force_unconstrained_trust)){
				continue;
			}
		return last_error;
	}
	return last_error;
}
