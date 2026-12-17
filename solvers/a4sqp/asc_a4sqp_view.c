/*
 * ASCEND slv_system_t construction for A4SQP problem views.
 */

#define ASC_BUILDING_INTERFACE

#include "a4sqp_view.h"

#include "asc_a4sqp_adapter.h"
#include "asc_a4sqp_internal.h"

#include <limits.h>
#include <math.h>

#include <ascend/system/relman.h>
#include <ascend/system/rel.h>
#include <ascend/system/slv_client.h>
#include <ascend/system/var.h>

static int32 a4sqp_count_rels(struct rel_relation **rels){
	int32 n = 0;
	if(rels == NULL){
		return 0;
	}
	while(rels[n] != NULL){
		++n;
	}
	return n;
}

/* Recheck active variables at every capture, including when the number
 * of variables stays the same. Only the backing arrays are reusable. */
static int a4sqp_view_prepare_native(struct A4SqpSystem *sys,
		struct var_variable **vars, struct rel_relation **rels){
	struct A4SqpView *view = &sys->view;
	var_filter_t filter;
	filter.matchbits = VAR_ACTIVE | VAR_INCIDENT | VAR_SVAR | VAR_FIXED;
	filter.matchvalue = VAR_ACTIVE | VAR_INCIDENT | VAR_SVAR;
	int32 n = 0;
	for(int32 i = 0; vars[i]; ++i){
		if(var_apply_filter(vars[i],&filter))++n;
	}
	if(sys->decomp.column && n != sys->decomp.nfree - sys->decomp.npre - sys->decomp.npost)return 1;
	if(a4sqp_view_prepare(view,n,a4sqp_count_rels(rels),1))return 1;
	view->rels = (void **)rels;
	int32 j = 0;
	for(int32 i = 0; vars[i]; ++i){
		if(var_apply_filter(vars[i],&filter))view->vars[j++] = vars[i];
	}
	view->vars[j] = NULL;

	/* Reverse AD still emits derivatives for PRE variables, since we leave
	 * the parent model's fixed flags unchanged. */
	int32 capacity = sys->decomp.column ? sys->decomp.nfree : (n > 0 ? n : 1);
	if(sys->row_capacity < capacity){
		A4SQP_FREE(sys->row_derivs);
		A4SQP_FREE(sys->row_vars);
		sys->row_capacity = 0;
		sys->row_derivs = A4SQP_NEW_ARRAY(real64,capacity);
		sys->row_vars = A4SQP_NEW_ARRAY(int32,capacity);
		if(!sys->row_derivs || !sys->row_vars)return 1;
		sys->row_capacity = capacity;
	}
	return 0;
}

static int a4sqp_map_rel_bounds(enum rel_enum relop, real64 *lower, real64 *upper){
	switch(relop){
	case e_rel_equal:
		*lower = 0.0;
		*upper = 0.0;
		return 0;
	case e_rel_less:
	case e_rel_lesseq:
		*lower = var_NO_LOWER_BOUND;
		*upper = 0.0;
		return 0;
	case e_rel_greater:
	case e_rel_greatereq:
		*lower = 0.0;
		*upper = var_NO_UPPER_BOUND;
		return 0;
	default:
		*lower = 0.0;
		*upper = 0.0;
		return 1;
	}
}

static int32 a4sqp_view_find_var_index(const struct A4SqpSystem *sys, int32 sindex){
	const struct A4SqpView *view = &sys->view;
	if(sys->decomp.column){
		return sindex >= 0 && sindex < sys->decomp.nfree ? sys->decomp.column[sindex] : -1;
	}
	int32 i;
	if(view->var_sindex == NULL)return -1;
	if(sindex >= 0 && sindex < view->n_var && view->var_sindex[sindex] == sindex){
		return sindex;
	}
	for(i = 0; i < view->n_var; ++i){
		if(view->var_sindex[i] == sindex){
			return i;
		}
	}
	return -1;
}

int32 a4sqp_view_var_col_from_var(const struct A4SqpSystem *sys, const struct var_variable *var){
	if(!sys || !var)return -1;
	int32 col = var_sindex(var);
	if(sys->decomp.column){
		/* Other real inputs have their own index space. */
		return var_flagbit(var,VAR_SVAR) ? a4sqp_view_find_var_index(sys,col) : -1;
	}
	const struct A4SqpView *view = &sys->view;
	if(col >= 0 && col < view->n_var && view->vars[col] == var)return col;
	for(int32 i = 0; i < view->n_var; ++i){
		if((struct var_variable *)view->vars[i] == var){
			return i;
		}
		if(var_instance((struct var_variable *)view->vars[i]) == var_instance(var)){
			return i;
		}
		if(view->var_mindex != NULL && view->var_mindex[i] == var_mindex(var)){
			return i;
		}
		if(view->var_sindex[i] == var_sindex(var)){
			return i;
		}
	}
	return -1;
}

static void a4sqp_view_capture_vars(struct A4SqpView *view){
	int32 i;
	for(i = 0; i < view->n_var; ++i){
		struct var_variable *var = (struct var_variable *)view->vars[i];
		view->var_mindex[i] = var_mindex(var);
		view->var_sindex[i] = var_sindex(var);
		view->var_value[i] = var_value(var);
		view->var_lower[i] = var_lower_bound(var);
		view->var_upper[i] = var_upper_bound(var);
		/* Signed ASCEND quantities (e.g. compressor work) can have negative nominals. */
		view->var_nominal[i] = fabs(var_nominal(var));
		view->var_fixed[i] = var_fixed(var);
	}
}

static void a4sqp_view_capture_rels(struct A4SqpView *view, int safe, struct rel_relation **first_error){
	int32 i;
	for(i = 0; i < view->n_rel; ++i){
		int32 calc_ok = 0;
		struct rel_relation *rel = (struct rel_relation *)view->rels[i];
		view->rel_sindex[i] = rel_sindex(rel);
		view->relop[i] = (int32)rel_relop(rel);
		view->rel_kind[i] = view->relop[i] == (int32)e_rel_equal
			? A4SQP_REL_KIND_EQUALITY
			: A4SQP_REL_KIND_INEQUALITY;
		if(a4sqp_map_rel_bounds((enum rel_enum)view->relop[i],&view->rel_lower[i],&view->rel_upper[i])){
			++view->unsupported_rels;
		}
		view->rel_nominal[i] = rel_nominal(rel);
		view->rel_residual[i] = relman_eval(rel,&calc_ok,safe);
		if(!calc_ok || !isfinite(view->rel_residual[i])){
			if(view->calc_errors == 0) *first_error = rel;
			++view->calc_errors;
		}
	}
}

static int a4sqp_view_capture_jacobian(struct A4SqpSystem *sys, int safe){
	struct A4SqpView *view = &sys->view;
	struct rel_relation **first_error = &sys->first_derivative_error;
	int32 i;
	int32 nnz = 0;
	real64 *row_derivs = sys->row_derivs;
	int32 *row_vars = sys->row_vars;
	var_filter_t vfilter;
	if(view->n_rel <= 0)return 0;

	vfilter.matchbits = VAR_ACTIVE | VAR_INCIDENT | VAR_SVAR | VAR_FIXED;
	vfilter.matchvalue = VAR_ACTIVE | VAR_INCIDENT | VAR_SVAR;
	view->jac_row_start[0] = 0;

	/* relman_diff2_rev emits every filtered incidence, including numerical
	 * zeros. Size the rows without running reverse AD just to count them. */
	for(i = 0; i < view->n_rel; ++i){
		int32 mapped_count = 0;
		struct rel_relation *rel = (struct rel_relation *)view->rels[i];
		const struct var_variable **vars = rel_incidence_list(rel);
		int32 len = rel_n_incidences(rel);
		for(int32 j = 0; j < len; ++j){
			if(var_apply_filter(vars[j],&vfilter)
				&& a4sqp_view_find_var_index(sys,var_sindex(vars[j])) >= 0){
				++mapped_count;
			}
		}
		if(mapped_count > view->jac_max_row_nnz){
			view->jac_max_row_nnz = mapped_count;
		}
		if(mapped_count > INT_MAX - nnz){
			return 1;
		}
		nnz += mapped_count;
		view->jac_row_start[i + 1] = nnz;
	}

	if(a4sqp_view_prepare_jacobian(view,nnz))return 1;
	if(view->jac_nnz > 0){
		nnz = 0;
		for(i = 0; i < view->n_rel; ++i){
			int32 j;
			int32 count = 0;
			if(sys->decomp.column && view->jac_row_start[i] == view->jac_row_start[i+1])continue;
			struct rel_relation *rel = (struct rel_relation *)view->rels[i];
			int err = relman_diff2_rev(rel,&vfilter,row_derivs,row_vars,&count,safe);
			for(j = 0; !err && j < count; ++j){
				int32 col = a4sqp_view_find_var_index(sys,row_vars[j]);
				if(col < 0) continue;
				if(nnz >= view->jac_row_start[i+1] || !isfinite(row_derivs[j])){
					err = 1;
					break;
				}
				view->jac_col_sindex[nnz] = row_vars[j];
				view->jac_col_index[nnz] = col;
				view->jac_value[nnz++] = row_derivs[j];
			}
			if(err || nnz != view->jac_row_start[i+1]){
				*first_error = rel;
				++view->derivative_errors;
				break;
			}
		}
	}
	if(view->derivative_errors){
		/* Scaling also reads these ranges. Hide any partially filled rows. */
		a4sqp_view_prepare_jacobian(view,0);
		view->jac_max_row_nnz = 0;
		for(i = 0; i <= view->n_rel; ++i) view->jac_row_start[i] = 0;
	}

	return 0;
}

static void a4sqp_view_capture_objective(struct A4SqpView *view, int safe){
	if(!view->obj)return;
	int32 calc_ok = 0;
	view->obj_direction = relman_obj_direction(view->obj);
	real64 sign = view->obj_direction > 0 ? -1.0 : 1.0;
	view->obj_value = sign * relman_eval(view->obj,&calc_ok,safe);
	if(!calc_ok || !isfinite(view->obj_value))++view->obj_calc_errors;
}

static void a4sqp_view_capture_gradient(struct A4SqpSystem *sys, int safe){
	struct A4SqpView *view = &sys->view;
	int32 i;
	int32 count = 0;
	real64 obj_sign = view->obj_direction > 0 ? -1.0 : 1.0;
	real64 *derivs = sys->row_derivs;
	int32 *vars = sys->row_vars;
	var_filter_t vfilter;

	if(view->n_var > 0){
		for(i = 0; i < view->n_var; ++i){
			view->obj_gradient[i] = 0.0;
			view->scaled_obj_gradient[i] = 0.0;
		}
	}
	if(!view->obj || view->obj_calc_errors || !view->n_var)return;

	vfilter.matchbits = VAR_ACTIVE | VAR_INCIDENT | VAR_SVAR | VAR_FIXED;
	vfilter.matchvalue = VAR_ACTIVE | VAR_INCIDENT | VAR_SVAR;
	if(relman_diff2_rev((struct rel_relation *)view->obj,&vfilter,derivs,vars,&count,safe)){
		++view->obj_derivative_errors;
		return;
	}

	for(i = 0; i < count; ++i){
		int32 col = a4sqp_view_find_var_index(sys,vars[i]);
		if(col >= 0){
			if(!isfinite(derivs[i])){
				++view->obj_derivative_errors;
				break;
			}
			view->obj_gradient[col] = obj_sign * derivs[i];
		}
	}
}

int a4sqp_view_capture_values(struct A4SqpSystem *sys, slv_system_t server, int safe){
	struct var_variable **vars;
	if(sys == NULL || server == NULL){
		return 1;
	}

	struct A4SqpView *view = &sys->view;
	sys->first_value_error = sys->first_derivative_error = NULL;
	vars = sys->decomp.vars ? sys->decomp.vars : slv_get_solvers_var_list(server);
	struct rel_relation **rels = sys->decomp.rels ? sys->decomp.rels : slv_get_solvers_rel_list(server);
	if(!vars || !rels || a4sqp_view_prepare_native(sys,vars,rels)){
		a4sqp_view_destroy(view);
		return 1;
	}
	view->obj = (void *)slv_get_obj_relation(server);
	a4sqp_view_capture_vars(view);
	a4sqp_view_capture_rels(view,safe,&sys->first_value_error);
	a4sqp_view_capture_objective(view,safe);
	return 0;
}

int a4sqp_view_capture_derivatives(struct A4SqpSystem *sys, int safe){
	if(a4sqp_view_capture_jacobian(sys,safe)){
		a4sqp_view_destroy(&sys->view);
		return 1;
	}
	a4sqp_view_capture_gradient(sys,safe);
	return 0;
}
