/*
 * A4SQP solver registration and minimal lifecycle.
 */

#define ASC_BUILDING_INTERFACE

#include "asc_a4sqp.h"

#include "asc_a4sqp_adapter.h"
#include "a4sqp_c.h"
#include "a4sqp_fit.h"
#include "a4sqp_core.h"
#include "asc_a4sqp_diag.h"
#include "a4sqp_hessian.h"
#include "a4sqp_lsq.h"
#include "a4sqp_scale.h"
#include "asc_a4sqp_internal.h"
#include "asc_a4sqp_report.h"

#include <math.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ascend/compiler/relation_util.h>
#include <ascend/compiler/relation.h>
#include <ascend/compiler/safe.h>
#include <ascend/compiler/mathinst.h>
#include <ascend/general/ascMalloc.h>
#include <ascend/general/ltmatrix.h>
#include <ascend/general/mem.h>
#include <ascend/solver/solver.h>
#include <ascend/system/relman.h>
#include <ascend/system/lsq.h>
#include <ascend/system/slv_common.h>
#include <ascend/system/slv_param.h>
#include <ascend/system/slv_stdcalls.h>
#include <ascend/system/var.h>
#include <ascend/utilities/error.h>

#ifdef A4SQP_DEBUG
# define MSG CONSOLE_DEBUG
#else
# define MSG(...)
#endif

static void a4sqp_x_destroy(struct A4SqpSystem *sys);
static int a4sqp_x_sync_from_view(struct A4SqpSystem *sys);
static int a4sqp_x_push_to_ascend(struct A4SqpSystem *sys, const real64 *x);
static void asc_a4sqp_apply_solve_stats(
	struct A4SqpSystem *sys,
	const struct A4SqpSolveStats *stats
);
static void a4sqp_init_status(struct A4SqpSystem *sys){
	if(sys == NULL){
		return;
	}
	memset(&sys->status,0,sizeof(sys->status));
	sys->status.kind = SLV_STATUS_NLP;
	sys->status.ok = TRUE;
	sys->status.calc_ok = TRUE;
	sys->status.ready_to_solve = FALSE;
	sys->status.converged = FALSE;
	sys->status.iteration = 0;
	sys->status.cpu_elapsed = 0.0;
	sys->last_merit_after = 0.0;
	sys->last_predicted_reduction = 0.0;
	sys->last_violation_sum = 0.0;
	sys->last_violation_max = 0.0;
	sys->last_dual_infeasibility = 0.0;
	sys->last_complementarity = 0.0;
	sys->last_kkt_error = 0.0;
	sys->last_regularization_size = 0.0;
	sys->last_alpha = 0.0;
	sys->last_step_norm = 0.0;
	sys->trust_radius = 0.0;
	sys->last_trust_ratio = 0.0;
	sys->worst_violation_rel = -1;
	memset(&sys->bound_stats,0,sizeof(sys->bound_stats));
	sys->bound_stats.worst_index = -1;
	memset(&sys->rel_stats,0,sizeof(sys->rel_stats));
	sys->last_phase = A4SQP_CORE_PHASE_REGULAR;
	sys->phase_switches = 0;
	sys->regular_iterations = 0;
	sys->restoration_iterations = 0;
	sys->restoration_entries = 0;
	sys->restoration_exits = 0;
	sys->restoration_handoffs = 0;
}

static void a4sqp_x_destroy(struct A4SqpSystem *sys){
	if(sys == NULL){
		return;
	}
	ASC_FREE(sys->x);
	sys->x = NULL;
	sys->x_n = 0;
}

static int a4sqp_x_sync_from_view(struct A4SqpSystem *sys){
	int32 i;
	if(sys == NULL){
		return 1;
	}
	if(sys->x_n != sys->view.n_var || (sys->view.n_var > 0 && sys->x == NULL)){
		a4sqp_x_destroy(sys);
		if(sys->view.n_var > 0){
			sys->x = ASC_NEW_ARRAY_OR_NULL(real64,sys->view.n_var);
			if(sys->x == NULL){
				return 1;
			}
		}
		sys->x_n = sys->view.n_var;
	}
	for(i = 0; i < sys->view.n_var; ++i){
		sys->x[i] = sys->view.var_value[i];
	}
	return 0;
}

static int a4sqp_x_push_to_ascend(struct A4SqpSystem *sys, const real64 *x){
	int32 i;
	if(sys == NULL || x == NULL || sys->view.vars == NULL || sys->view.n_var != sys->x_n){
		return 1;
	}
	/* A probe can pass a temporary vector. The SQP core owns sys->x during
	 * the solve and decides which trial becomes the next iterate. */
	for(i = 0; i < sys->view.n_var; ++i){
		var_set_value((struct var_variable *)sys->view.vars[i],x[i]);
	}
	return 0;
}

static void a4sqp_spoof_block_status(struct A4SqpSystem *sys){
	struct slv__block_status_structure *block;
	int32 size;
	if(sys == NULL){
		return;
	}
	block = &sys->status.block;
	size = sys->view.n_var > 0 ? sys->view.n_var : 0;
	block->number_of = 1;
	block->current_block = 0;
	block->current_reordered_block = 0;
	block->current_size = size;
	block->previous_total_size = 0;
	block->previous_total_size_vars = 0;
	block->iteration = sys->status.iteration;
	block->funcs = 0;
	block->jacs = 0;
	block->cpu_elapsed = sys->status.cpu_elapsed;
	block->functime = 0.0;
	block->jactime = 0.0;
	block->residual = sys->last_violation_max;
}

static void asc_a4sqp_model_defaults(struct A4SqpSystem *sys);

static SlvClientToken a4sqp_create(slv_system_t server, int *statusindex){
	struct A4SqpSystem *sys;

	sys = ASC_NEW_CLEAR(struct A4SqpSystem);
	if(sys == NULL){
		if(statusindex != NULL){
			*statusindex = 1;
		}
		return NULL;
	}

	sys->server = server;
	sys->params.parms = sys->param_data;
	sys->params.dynamic_parms = 0;
	a4sqp_get_default_parameters(server,(SlvClientToken)sys,&sys->params);
	asc_a4sqp_model_defaults(sys);
	if(statusindex != NULL){
		sys->params.whose = *statusindex;
	}

	a4sqp_view_init(&sys->view);
	a4sqp_init_status(sys);

	if(statusindex != NULL){
		*statusindex = 0;
	}
	
	MSG("System created");

	return (SlvClientToken)sys;
}

static int a4sqp_destroy(slv_system_t server, SlvClientToken asys){
	struct A4SqpSystem *sys = (struct A4SqpSystem *)asys;
	(void)server;

	if(sys == NULL){
		return 0;
	}

	a4sqp_view_destroy(&sys->view);
	asc_a4sqp_clear_decomp(&sys->decomp);
	A4SQP_FREE(sys->row_derivs);
	A4SQP_FREE(sys->row_vars);
	a4sqp_x_destroy(sys);
	ASC_FREE(sys->start_nominals);
	slv_destroy_parms(&sys->params);
	ascfree(sys);
	
	MSG("System destroyed");
	
	return 0;
}

static int a4sqp_eligible(slv_system_t server){
	(void)server;
	return 1;
}

static void a4sqp_get_parameters(slv_system_t server, SlvClientToken asys, slv_parameters_t *parameters){
	struct A4SqpSystem *sys = (struct A4SqpSystem *)asys;
	(void)server;
	if(sys == NULL || parameters == NULL){
		return;
	}
	mem_copy_cast(&sys->params,parameters,sizeof(slv_parameters_t));
}

static void a4sqp_set_parameters(slv_system_t server, SlvClientToken asys, slv_parameters_t *parameters){
	struct A4SqpSystem *sys = (struct A4SqpSystem *)asys;
	(void)server;
	if(sys == NULL || parameters == NULL){
		return;
	}
	if(parameters->whose == A4SQP_SOLVER_NUMBER){
		mem_copy_cast(parameters,&sys->params,sizeof(slv_parameters_t));
	}
}

static int a4sqp_get_status(slv_system_t server, SlvClientToken asys, slv_status_t *status){
	struct A4SqpSystem *sys = (struct A4SqpSystem *)asys;
	(void)server;
	if(sys == NULL || status == NULL){
		return 1;
	}
	mem_copy_cast(&sys->status,status,sizeof(slv_status_t));
	return 0;
}

static void a4sqp_update_metrics(struct A4SqpSystem *sys){
	struct A4SqpKktResidual kkt;
	real64 feas_tol;
	if(sys == NULL){
		return;
	}
	sys->last_violation_sum = a4sqp_core_view_violation(
		&sys->view,
		&sys->last_violation_max,
		&sys->worst_violation_rel
	);
	feas_tol = SLV_PARAM_REAL(&sys->params,A4SQP_PARAM_FEAS_TOL);
	a4sqp_core_kkt_error(
		&sys->view,
		sys->view.obj != NULL,
		NULL,
		feas_tol,
		&kkt
	);
	(void)a4sqp_core_bound_stats(
		&sys->view,
		sys->view.obj != NULL,
		NULL,
		kkt.lambda_sign != 0 ? (real64)kkt.lambda_sign : -1.0,
		feas_tol,
		&sys->bound_stats
	);
	(void)a4sqp_core_rel_stats(
		&sys->view,
		feas_tol,
		fmax(10.0 * feas_tol,1e-8),
		&sys->rel_stats
	);
	a4sqp_spoof_block_status(sys);
}

struct A4SqpAscendProblemCtx {
	slv_system_t server;
	struct A4SqpSystem *sys;
	A4SqpProblem problem;
	int derivatives_pending;
	int32 *hessian_positions;
	struct A4SqpColoring coloring;
};

static int asc_a4sqp_view_matches_x(const struct A4SqpSystem *sys, A4SqpIndex n, const A4SqpNumber *x){
	int32 i;
	if(sys == NULL || x == NULL || n != sys->view.n_var || sys->view.var_value == NULL){
		return 0;
	}
	for(i = 0; i < sys->view.n_var; ++i){
		if(sys->view.var_value[i] != x[i]){
			return 0;
		}
	}
	return 1;
}

static int asc_a4sqp_refresh_view(
	struct A4SqpAscendProblemCtx *ctx,
	A4SqpIndex n,
	const A4SqpNumber *x,
	A4SqpBool new_x,
	int derivatives
){
	struct A4SqpSystem *sys;
	if(ctx == NULL || ctx->sys == NULL || x == NULL){
		return 1;
	}
	sys = ctx->sys;
	if(new_x || !asc_a4sqp_view_matches_x(sys,n,x)){
		if(n != sys->x_n || a4sqp_x_push_to_ascend(sys,x))return 1;
		if(a4sqp_view_capture_values(sys,ctx->server,SLV_PARAM_BOOL(&sys->params,A4SQP_PARAM_SAFE_CALC)))return 1;
		ctx->derivatives_pending = 1;
	}
	if(derivatives && ctx->derivatives_pending){
		if(asc_a4sqp_complete_view(sys))return 1;
		ctx->derivatives_pending = 0;
		a4sqp_update_metrics(sys);
	}
	return 0;
}

static A4SqpBool asc_a4sqp_eval_f(
	A4SqpIndex n,
	A4SqpNumber *x,
	A4SqpBool new_x,
	A4SqpNumber *obj_value,
	A4SqpUserDataPtr user_data
){
	struct A4SqpAscendProblemCtx *ctx = (struct A4SqpAscendProblemCtx *)user_data;
	if(ctx == NULL || ctx->sys == NULL || obj_value == NULL){
		return A4SQP_FALSE;
	}
	if(asc_a4sqp_refresh_view(ctx,n,x,new_x,0) || ctx->sys->view.obj_calc_errors){
		return A4SQP_FALSE;
	}
	*obj_value = ctx->sys->view.obj != NULL ? ctx->sys->view.obj_value : 0.0;
	return A4SQP_TRUE;
}

static A4SqpBool asc_a4sqp_eval_grad_f(
	A4SqpIndex n,
	A4SqpNumber *x,
	A4SqpBool new_x,
	A4SqpNumber *grad_f,
	A4SqpUserDataPtr user_data
){
	struct A4SqpAscendProblemCtx *ctx = (struct A4SqpAscendProblemCtx *)user_data;
	int32 i;
	if(ctx == NULL || ctx->sys == NULL || grad_f == NULL){
		return A4SQP_FALSE;
	}
	if(asc_a4sqp_refresh_view(ctx,n,x,new_x,1) || ctx->sys->view.obj_calc_errors
		|| ctx->sys->view.obj_derivative_errors){
		return A4SQP_FALSE;
	}
	for(i = 0; i < ctx->sys->view.n_var; ++i){
		grad_f[i] = ctx->sys->view.obj_gradient != NULL ? ctx->sys->view.obj_gradient[i] : 0.0;
	}
	return A4SQP_TRUE;
}

static A4SqpBool asc_a4sqp_eval_g(
	A4SqpIndex n,
	A4SqpNumber *x,
	A4SqpBool new_x,
	A4SqpIndex m,
	A4SqpNumber *g,
	A4SqpUserDataPtr user_data
){
	struct A4SqpAscendProblemCtx *ctx = (struct A4SqpAscendProblemCtx *)user_data;
	int32 i;
	if(ctx == NULL || ctx->sys == NULL || g == NULL){
		return A4SQP_FALSE;
	}
	if(asc_a4sqp_refresh_view(ctx,n,x,new_x,0) || m != ctx->sys->view.n_rel || ctx->sys->view.calc_errors){
		return A4SQP_FALSE;
	}
	for(i = 0; i < ctx->sys->view.n_rel; ++i){
		g[i] = ctx->sys->view.rel_residual[i];
	}
	return A4SQP_TRUE;
}

static A4SqpBool asc_a4sqp_eval_jac_g(
	A4SqpIndex n,
	A4SqpNumber *x,
	A4SqpBool new_x,
	A4SqpIndex m,
	A4SqpIndex nele_jac,
	A4SqpIndex *iRow,
	A4SqpIndex *jCol,
	A4SqpNumber *values,
	A4SqpUserDataPtr user_data
){
	struct A4SqpAscendProblemCtx *ctx = (struct A4SqpAscendProblemCtx *)user_data;
	struct A4SqpSystem *sys;
	int32 row;
	int32 k;
	if(ctx == NULL || ctx->sys == NULL){
		return A4SQP_FALSE;
	}
	sys = ctx->sys;
	/* Without an objective the structure request is the first derivative
	 * request. A standalone probe can also ask for the existing pattern. */
	if((values || ctx->derivatives_pending) && asc_a4sqp_refresh_view(ctx,n,x,new_x,1)){
		return A4SQP_FALSE;
	}
	if(sys->view.derivative_errors || m != sys->view.n_rel || nele_jac != sys->view.jac_nnz){
		return A4SQP_FALSE;
	}
	for(row = 0; row < sys->view.n_rel; ++row){
		for(k = sys->view.jac_row_start[row]; k < sys->view.jac_row_start[row + 1]; ++k){
			if(iRow != NULL){
				iRow[k] = row;
			}
			if(jCol != NULL){
				jCol[k] = sys->view.jac_col_index[k];
			}
			if(values != NULL){
				values[k] = sys->view.jac_value[k];
			}
		}
	}
	return A4SQP_TRUE;
}

/* Match the infix tree to solver incidences before inspecting its structure
 * or building reverse AD tapes. A blackbox can still supply a Jacobian. */
static const struct relation *asc_a4sqp_token_relation(struct rel_relation *rel){
	enum Expr_enum type;
	const struct relation *r = GetInstanceRelation(rel_instance(rel),&type);
	if(!r || type != e_token || NumberVariables(r) != (unsigned long)rel_n_incidences(rel))return NULL;
	return r;
}

/* Recognise u*v = 0 on two distinct, free, nonnegative solver variables.
 * A zero residual and a vanishing partial at one point are insufficient. */
static int asc_a4sqp_product_equality(struct rel_relation *row){
	if(rel_n_incidences(row) != 2 || !rel_active(row) || !rel_equality(row) || !rel_included(row))return 0;
	const struct relation *r = asc_a4sqp_token_relation(row);
	if(!r)return 0;
	const struct relation_term *product = Infix_LhsSide(r), *zero = Infix_RhsSide(r);
	if(!product || !zero)return 0;
	if(RelationTermType(zero) == e_times){
		product = zero;
		zero = Infix_LhsSide(r);
	}
	if(RelationTermType(product) != e_times || RelationTermType(TermBinLeft(product)) != e_var
		|| RelationTermType(TermBinRight(product)) != e_var)return 0;
	if(RelationTermType(zero) != e_zero
		&& !(RelationTermType(zero) == e_int && TermInteger(zero) == 0)
		&& !(RelationTermType(zero) == e_real && TermReal(zero) == 0.0))return 0;
	struct var_variable **vars = rel_incidence_list_to_modify(row);
	for(int i = 0; i < 2; ++i){
		if(!var_flagbit(vars[i],VAR_SVAR) || !var_active(vars[i]) || var_fixed(vars[i])
			|| var_lower_bound(vars[i]) != 0.0)return 0;
	}
	return vars[0] != vars[1];
}

static int asc_a4sqp_affine_residual(const struct relation_term *term, double weight, void *data){
	const unsigned char mask[] = {0,1};
	(void)weight;
	(void)data;
	return !RelationTermIsAffineInVariables(term,mask,sizeof(mask));
}

/* Set ordinary, editable starting values when the solver is selected.
 * Later METHOD and GUI choices survive presolves and EXPAND retries. */
static void asc_a4sqp_model_defaults(struct A4SqpSystem *sys){
	struct rel_relation *obj = sys->server ? slv_get_obj_relation(sys->server) : NULL;
	if(!obj)return;
	struct rel_relation **rows = slv_get_solvers_rel_list(sys->server);
	for(int32 i = 0; rows && rows[i]; ++i){
		if(!asc_a4sqp_product_equality(rows[i]))continue;
		SLV_PARAM_BOOL(&sys->params,A4SQP_PARAM_SECOND_ORDER_CORRECTION) = TRUE;
		SLV_PARAM_INT(&sys->params,A4SQP_PARAM_SOC_MAX_ITER) = 8;
		/* A single-variable quadratic target costs one Hessian entry.
		 * Constraint rows can still be blackboxes. */
		if(rel_n_incidences(obj) == 1 && RelationAnalyzeLeastSquaresObjectiveWithResiduals(
			asc_a4sqp_token_relation(obj),NULL,asc_a4sqp_affine_residual,NULL)){
			slv_set_char_parameter(&SLV_PARAM_CHAR(&sys->params,A4SQP_PARAM_HESS_MODE),"EXACT_OBJ");
		}
		return;
	}
}

/* Check only the rows that can contribute to the requested Hessian, after
 * PRE. Leaving eval_h unset makes the C interface resolve AUTO to BFGS. */
static struct rel_relation *asc_a4sqp_unsupported_hessian(const struct A4SqpView *view, const char *mode){
	if(!asc_a4sqp_token_relation(view->obj))return view->obj;
	if(strcmp(mode,"EXACT_OBJ") != 0){
		for(int32 i = 0; i < view->n_rel; ++i){
			struct rel_relation *rel = view->rels[i];
			if(rel_n_incidences(rel) > 0 && !asc_a4sqp_token_relation(rel))return rel;
		}
	}
	return NULL;
}

static int asc_a4sqp_eval_relation_hessian_entries(
	void *vctx,
	int32 relation_index,
	void *entry_ctx,
	A4SqpHessianEntryFn entry
){
	struct A4SqpAscendProblemCtx *ctx = vctx;
	struct A4SqpSystem *sys = ctx ? ctx->sys : NULL;
	struct rel_relation *rel;
	const struct var_variable **incidence;
	real64 *row2nd = NULL;
	real64 sign = 1.0;
	int32 len;
	int32 i;
	int32 j;
	int safe;
	if(sys == NULL || entry == NULL){
		return 1;
	}
	if(relation_index < 0){
		rel = (struct rel_relation *)sys->view.obj;
		if(sys->view.obj_direction > 0){
			sign = -1.0;
		}
	}else if(relation_index < sys->view.n_rel){
		rel = (struct rel_relation *)sys->view.rels[relation_index];
	}else{
		return 1;
	}
	if(rel == NULL){
		return 0;
	}
	len = rel_n_incidences(rel);
	if(len <= 0){
		return 0;
	}
	incidence = (const struct var_variable **)rel_incidence_list(rel);
	if(incidence == NULL){
		return 1;
	}
	const struct relation *r = asc_a4sqp_token_relation(rel);
	if(!r)return 1;
	/* Reuse a single reverse AD tape within this relation evaluation.
	 * Try compressed products before falling back to lower-triangle rows. */
	enum safe_err serr = safe_ok;
	double residual;
	Element *tape = NULL;
	row2nd = A4SQP_NEW_ARRAY(real64,len);
	int32 *columns = A4SQP_NEW_ARRAY(int32,len);
	int status = 1;
	if(!row2nd || !columns)goto cleanup;
	for(i = 0; i < len; ++i)columns[i] = a4sqp_view_var_col_from_var(sys,incidence[i]);
	safe = SLV_PARAM_BOOL(&sys->params,A4SQP_PARAM_SAFE_CALC);
	tape = safe ? RelationEvaluateResidualGradientRevSafe(r,&residual,NULL,1,&serr)
		: RelationEvaluateResidualGradientRev(r,&residual,NULL,1);
	if(!tape || serr != safe_ok)goto cleanup;
	int colored = asc_a4sqp_colored_hessian(&ctx->coloring,r,tape,columns,len,safe,sign,
		row2nd,entry,entry_ctx);
	if(colored >= 0){
		if(!colored)++sys->colored_evaluations;
		status = colored;
		goto cleanup;
	}
	for(i = 0; i < len; ++i){
		int32 row = columns[i];
		if(row < 0 || row >= sys->view.n_var)continue;
		if(safe){
			if(RelationEvaluateSecondDerivSafe(r,row2nd,i,1,tape,&serr) || serr != safe_ok)goto cleanup;
		}else if(RelationEvaluateSecondDeriv(r,row2nd,i,1,tape)){
			goto cleanup;
		}
		for(j = 0; j <= i; ++j){
			int32 col = columns[j];
			real64 value;
			if(col < 0 || col >= sys->view.n_var || row2nd[j] == 0.0){
				continue;
			}
			value = sign * row2nd[j];
			if(entry(entry_ctx,row,col,value)){
				goto cleanup;
			}
		}
	}
	status = 0;
cleanup:
	if(serr != safe_ok)safe_error_to_stderr(&serr);
	RelationFreeADTape(tape);
	A4SQP_FREE(columns);
	A4SQP_FREE(row2nd);
	return status;
}

static A4SqpBool asc_a4sqp_eval_h(
	A4SqpIndex n,
	A4SqpNumber *x,
	A4SqpBool new_x,
	A4SqpNumber obj_factor,
	A4SqpIndex m,
	A4SqpNumber *lambda,
	A4SqpBool new_lambda,
	A4SqpIndex nele_hess,
	A4SqpIndex *iRow,
	A4SqpIndex *jCol,
	A4SqpNumber *values,
	A4SqpUserDataPtr user_data
){
	struct A4SqpAscendProblemCtx *ctx = (struct A4SqpAscendProblemCtx *)user_data;
	(void)new_lambda;
	if(ctx == NULL || ctx->sys == NULL || nele_hess < 0 || n != ctx->sys->view.n_var || nele_hess != ctx->sys->hessian_nnz){
		return A4SQP_FALSE;
	}
	if(values == NULL){
		if(!iRow || !jCol)return A4SQP_FALSE;
		if(ctx->hessian_positions){
			asc_a4sqp_hessian_coordinates(n,nele_hess,ctx->hessian_positions,iRow,jCol);
		}else if(a4sqp_hessian_lower_triangle_structure(n,iRow,jCol)){
			return A4SQP_FALSE;
		}
		return A4SQP_TRUE;
	}
	if(asc_a4sqp_refresh_view(ctx,n,x,new_x,0) || m != ctx->sys->view.n_rel){
		return A4SQP_FALSE;
	}
	return a4sqp_hessian_build_lower_from_relations(
		n,
		m,
		obj_factor,
		lambda,
		asc_a4sqp_eval_relation_hessian_entries,
		ctx,
		nele_hess,ctx->hessian_positions,
		values
	) ? A4SQP_FALSE : A4SQP_TRUE;
}

static A4SqpBool asc_a4sqp_intermediate_cb(
	A4SqpIndex alg_mod,
	A4SqpIndex iter_count,
	A4SqpNumber obj_value,
	A4SqpNumber inf_pr,
	A4SqpNumber inf_du,
	A4SqpNumber mu,
	A4SqpNumber d_norm,
	A4SqpNumber regularization_size,
	A4SqpNumber alpha_du,
	A4SqpNumber alpha_pr,
	A4SqpIndex ls_trials,
	A4SqpUserDataPtr user_data
){
	struct A4SqpAscendProblemCtx *ctx = (struct A4SqpAscendProblemCtx *)user_data;
	(void)inf_du;
	(void)mu;
	(void)regularization_size;
	(void)alpha_du;
	(void)ls_trials;
	if(ctx == NULL || ctx->sys == NULL){
		return A4SQP_FALSE;
	}
	ctx->sys->status.iteration = iter_count;
	ctx->sys->last_phase = alg_mod == A4SqpRestorationPhaseMode
		? A4SQP_CORE_PHASE_RESTORATION
		: A4SQP_CORE_PHASE_REGULAR;
	ctx->sys->last_violation_max = inf_pr;
	ctx->sys->last_dual_infeasibility = inf_du;
	ctx->sys->last_complementarity = mu;
	ctx->sys->last_kkt_error = inf_pr;
	ctx->sys->bound_stats.stationarity_inf = inf_du;
	ctx->sys->bound_stats.worst_index = -1;
	if(ctx->sys->last_dual_infeasibility > ctx->sys->last_kkt_error){
		ctx->sys->last_kkt_error = ctx->sys->last_dual_infeasibility;
	}
	if(ctx->sys->last_complementarity > ctx->sys->last_kkt_error){
		ctx->sys->last_kkt_error = ctx->sys->last_complementarity;
	}
	ctx->sys->last_step_norm = d_norm;
	ctx->sys->last_regularization_size = regularization_size;
	ctx->sys->last_alpha = alpha_pr;
	if(isfinite(obj_value)){
		ctx->sys->view.obj_value = obj_value;
	}
	if(ctx->problem != NULL){
		struct A4SqpSolveStats stats;
		memset(&stats,0,sizeof(stats));
		if(GetA4SqpSolveStatistics(ctx->problem,&stats)){
			asc_a4sqp_apply_solve_stats(ctx->sys,&stats);
		}
	}
	{
		real64 feas_tol = SLV_PARAM_REAL(&ctx->sys->params,A4SQP_PARAM_FEAS_TOL);
		(void)a4sqp_core_rel_stats(
			&ctx->sys->view,
			feas_tol,
			fmax(10.0 * feas_tol,1e-8),
			&ctx->sys->rel_stats
		);
	}
	if(SLV_PARAM_BOOL(&ctx->sys->params,A4SQP_PARAM_PROGRESS_CALLBACKS)){
		asc_a4sqp_report_iteration(ctx->sys);
	}
	return A4SQP_TRUE;
}

static int asc_a4sqp_set_core_options(A4SqpProblem problem, struct A4SqpSystem *sys){
	A4SqpIndex i;
	A4SqpIndex count;
	if(problem == NULL || sys == NULL){
		return 1;
	}
	count = GetA4SqpOptionCount();
	if(A4SQP_PARAM_CORE_BASE + count != A4SQP_PARAM_COUNT){
		return 1;
	}
	for(i = 0; i < count; ++i){
		struct A4SqpOptionInfo info;
		int pindex = A4SQP_PARAM_CORE_BASE + i;
		A4SqpBool ok = A4SQP_FALSE;
		if(!GetA4SqpOptionInfo(i,&info)){
			return 1;
		}
		/* The adapter passes the resolved presolve scales to the core. */
		if(!info.problem_option || pindex == A4SQP_PARAM_VARIABLE_SCALE_PRIORITY){
			continue;
		}
		switch(info.type){
		case A4SqpOptionInteger:
			ok = AddA4SqpIntOption(problem,(char *)info.keyword,SLV_PARAM_INT(&sys->params,pindex));
			break;
		case A4SqpOptionBool:
			ok = AddA4SqpIntOption(problem,(char *)info.keyword,SLV_PARAM_BOOL(&sys->params,pindex));
			break;
		case A4SqpOptionNumber:
			ok = AddA4SqpNumOption(problem,(char *)info.keyword,SLV_PARAM_REAL(&sys->params,pindex));
			break;
		case A4SqpOptionString:
			ok = AddA4SqpStrOption(problem,(char *)info.keyword,SLV_PARAM_CHAR(&sys->params,pindex));
			break;
		default:
			return 1;
		}
		if(!ok){
			ERROR_REPORTER_HERE(ASC_PROG_ERR,"A4SQP rejected solver option %s.",info.keyword);
			return 1;
		}
	}
	return 0;
}

static void asc_a4sqp_apply_solve_stats(
	struct A4SqpSystem *sys,
	const struct A4SqpSolveStats *stats
){
	if(sys == NULL || stats == NULL){
		return;
	}
	/* Each expanded OPT gets a fresh core problem. Keep the iteration
	 * counter cumulative across the returned attempts of all passes. */
	sys->status.iteration = stats->iterations > INT_MAX - sys->decomp.prior_iterations
		? INT_MAX : sys->decomp.prior_iterations + stats->iterations;
	sys->last_phase = stats->algorithm_mode == A4SqpRestorationPhaseMode
		? A4SQP_CORE_PHASE_RESTORATION
		: A4SQP_CORE_PHASE_REGULAR;
	sys->phase_switches = stats->mode_switches;
	sys->regular_iterations = stats->regular_iterations;
	sys->restoration_iterations = stats->restoration_iterations;
	sys->restoration_entries = stats->restoration_entries;
	sys->restoration_exits = stats->restoration_exits;
	sys->restoration_handoffs = stats->restoration_handoffs;
	sys->last_merit_after = stats->merit_after;
	sys->last_predicted_reduction = stats->predicted_reduction;
	sys->last_alpha = stats->alpha;
	sys->last_trust_ratio = stats->trust_ratio;
	sys->last_violation_sum = stats->max_constraint_violation_sum;
	sys->last_violation_max = stats->max_constraint_violation;
	sys->last_dual_infeasibility = stats->dual_infeasibility_inf;
	sys->last_complementarity = stats->complementarity_inf;
	sys->last_kkt_error = stats->kkt_error;
	sys->last_step_norm = stats->final_step_norm;
	sys->trust_radius = stats->final_trust_radius;
	sys->last_regularization_size = stats->regularization_size;
	{
		real64 feas_tol = SLV_PARAM_REAL(&sys->params,A4SQP_PARAM_FEAS_TOL);
		(void)a4sqp_core_rel_stats(
			&sys->view,
			feas_tol,
			fmax(10.0 * feas_tol,1e-8),
			&sys->rel_stats
		);
	}
}

struct A4SqpAscendLsqCtx {
	slv_system_t server;
	struct A4SqpSystem *sys;
	const struct system_lsq_view *lsq;
	const int *projected_sindex;
	unsigned long nprojected;
	real64 objective_factor;
};

static int asc_a4sqp_lsq_col_from_sindex(const struct A4SqpView *view, int sindex){
	int32 i;
	if(view == NULL || view->var_sindex == NULL){
		return -1;
	}
	for(i = 0; i < view->n_var; ++i){
		if(view->var_sindex[i] == sindex){
			return i;
		}
	}
	return -1;
}

static int asc_a4sqp_lsq_projected_index(const int *projected_sindex, unsigned long nprojected, int sindex){
	unsigned long i;
	if(projected_sindex == NULL){
		return -1;
	}
	for(i = 0; i < nprojected; ++i){
		if(projected_sindex[i] == sindex){
			return (int)i;
		}
	}
	return -1;
}

static int asc_a4sqp_lsq_is_bounded_col(const struct A4SqpSystem *sys, int col){
	real64 lower;
	real64 upper;
	int no_lower;
	int no_upper;
	if(sys == NULL || col < 0 || col >= sys->view.n_var){
		return 1;
	}
	lower = sys->view.var_lower != NULL ? sys->view.var_lower[col] : A4SQP_NO_LOWER_BOUND;
	upper = sys->view.var_upper != NULL ? sys->view.var_upper[col] : A4SQP_NO_UPPER_BOUND;
	no_lower = a4sqp_lsq_is_no_lower(lower);
	no_upper = a4sqp_lsq_is_no_upper(upper);
	return !no_lower || !no_upper;
}

static void asc_a4sqp_lsq_report_bounded_variable(
	struct A4SqpSystem *sys,
	const char *mode_name,
	int col,
	const char *action
){
	char message[512];
	char *name = NULL;
	real64 lower;
	real64 upper;
	if(sys == NULL){
		return;
	}
	lower = (col >= 0 && col < sys->view.n_var && sys->view.var_lower != NULL)
		? sys->view.var_lower[col]
		: A4SQP_NO_LOWER_BOUND;
	upper = (col >= 0 && col < sys->view.n_var && sys->view.var_upper != NULL)
		? sys->view.var_upper[col]
		: A4SQP_NO_UPPER_BOUND;
	if(col >= 0 && col < sys->view.n_var && sys->server != NULL && sys->view.vars != NULL && sys->view.vars[col] != NULL){
		name = var_make_name(sys->server,(struct var_variable *)sys->view.vars[col]);
	}
	snprintf(
		message,
		sizeof(message),
		"lsq=skipped reason=bounded_variable try_lsq=%s action=%s col=%ld variable=%s lower=%.17g upper=%.17g",
		mode_name != NULL ? mode_name : "?",
		action != NULL ? action : "?",
		(long)col,
		name != NULL ? name : "?",
		lower,
		upper
	);
	a4sqp_report_progress(&sys->params,message);
	ASC_FREE(name);
}

static int asc_a4sqp_lsq_first_bounded_col(const struct A4SqpSystem *sys){
	int32 i;
	if(sys == NULL){
		return -1;
	}
	for(i = 0; i < sys->view.n_var; ++i){
		if(asc_a4sqp_lsq_is_bounded_col(sys,i)){
			return (int)i;
		}
	}
	return -1;
}

static int asc_a4sqp_lsq_set_point(struct A4SqpAscendLsqCtx *ctx, const real64 *x){
	return !ctx || a4sqp_x_push_to_ascend(ctx->sys,x);
}

static int asc_a4sqp_lsq_eval_residuals(void *userdata, const real64 *x, real64 *residuals){
	struct A4SqpAscendLsqCtx *ctx = (struct A4SqpAscendLsqCtx *)userdata;
	if(residuals == NULL || asc_a4sqp_lsq_set_point(ctx,x)){
		return 1;
	}
	return system_lsq_eval_residuals(ctx->server,residuals);
}

/* Assemble the objective Hessian with one reverse-AD tape for all rows.
 * ASCEND orders the lower triangle by relation incidence, including fixed
 * variables. Scatter the active entries into the LSQ solver's column order. */
static int asc_a4sqp_lsq_eval_objective_hessian(void *userdata, const real64 *x, real64 *hessian){
	struct A4SqpAscendLsqCtx *ctx = (struct A4SqpAscendLsqCtx *)userdata;
	if(hessian == NULL || asc_a4sqp_lsq_set_point(ctx,x))return 1;
	struct A4SqpSystem *sys = ctx->sys;
	struct rel_relation *rel = (struct rel_relation *)sys->view.obj;
	int len = rel_n_incidences(rel);
	size_t n = sys->view.n_var;
	const struct var_variable **vars = (const struct var_variable **)rel_incidence_list(rel);
	if(!vars || len <= 0 || n == 0 || n > SIZE_MAX/sizeof(*hessian)/n
		|| (size_t)len > SIZE_MAX/sizeof(*hessian)/((size_t)len+1))return 1;
	ltmatrix *triangle = ltmatrix_create(LTMATRIX_LOWER,len);
	if(!triangle)return 1;
	int *columns = ASC_NEW_ARRAY(int,len);
	if(!columns){
		ltmatrix_destroy(triangle);
		return 1;
	}
	for(int i = 0; i < len; ++i)columns[i] = a4sqp_view_var_col_from_var(sys,vars[i]);
	int error;
	if(SLV_PARAM_BOOL(&sys->params,A4SQP_PARAM_SAFE_CALC)){
		error = RelationCalcHessianMtxSafe(rel_instance(rel),triangle,len) != safe_ok;
	}else{
		error = RelationCalcHessianMtx(rel_instance(rel),triangle,len);
	}
	memset(hessian,0,n*n*sizeof(*hessian));
	for(int i = 0; !error && i < len; ++i){
		int row = columns[i];
		if(row < 0)continue;
		const real64 *values = ltmatrix_get_row_pointer(triangle,i);
		for(int j = 0; j <= i; ++j){
			int col = columns[j];
			if(col < 0)continue;
			if(!isfinite(values[j])){
				error = 1;
				break;
			}
			hessian[(size_t)row*n+col] = hessian[(size_t)col*n+row] = ctx->objective_factor * values[j];
		}
	}
	ASC_FREE(columns);
	ltmatrix_destroy(triangle);
	return error;
}

static int asc_a4sqp_lsq_eval_jacobian_row(
	void *userdata,
	int32 row,
	int32 capacity,
	int32 *columns,
	real64 *values,
	int32 *nnz
){
	struct A4SqpAscendLsqCtx *ctx = (struct A4SqpAscendLsqCtx *)userdata;
	int *sindex_columns = NULL;
	unsigned long row_nnz = 0;
	unsigned long i;
	if(ctx == NULL || ctx->sys == NULL || nnz == NULL || capacity < 0){
		return 1;
	}
	*nnz = 0;
	if(capacity > 0){
		sindex_columns = ASC_NEW_ARRAY_OR_NULL(int,capacity);
		if(sindex_columns == NULL){
			return 1;
		}
	}
	if(system_lsq_eval_jacobian_row(
		ctx->server,
		(unsigned long)row,
		sindex_columns,
		values,
		(unsigned long)capacity,
		&row_nnz
	)){
		ASC_FREE(sindex_columns);
		return 1;
	}
	if(row_nnz > (unsigned long)capacity){
		ASC_FREE(sindex_columns);
		return 1;
	}
	for(i = 0; i < row_nnz; ++i){
		int col = asc_a4sqp_lsq_col_from_sindex(&ctx->sys->view,sindex_columns[i]);
		if(col < 0){
			ASC_FREE(sindex_columns);
			return 1;
		}
		columns[i] = col;
	}
	*nnz = (int32)row_nnz;
	ASC_FREE(sindex_columns);
	return 0;
}

static int asc_a4sqp_lsq_eval_affine_model(
	void *userdata,
	const real64 *x,
	int32 n_linear,
	real64 *offset,
	real64 *linear_jac_rowmajor
){
	struct A4SqpAscendLsqCtx *ctx = (struct A4SqpAscendLsqCtx *)userdata;
	int *sindex_columns = NULL;
	real64 *values = NULL;
	unsigned long row;
	int32 i;
	if(ctx == NULL || ctx->sys == NULL || ctx->lsq == NULL || x == NULL
		|| offset == NULL || linear_jac_rowmajor == NULL
		|| n_linear <= 0 || (unsigned long)n_linear != ctx->nprojected){
		return 1;
	}
	if(ctx->sys->view.vars == NULL || ctx->sys->view.n_var != ctx->sys->x_n){
		return 1;
	}
	for(i = 0; i < ctx->sys->view.n_var; ++i){
		var_set_value((struct var_variable *)ctx->sys->view.vars[i],x[i]);
	}
	for(i = 0; i < n_linear; ++i){
		int col = asc_a4sqp_lsq_col_from_sindex(&ctx->sys->view,ctx->projected_sindex[i]);
		if(col < 0){
			return 1;
		}
		var_set_value((struct var_variable *)ctx->sys->view.vars[col],0.0);
	}
	if(system_lsq_eval_residuals(ctx->server,offset)){
		return 1;
	}
	memset(linear_jac_rowmajor,0,
		sizeof(real64) * (size_t)ctx->lsq->nresiduals * (size_t)n_linear);
	const int32 capacity = ctx->sys->view.n_var;
	sindex_columns = ASC_NEW_ARRAY_OR_NULL(int,capacity);
	values = ASC_NEW_ARRAY_OR_NULL(real64,capacity);
	if(sindex_columns == NULL || values == NULL){
		ASC_FREE(sindex_columns);
		ASC_FREE(values);
		return 1;
	}
	for(row = 0; row < ctx->lsq->nresiduals; ++row){
		unsigned long nnz = 0;
		unsigned long k;
		if(system_lsq_eval_jacobian_row(
			ctx->server,
			row,
			sindex_columns,
			values,
			(unsigned long)capacity,
			&nnz
		) || nnz > (unsigned long)capacity){
			ASC_FREE(sindex_columns);
			ASC_FREE(values);
			return 1;
		}
		for(k = 0; k < nnz; ++k){
			int projected = asc_a4sqp_lsq_projected_index(ctx->projected_sindex,ctx->nprojected,sindex_columns[k]);
			if(projected >= 0){
				linear_jac_rowmajor[(size_t)row * (size_t)n_linear + (size_t)projected] =
					values[k];
			}
		}
	}
	ASC_FREE(sindex_columns);
	ASC_FREE(values);
	return 0;
}

static int asc_a4sqp_lsq_progress(void *userdata, const struct A4SqpLsqIteration *iteration){
	struct A4SqpAscendLsqCtx *ctx = (struct A4SqpAscendLsqCtx *)userdata;
	char message[256];
	if(ctx == NULL || ctx->sys == NULL || iteration == NULL){
		return 1;
	}
	ctx->sys->status.iteration = iteration->iter;
	ctx->sys->last_phase = A4SQP_CORE_PHASE_REGULAR;
	ctx->sys->last_merit_after = iteration->objective;
	ctx->sys->last_kkt_error = iteration->grad_inf;
	ctx->sys->last_dual_infeasibility = iteration->grad_inf;
	ctx->sys->last_step_norm = iteration->step_norm;
	ctx->sys->last_regularization_size = iteration->lambda;
	ctx->sys->last_alpha = iteration->alpha;
	snprintf(
		message,
		sizeof(message),
		"lsq_iter=%ld obj=%g grad=%g lambda=%g alpha=%g step=%g accepted=%d",
		(long)iteration->iter,
		iteration->objective,
		iteration->grad_inf,
		iteration->lambda,
		iteration->alpha,
		iteration->step_norm,
		iteration->accepted
	);
	a4sqp_report_progress(&ctx->sys->params,message);
	return 0;
}

static int asc_a4sqp_check_evaluations(struct A4SqpSystem *sys, const char *where);

/* The system owns the sindex array for the lifetime of its LSQ view. */
static int32 *asc_a4sqp_projection_columns(struct A4SqpAscendLsqCtx *ctx,
	struct A4SqpLsqProjection *projection
){
	const struct system_lsq_view *lsq = ctx->lsq;
	if(!lsq || !lsq->nprojected || lsq->nprojected > (unsigned long)ctx->sys->view.n_var)return NULL;
	int32 *columns = ASC_NEW_ARRAY_OR_NULL(int32,lsq->nprojected);
	if(!columns)return NULL;
	for(unsigned long i = 0; i < lsq->nprojected; ++i){
		int col = asc_a4sqp_lsq_col_from_sindex(&ctx->sys->view,lsq->projected_sindex[i]);
		if(col < 0 || asc_a4sqp_lsq_is_bounded_col(ctx->sys,col)){
			ASC_FREE(columns);
			return NULL;
		}
		columns[i] = col;
	}
	ctx->projected_sindex = lsq->projected_sindex;
	ctx->nprojected = lsq->nprojected;
	projection->n_linear = (int32)lsq->nprojected;
	projection->linear_cols = columns;
	projection->eval_affine_model = &asc_a4sqp_lsq_eval_affine_model;
	return columns;
}

/* Check the full, unbounded objective independently of the residual view.
 * On acceptance this also supplies the final ASCEND view. */
static real64 asc_a4sqp_continuation_gradient(void *data, const real64 *x){
	struct A4SqpAscendLsqCtx *ctx = data;
	struct A4SqpView *view = &ctx->sys->view;
	if(asc_a4sqp_lsq_set_point(ctx,x) || asc_a4sqp_build_view(ctx->sys,ctx->server)
		|| !view->obj || !view->obj_gradient || view->obj_calc_errors || view->obj_derivative_errors)
		return INFINITY;
	real64 norm = 0.0;
	for(int i=0; i<view->n_var; ++i){
		if(!isfinite(view->obj_gradient[i]))return INFINITY;
		norm = fmax(norm,fabs(view->obj_gradient[i]));
	}
	return norm;
}

static int asc_a4sqp_try_continuation(struct A4SqpLsqProblem problem,
	struct A4SqpLsqOptions options, int budget, real64 *start,
	enum A4SqpLsqStatus *status, struct A4SqpLsqStats *stats
){
	struct A4SqpAscendLsqCtx *ctx = problem.userdata;
	struct A4SqpLsqProjection projection = {0};
	if(!start || !a4sqp_lsq_stalled(*status) || stats->iterations >= budget)return 0;
	a4sqp_report_progress(&ctx->sys->params,
		"LM stalled. Checking for jointly affine variables. Set lsq_variable_projection='OFF' to skip this check.");
	/* Rebuilding the system view invalidates the ordinary residual descriptors.
	 * The solver weights and original point are owned by this adapter. */
	unsigned flags = SYSTEM_LSQ_ANALYSE_BUILD_VIEW | SYSTEM_LSQ_ANALYSE_BUILD_PROJECTION;
	if(!system_analyse_lsq_objective(ctx->server,flags,NULL))return 0;
	ctx->lsq = system_get_lsq_view(ctx->server);
	if(!ctx->lsq || ctx->lsq->nresiduals != (unsigned long)problem.n_res)return 0;
	int32 *cols = asc_a4sqp_projection_columns(ctx,&projection);
	if(!cols)return 0;
	problem.projection = &projection;
	a4sqp_report_progress(&ctx->sys->params,
		"Trying projected continuation. Set try_lsq='CONTINUATION' to request it directly.");
	a4sqp_lsq_retry_continuation(&problem,options,budget,start,ctx->sys->x,status,stats,
		&asc_a4sqp_continuation_gradient);
	ASC_FREE(cols);
	return 1;
}

static int asc_a4sqp_try_lsq_solve(slv_system_t server, struct A4SqpSystem *sys, int *remaining){
	const char *mode_name;
	const char *projection_name;
	struct RelationLeastSquaresAnalysis analysis;
	const struct system_lsq_view *lsq;
	struct A4SqpAscendLsqCtx ctx;
	struct A4SqpLsqProblem problem;
	struct A4SqpLsqProjection projection;
	struct A4SqpLsqOptions options;
	struct A4SqpLsqStats stats;
	real64 *weights = NULL;
	int32 *projection_cols = NULL;
	enum A4SqpLsqStatus status;
	unsigned flags = SYSTEM_LSQ_ANALYSE_BUILD_VIEW;
	unsigned long i;

	if(sys == NULL || server == NULL){
		return -1;
	}
	mode_name = SLV_PARAM_CHAR(&sys->params,A4SQP_PARAM_TRY_LSQ);
	if(mode_name == NULL || strcmp(mode_name,"OFF") == 0){
		return -1;
	}
	int automatic = strcmp(mode_name,"AUTO") == 0;
	int continuation = strcmp(mode_name,"CONTINUATION") == 0;
	int newton = continuation || strcmp(mode_name,"PROJECTED_NEWTON") == 0;
	projection_name = SLV_PARAM_CHAR(&sys->params,A4SQP_PARAM_LSQ_VARIABLE_PROJECTION);
	if(newton && (!projection_name || strcmp(projection_name,"OFF") == 0)){
		a4sqp_report_progress(&sys->params,"Projected Newton modes require lsq_variable_projection='ON' or 'AUTO'. Falling back to SQP.");
		return -1;
	}
	int deferred = automatic && projection_name && strcmp(projection_name,"AUTO") == 0;
	if(!deferred && projection_name != NULL && strcmp(projection_name,"OFF") != 0){
		flags |= SYSTEM_LSQ_ANALYSE_BUILD_PROJECTION;
	}
	/* The LSQ analyser sees the full server, including PRE and POST. */
	if(sys->decomp.column || sys->view.obj == NULL || sys->view.n_rel != 0){
		return -1;
	}
	a4sqp_report_progress(&sys->params, (flags & SYSTEM_LSQ_ANALYSE_BUILD_PROJECTION)
		? "Checking the objective expression for least squares and jointly affine variables. "
		  "Set lsq_variable_projection='OFF' to skip the affine check, or try_lsq='OFF' to skip both."
		: "Checking the objective expression for least squares. Set try_lsq='OFF' to skip this check.");
	if(!system_analyse_lsq_objective(server,flags,&analysis)){
		return -1;
	}
	lsq = system_get_lsq_view(server);
	if(lsq == NULL || lsq->nresiduals == 0 || lsq->nresiduals > INT_MAX){
		return -1;
	}
	{
		int bounded_col = asc_a4sqp_lsq_first_bounded_col(sys);
		if(bounded_col >= 0 && (!automatic || (flags & SYSTEM_LSQ_ANALYSE_BUILD_PROJECTION))){
			asc_a4sqp_lsq_report_bounded_variable(sys,mode_name,bounded_col,"fallback_sqp");
			return -1;
		}
	}
	if((newton || (projection_name && strcmp(projection_name,"ON") == 0)) && lsq->nprojected == 0){
		ERROR_REPORTER_HERE(ASC_PROG_NOTE,
			"A4SQP least-squares variable projection requested but no jointly affine variable block was detected."
		);
		return -1;
	}
	weights = ASC_NEW_ARRAY_OR_NULL(real64,lsq->nresiduals);
	if(weights == NULL){
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"A4SQP could not allocate weights for %lu least-squares residuals.",lsq->nresiduals);
		return 1;
	}
	for(i = 0; i < lsq->nresiduals; ++i){
		/* Match 0.5 sum(w r^2) to the native objective for exact Newton. */
		weights[i] = lsq->residuals[i].weight * ((newton || automatic) ? 2.0 : 1.0);
	}

	memset(&ctx,0,sizeof(ctx));
	ctx.server = server;
	ctx.sys = sys;
	ctx.lsq = lsq;
	ctx.objective_factor = (newton || automatic) ? 1.0 : 0.5;

	memset(&projection,0,sizeof(projection));
	if(lsq->nprojected > 0){
		projection_cols = asc_a4sqp_projection_columns(&ctx,&projection);
		if(!projection_cols){
			ASC_FREE(weights);
			return -1;
		}
	}

	memset(&problem,0,sizeof(problem));
	problem.n_var = sys->view.n_var;
	problem.n_res = (int32)lsq->nresiduals;
	problem.weights = weights;
	problem.x_lower = sys->view.var_lower;
	problem.x_upper = sys->view.var_upper;
	problem.userdata = &ctx;
	problem.eval_residuals = asc_a4sqp_lsq_eval_residuals;
	problem.eval_jacobian_row = asc_a4sqp_lsq_eval_jacobian_row;
	problem.eval_objective_hessian = asc_a4sqp_lsq_eval_objective_hessian;
	problem.progress = SLV_PARAM_BOOL(&sys->params,A4SQP_PARAM_PROGRESS_CALLBACKS)
		? asc_a4sqp_lsq_progress
		: NULL;
	problem.projection = projection.n_linear > 0 ? &projection : NULL;

	memset(&options,0,sizeof(options));
	options.mode = continuation ? A4SQP_LSQ_MODE_CONTINUATION
		: newton ? A4SQP_LSQ_MODE_PROJECTED_NEWTON
		: (automatic || strcmp(mode_name,"LM") == 0) ? A4SQP_LSQ_MODE_LM : A4SQP_LSQ_MODE_GAUSS;
	options.max_backtrack = SLV_PARAM_INT(&sys->params,A4SQP_PARAM_MAX_BACKTRACK);
	options.grad_tol = SLV_PARAM_REAL(&sys->params,A4SQP_PARAM_FEAS_TOL);
	options.acceptable_tol = SLV_PARAM_INT(&sys->params,A4SQP_PARAM_ACCEPTABLE_ITER) > 0
		? SLV_PARAM_REAL(&sys->params,A4SQP_PARAM_ACCEPTABLE_TOL)
		: 0.0;
	options.step_tol = SLV_PARAM_REAL(&sys->params,A4SQP_PARAM_STEP_TOL);
	options.scaled_stationarity = SLV_PARAM_BOOL(&sys->params,A4SQP_PARAM_LSQ_SCALED_STATIONARITY);
	options.linear_solver = strcmp(SLV_PARAM_CHAR(&sys->params,A4SQP_PARAM_LSQ_LINEAR_SOLVER),"NORMAL") == 0
		? A4SQP_LSQ_LINEAR_NORMAL
		: A4SQP_LSQ_LINEAR_DENSE_QR;
	if(strcmp(SLV_PARAM_CHAR(&sys->params,A4SQP_PARAM_LSQ_DAMPING_UPDATE),"MINPACK") == 0){
		options.damping_update = A4SQP_LSQ_DAMPING_MINPACK;
	}else if(strcmp(SLV_PARAM_CHAR(&sys->params,A4SQP_PARAM_LSQ_DAMPING_UPDATE),"BOLD") == 0){
		options.damping_update = A4SQP_LSQ_DAMPING_BOLD;
	}else if(strcmp(SLV_PARAM_CHAR(&sys->params,A4SQP_PARAM_LSQ_DAMPING_UPDATE),"TRUST") == 0){
		options.damping_update = A4SQP_LSQ_DAMPING_TRUST;
	}else{
		options.damping_update = A4SQP_LSQ_DAMPING_NIELSEN;
	}
	options.lambda_init = SLV_PARAM_REAL(&sys->params,A4SQP_PARAM_LSQ_LAMBDA_INIT);

	struct A4SqpLsqPlan plan = a4sqp_lsq_plan(&problem,
		SLV_PARAM_CHAR(&sys->params,A4SQP_PARAM_HESS_MODE),automatic,
		deferred && options.linear_solver == A4SQP_LSQ_LINEAR_DENSE_QR,
		*remaining,SLV_PARAM_INT(&sys->params,A4SQP_PARAM_LSQ_MAX_ITER));
	options.max_iter = plan.first_limit;
	real64 *start = NULL;
	if(plan.discover){
		start = ASC_NEW_ARRAY_OR_NULL(real64,problem.n_var);
		if(start)memcpy(start,sys->x,sizeof(*start)*(size_t)problem.n_var);
	}
	memset(&stats,0,sizeof(stats));
	status = a4sqp_lsq_solve(&problem,&options,sys->x,&stats);
	int retried = asc_a4sqp_try_continuation(problem,options,plan.budget,start,&status,&stats);
	if(retried)*remaining -= stats.iterations;
	ASC_FREE(start);
	ASC_FREE(weights);
	ASC_FREE(projection_cols);
	if(status == A4SQP_LSQ_SOLVED
		&& options.acceptable_tol > options.grad_tol
		&& stats.grad_inf > options.grad_tol
		&& stats.grad_inf <= options.acceptable_tol
	){
		char message[256];
		snprintf(
			message,
			sizeof(message),
			"lsq_status=%s grad=%g strict_tol=%g acceptable_tol=%g step=%g",
			(continuation || retried) ? "acceptable_gradient" : "acceptable_stalled",
			stats.grad_inf,
			options.grad_tol,
			options.acceptable_tol,
			stats.step_norm
		);
		a4sqp_report_progress(&sys->params,message);
	}
	if(!(retried && status == A4SQP_LSQ_SOLVED)
		&& (a4sqp_x_push_to_ascend(sys,sys->x) || asc_a4sqp_build_view(sys,server))){
		sys->status.ok = FALSE;
		sys->status.calc_ok = FALSE;
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"A4SQP failed to sync the final least-squares iterate back to ASCEND.");
		return 1;
	}
	a4sqp_update_metrics(sys);
	sys->status.iteration = stats.iterations;
	sys->last_merit_after = stats.objective;
	sys->last_kkt_error = stats.grad_inf;
	sys->last_dual_infeasibility = stats.grad_inf;
	sys->last_step_norm = stats.step_norm;
	sys->last_regularization_size = stats.lambda;
	if(status == A4SQP_LSQ_SOLVED){
		if(asc_a4sqp_check_evaluations(sys,"returned point")) return 1;
		sys->status.converged = TRUE;
		sys->status.diverged = FALSE;
		sys->status.iteration_limit_exceeded = FALSE;
		sys->status.ready_to_solve = FALSE;
		asc_a4sqp_report_view(sys);
		return 0;
	}
	if(*remaining <= 0){
		sys->status.iteration_limit_exceeded = TRUE;
		sys->status.ready_to_solve = FALSE;
		sys->status.converged = FALSE;
		return 0;
	}
	const char *reason;
	switch(status){
	case A4SQP_LSQ_MAX_ITER:
		reason = stats.iterations >= options.max_iter ? "iteration limit reached" : "progress stalled";
		break;
	case A4SQP_LSQ_LINEAR_ERROR: reason = "linear step failed"; break;
	case A4SQP_LSQ_EVAL_ERROR: reason = "model evaluation failed"; break;
	default: reason = "invalid least-squares setup or unavailable workspace"; break;
	}
	ERROR_REPORTER_NOLINE(ASC_USER_NOTE,"A4SQP least squares (%s) stopped after %d iterations (%s). Continuing with SQP from the returned point.",
		mode_name,stats.iterations,reason);
	return -1;
}

/* Safe evaluation can supply a finite placeholder. The view's error flags
 * still invalidate the value or derivative at the returned point. */
static int asc_a4sqp_check_evaluations(struct A4SqpSystem *sys, const char *where){
	const struct A4SqpView *v = &sys->view;
	const char *quantity;
	struct rel_relation *rel;
	if(v->obj_calc_errors || v->obj_derivative_errors){
		quantity = v->obj_calc_errors ? "objective value" : "objective gradient";
		rel = v->obj;
	}else if(v->calc_errors || v->derivative_errors){
		quantity = v->calc_errors ? "constraint value" : "constraint derivative";
		rel = v->calc_errors ? sys->first_value_error : sys->first_derivative_error;
	}else{
		return 0;
	}
	char *name = rel_make_name(sys->server,rel);
	ERROR_REPORTER_NOLINE(ASC_USER_ERROR,"A4SQP could not evaluate the %s of '%s' at the %s. Check the expression's domain and variable values.",
		quantity,name ? name : "?",where);
	ASC_FREE(name);
	sys->status.ok = FALSE;
	sys->status.calc_ok = FALSE;
	sys->status.converged = FALSE;
	sys->status.ready_to_solve = FALSE;
	return 1;
}

static int a4sqp_prepare_opt(slv_system_t server, struct A4SqpSystem *sys);

static int a4sqp_presolve(slv_system_t server, SlvClientToken asys){
	struct A4SqpSystem *sys = (struct A4SqpSystem *)asys;
	int32 sorted_rels = 0;
	int32 sorted_vars = 0;

	if(sys == NULL){
		return 1;
	}

	sys->server = server;
	a4sqp_init_status(sys);

	MSG("Presolve...");

	asc_a4sqp_clear_decomp(&sys->decomp);
	sys->view.rels = NULL;
	{
		/* Synchronise the flags used by the sort and DOF filters after
		 * model methods have changed FIX, FREE or equation inclusion. */
		struct var_variable **v = slv_get_solvers_var_list(server);
		struct rel_relation **r = slv_get_solvers_rel_list(server);
		for(; v && *v; ++v)if(var_flagbit(*v,VAR_SVAR))var_fixed(*v);
		for(; r && *r; ++r)rel_included(*r);
	}
	slv_sort_rels_and_vars(server,&sorted_rels,&sorted_vars);
	if(sorted_vars < 0 || sorted_rels < 0){
		sys->status.ok = FALSE;
		sys->status.ready_to_solve = FALSE;
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"A4SQP failed to sort ASCEND solver variable/relation lists.");
		return 1;
	}
	if(asc_a4sqp_decompose(sys,sorted_rels,sorted_vars)){
		sys->status.ok = sys->status.ready_to_solve = FALSE;
		return 1;
	}
	/* Sorting puts equalities first, but the tail can contain both active
	 * inequalities and excluded rows. Use the same inclusion rule when
	 * PRE is off or when QRSlv returned the full problem. */
	if(!sys->decomp.rels){
		const rel_filter_t filter = {REL_ACTIVE | REL_INCLUDED, REL_ACTIVE | REL_INCLUDED};
		int32 count = slv_count_solvers_rels(server,&filter);
		if(count < slv_get_num_solvers_rels(server)){
			sys->decomp.rels = A4SQP_NEW_ARRAY(struct rel_relation *,(size_t)count + 1);
			if(!sys->decomp.rels){
				sys->status.ok = FALSE;
				return 1;
			}
			struct rel_relation **rels = slv_get_solvers_rel_list(server);
			int32 n = 0;
			for(int32 i = 0; rels[i]; ++i){
				if(rel_apply_filter(rels[i],&filter))sys->decomp.rels[n++] = rels[i];
			}
			sys->decomp.rels[n] = NULL;
		}
	}
	return a4sqp_prepare_opt(server,sys);
}

/* Capture any AUTO adjustments once per OPT problem. The derivative
 * workspace is idle here. Count structural incidences, including zeros. */
static int asc_a4sqp_balance_scales(struct A4SqpSystem *sys){
	struct A4SqpView *v = &sys->view;
	struct rel_relation *obj = v->obj;
	const char *mode = SLV_PARAM_CHAR(&sys->params,A4SQP_PARAM_SCALEOPT);
	if(!obj || !v->jac_nnz || strcmp(mode,"ROW_2NORM") != 0
		|| strcmp(SLV_PARAM_CHAR(&sys->params,A4SQP_PARAM_VARIABLE_SCALE_PRIORITY),"AUTO") != 0)return 0;
	int32 row = 0;
	while(row < v->n_rel && !asc_a4sqp_product_equality(v->rels[row]))++row;
	if(row == v->n_rel)return 0;
	int32 *uses = sys->row_vars;
	memset(uses,0,(size_t)v->n_var * sizeof(*uses));
	for(int32 k = 0; k < v->jac_nnz; ++k)++uses[v->jac_col_index[k]];
	const struct var_variable **inc = rel_incidence_list(obj);
	for(int32 j = 0; j < rel_n_incidences(obj); ++j){
		int32 col = a4sqp_view_var_col_from_var(sys,inc[j]);
		if(col >= 0)uses[col] = 2; /* Exclude even a zero objective partial. */
	}
	int changed = a4sqp_balance_nominals(v,uses,sys->row_derivs);
	if(!changed)return 0;
	sys->start_nominals = ASC_NEW_ARRAY(real64,v->n_var);
	if(!sys->start_nominals)return 1;
	sys->start_nominals_n = v->n_var;
	memcpy(sys->start_nominals,sys->row_derivs,(size_t)v->n_var * sizeof(real64));
	if(a4sqp_view_apply_scaling_with_nominals(v,mode,sys->start_nominals))return 1;
	char message[192];
	snprintf(message,sizeof(message),
		"AUTO scaling increased the step scale for %d output%s with a small scaled derivative. "
		"Use variable_scale_priority=MODEL to retain the supplied nominals.",changed,changed == 1 ? "" : "s");
	a4sqp_report_progress(&sys->params,message);
	return 0;
}

/* Rebuild from current model values at presolve and after each expansion.
 * Captured scales are indexed by the columns of this particular OPT. */
static int a4sqp_prepare_opt(slv_system_t server, struct A4SqpSystem *sys){
	ASC_FREE(sys->start_nominals);
	sys->start_nominals = NULL;
	sys->start_nominals_n = 0;
	if(asc_a4sqp_build_view(sys,server)){
		sys->status.ok = FALSE;
		sys->status.calc_ok = FALSE;
		sys->status.ready_to_solve = FALSE;
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"A4SQP failed to build the ASCEND problem view.");
		return 1;
	}
	if(a4sqp_x_sync_from_view(sys)){
		sys->status.ok = FALSE;
		sys->status.calc_ok = FALSE;
		sys->status.ready_to_solve = FALSE;
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"A4SQP failed to initialize the core iterate vector.");
		return 1;
	}
	if(sys->view.unsupported_rels > 0){
		sys->status.ok = FALSE;
		sys->status.ready_to_solve = FALSE;
		ERROR_REPORTER_HERE(ASC_PROG_ERR,
			"A4SQP Phase 1 does not support %ld relation(s) in the selected solver list.",
			(long)sys->view.unsupported_rels
		);
		asc_a4sqp_report_view(sys);
		return 1;
	}

	if(asc_a4sqp_check_evaluations(sys,"starting point")){
		asc_a4sqp_report_view(sys);
		return 1;
	}
	if(asc_a4sqp_balance_scales(sys)){
		sys->status.ok = FALSE;
		sys->status.ready_to_solve = FALSE;
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"A4SQP failed to apply automatic variable scales.");
		asc_a4sqp_report_view(sys);
		return 1;
	}

	sys->status.ready_to_solve = TRUE;
	a4sqp_update_metrics(sys);
	asc_a4sqp_report_view(sys);
	MSG("Presolve completed");
	return 0;
}

/* The returned attempt's statistics omit work spent on rejected retries. */
static void asc_a4sqp_report_attempts(struct A4SqpSystem *sys, A4SqpProblem problem, int returned){
	struct A4SqpTermination t;
	int count = 0;
	long long total = 0;
	while(GetA4SqpTermination(problem,count+1,&t)){
		total += t.iterations;
		++count;
	}
	if(count < 2)return;
	char message[160];
	snprintf(message,sizeof(message),
		"Used %lld major iterations across %d SQP attempts. Returning the point from attempt %d.",
		total,count,returned);
	a4sqp_report_progress(&sys->params,message);
}

/* A Hessian can vanish at a single point on a nonlinear row. Require
 * structural affinity of both sides, conservatively including fixed variables. */
static int asc_a4sqp_linear_rows(const struct A4SqpView *view){
	unsigned char mask[A4SQP_RECOVERY_MAX_DIM+1];
	memset(mask,1,sizeof(mask));
	for(int i=0; i<view->n_rel; ++i){
		struct rel_relation *row = view->rels[i];
		enum Expr_enum type;
		const struct relation *rel = GetInstanceRelation(rel_instance(row),&type);
		if(!rel || type != e_token || NumberVariables(rel) > A4SQP_RECOVERY_MAX_DIM
			|| !RelationTermIsAffineInVariables(Infix_LhsSide(rel),mask,sizeof(mask))
			|| !RelationTermIsAffineInVariables(Infix_RhsSide(rel),mask,sizeof(mask)))return 0;
	}
	return 1;
}

static int asc_a4sqp_fit_jacobian(void *data, const double *x, double *values){
	struct A4SqpAscendProblemCtx *ctx = data;
	struct A4SqpAscendLsqCtx lsq = {.server=ctx->server,.sys=ctx->sys,
		.lsq=system_get_lsq_view(ctx->server)};
	if(!lsq.lsq || asc_a4sqp_lsq_set_point(&lsq,x))return 1;
	int n = ctx->sys->view.n_var;
	int32 cols[A4SQP_RECOVERY_MAX_DIM], nnz;
	double derivatives[A4SQP_RECOVERY_MAX_DIM];
	for(unsigned long i=0; i<lsq.lsq->nresiduals; ++i){
		if(asc_a4sqp_lsq_eval_jacobian_row(&lsq,(int32)i,n,cols,derivatives,&nnz))return 1;
		memset(values,0,(size_t)n*sizeof(*values));
		for(int k=0; k<nnz; ++k)values[cols[k]] += derivatives[k];
		values += n;
	}
	return 0;
}

static A4SqpProblem asc_a4sqp_recover_fit(struct A4SqpAscendProblemCtx *ctx, const double *start,
	double *objective, enum A4SqpApplicationReturnStatus *status
){
	struct A4SqpSystem *sys = ctx->sys;
	if(!asc_a4sqp_linear_rows(&sys->view))return NULL;
	struct RelationLeastSquaresAnalysis analysis;
	if(!system_analyse_lsq_objective(ctx->server,0,&analysis)
		|| analysis.residual_count > A4SQP_RECOVERY_MAX_RESIDUALS
		|| !system_analyse_lsq_objective(ctx->server,SYSTEM_LSQ_ANALYSE_BUILD_VIEW,&analysis))return NULL;
	const struct system_lsq_view *lsq = system_get_lsq_view(ctx->server);
	if(!lsq || !lsq->nresiduals || lsq->nresiduals > A4SQP_RECOVERY_MAX_RESIDUALS)return NULL;
	double *weights = ASC_NEW_ARRAY_OR_NULL(double,lsq->nresiduals);
	if(!weights)return NULL;
	for(unsigned long i=0; i<lsq->nresiduals; ++i)weights[i] = 2.0*lsq->residuals[i].weight;
	struct A4SqpFit fit = {(int)lsq->nresiduals,weights,&asc_a4sqp_fit_jacobian,0};
	a4sqp_report_progress(&sys->params,
		"Trying constrained Gauss-Newton with model scales. Set try_lsq='OFF' to skip this retry.");
	/* The progress callback must not read stale statistics from the first solve. */
	A4SqpProblem ordinary = ctx->problem;
	ctx->problem = NULL;
	A4SqpProblem retry = a4sqp_fit_retry(ordinary,&fit,ctx,start,NULL,sys->x,objective,status);
	ctx->problem = retry ? retry : ordinary;
	ASC_FREE(weights);
	return retry;
}

static int a4sqp_solve_partition(slv_system_t server, struct A4SqpSystem *sys, int *expanded){
	struct A4SqpAscendProblemCtx ctx;
	struct A4SqpSolveStats stats;
	struct A4SqpTermination termination;
	A4SqpProblem problem = NULL;
	enum A4SqpApplicationReturnStatus solve_status;
	real64 obj_value = 0.0;
	real64 *g = NULL;

	memset(&ctx,0,sizeof(ctx));
	memset(&stats,0,sizeof(stats));
	ctx.server = server;
	ctx.sys = sys;
	sys->hessian_nnz = sys->hessian_colors = sys->colored_evaluations = 0;

	int remaining = SLV_PARAM_INT(&sys->params,A4SQP_PARAM_MAX_ITER);
	{
		int lsq_status = asc_a4sqp_try_lsq_solve(server,sys,&remaining);
		if(lsq_status == 0){
			return 0;
		}
		if(lsq_status > 0){
			return 1;
		}
	}

	const char *mode = SLV_PARAM_CHAR(&sys->params,A4SQP_PARAM_HESS_MODE);
	int use_hessian = sys->view.obj && strncmp(mode,"BFGS",4) != 0;
	if(use_hessian){
		struct rel_relation *unsupported = asc_a4sqp_unsupported_hessian(&sys->view,mode);
		if(unsupported){
			char *name = rel_make_name(server,unsupported);
			if(strcmp(mode,"AUTO") != 0){
				ERROR_REPORTER_NOLINE(ASC_USER_ERROR,
					"A4SQP %s requires second derivatives of '%s', which are unavailable.",
					mode,name ? name : "?");
				ASC_FREE(name);
				sys->status.ok = sys->status.ready_to_solve = FALSE;
				return 1;
			}
			char message[256];
			snprintf(message,sizeof(message),"A4SQP AUTO selected BFGS because second derivatives are unavailable for %s '%s'.",
				GetInstanceRelationType(rel_instance(unsupported)) == e_blackbox ? "blackbox" : "relation",
				name ? name : "?");
			ASC_FREE(name);
			ERROR_REPORTER_NOLINE(ASC_USER_NOTE,"%s",message);
			if(SLV_PARAM_BOOL(&sys->params,A4SQP_PARAM_PROGRESS_CALLBACKS)){
				slv_report_progress(A4SQP_SOLVER_NAME,message);
			}
			use_hessian = 0;
		}
	}
	if(use_hessian)sys->hessian_nnz = asc_a4sqp_hessian_pattern(sys,mode,&ctx.hessian_positions);
	if(sys->hessian_nnz < 0){
		sys->status.ok = FALSE;
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"A4SQP cannot prepare Hessian storage for %d variables.",sys->view.n_var);
		return 1;
	}
	if(sys->view.n_rel > 0){
		g = ASC_NEW_ARRAY_OR_NULL(real64,sys->view.n_rel);
		if(g == NULL){
			sys->status.ok = FALSE;
			ERROR_REPORTER_HERE(ASC_PROG_ERR,"A4SQP failed to allocate constraint result storage.");
			goto setup_failed;
		}
	}
	problem = CreateA4SqpProblem(
		sys->view.n_var,
		sys->view.var_lower,
		sys->view.var_upper,
		sys->view.n_rel,
		sys->view.rel_lower,
		sys->view.rel_upper,
		sys->view.jac_nnz,
		sys->hessian_nnz,
		0,
		sys->view.obj != NULL ? asc_a4sqp_eval_f : NULL,
		sys->view.n_rel > 0 ? asc_a4sqp_eval_g : NULL,
		sys->view.obj != NULL ? asc_a4sqp_eval_grad_f : NULL,
		sys->view.n_rel > 0 ? asc_a4sqp_eval_jac_g : NULL,
		use_hessian ? asc_a4sqp_eval_h : NULL
	);
	if(problem == NULL){
		sys->status.ok = FALSE;
		sys->status.calc_ok = FALSE;
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"A4SQP failed to create the core C API problem.");
		goto setup_failed;
	}
	ctx.problem = problem;
	if(asc_a4sqp_set_core_options(problem,sys) || !AddA4SqpIntOption(problem,"max_iter",remaining)){
		sys->status.ok = FALSE;
		sys->status.ready_to_solve = FALSE;
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"A4SQP could not apply the solver options.");
		goto setup_failed;
	}
	if(!SetA4SqpProblemScaling(problem,1.0,sys->view.var_scale,sys->view.rel_scale)){
		sys->status.ok = FALSE;
		sys->status.calc_ok = FALSE;
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"A4SQP failed to copy the ASCEND problem scales.");
		goto setup_failed;
	}
	SetA4SqpIntermediateCallback(problem,asc_a4sqp_intermediate_cb);
	asc_a4sqp_build_coloring(&ctx.coloring,sys->view.n_var,sys->hessian_nnz,ctx.hessian_positions);
	sys->hessian_colors = ctx.coloring.count;
	double fit_start[A4SQP_RECOVERY_MAX_DIM];
	int screen_fit = a4sqp_fit_eligible(problem,SLV_PARAM_CHAR(&sys->params,A4SQP_PARAM_TRY_LSQ))
		&& strcmp(SLV_PARAM_CHAR(&sys->params,A4SQP_PARAM_VARIABLE_SCALE_PRIORITY),"AUTO") == 0;
	if(screen_fit)memcpy(fit_start,sys->x,(size_t)sys->x_n*sizeof(double));
	solve_status = A4SqpSolve(problem,sys->x,g,&obj_value,NULL,NULL,NULL,&ctx);
	if(screen_fit && (solve_status == A4SqpMaximumIterationsExceeded || solve_status == A4SqpErrorInStepComputation)){
		A4SqpProblem retry = asc_a4sqp_recover_fit(&ctx,fit_start,&obj_value,&solve_status);
		if(retry){
			FreeA4SqpProblem(problem);
			problem = retry;
			a4sqp_report_progress(&sys->params,"Constrained Gauss-Newton recovered the failed SQP solve.");
		}
	}
	asc_a4sqp_free_coloring(&ctx.coloring);
	A4SQP_FREE(ctx.hessian_positions);
	GetA4SqpSolveStatistics(problem,&stats);
	const char *repair_message = GetA4SqpFeasibilityStartMessage(problem);
	if(repair_message)ERROR_REPORTER_HERE(ASC_USER_NOTE,"%s",repair_message);
	int have_termination = GetA4SqpTermination(problem,0,&termination);
	if(have_termination)asc_a4sqp_report_attempts(sys,problem,termination.attempt);
	asc_a4sqp_apply_solve_stats(sys,&stats);
	FreeA4SqpProblem(problem);
	if(a4sqp_x_push_to_ascend(sys,sys->x) || asc_a4sqp_build_view(sys,server)){
		sys->status.ok = FALSE;
		sys->status.calc_ok = FALSE;
		ASC_FREE(g);
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"A4SQP failed to sync the final core solution back to ASCEND.");
		return 1;
	}
	a4sqp_update_metrics(sys);
	asc_a4sqp_report_view(sys);
	ASC_FREE(g);

	if((solve_status == A4SqpSolveSucceeded || solve_status == A4SqpSolvedToAcceptableLevel
		|| solve_status == A4SqpInvalidNumberDetected) && asc_a4sqp_check_evaluations(sys,"returned point")){
		return 1;
	}
	/* Only announce convergence after the complete model has passed. */
	int solved = solve_status == A4SqpSolveSucceeded || solve_status == A4SqpSolvedToAcceptableLevel;
	if(solved && (sys->decomp.npost || sys->decomp.expansions)){
		enum A4SqpPostResult post = asc_a4sqp_postsolve(sys);
		if(post == A4SQP_POST_EXPANDED){
			*expanded = 1;
			return 0;
		}
		if(post == A4SQP_POST_FAILED){
			sys->status.panic = slv_get_solver_interrupt();
			sys->status.ok = FALSE;
			sys->status.converged = FALSE;
			sys->status.ready_to_solve = FALSE;
			return 1;
		}
	}
	if(have_termination){
		asc_a4sqp_report_termination(sys,&termination);
	}else{
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"A4SQP could not start the solve (%s).",
			solve_status == A4SqpInsufficientMemory ? "insufficient memory" : "invalid problem");
	}
	if(solved){
		sys->status.converged = TRUE;
		sys->status.diverged = FALSE;
		sys->status.iteration_limit_exceeded = FALSE;
		sys->status.ready_to_solve = FALSE;
		return 0;
	}
	if(solve_status == A4SqpMaximumIterationsExceeded){
		sys->status.converged = FALSE;
		sys->status.diverged = FALSE;
		sys->status.iteration_limit_exceeded = TRUE;
		sys->status.ready_to_solve = FALSE;
		return 0;
	}
	if(solve_status == A4SqpInvalidNumberDetected){
		sys->status.ok = FALSE;
		sys->status.calc_ok = FALSE;
		sys->status.ready_to_solve = FALSE;
		return 1;
	}
	sys->status.ok = FALSE;
	sys->status.converged = FALSE;
	sys->status.panic = solve_status == A4SqpUserRequestedStop;
	sys->status.diverged = solve_status == A4SqpDivergingIterates;
	sys->status.ready_to_solve = FALSE;
	return 1;

setup_failed:
	if(problem)FreeA4SqpProblem(problem);
	A4SQP_FREE(ctx.hessian_positions);
	ASC_FREE(g);
	return 1;
}

static int a4sqp_solve(slv_system_t server, SlvClientToken asys){
	struct A4SqpSystem *sys = (struct A4SqpSystem *)asys;
	if(!sys || (!sys->status.ready_to_solve && a4sqp_presolve(server,asys)))return 1;
	for(;;){
		int expanded = 0;
		int result = a4sqp_solve_partition(server,sys,&expanded);
		if(!expanded)return result;
		/* POST strictly shrinks. Retain PRE and restart SQP with fresh
		 * dimensions, scaling, Hessian selection and iteration budget. */
		sys->decomp.prior_iterations = sys->status.iteration;
		sys->status.ready_to_solve = FALSE;
		if(slv_get_solver_interrupt()){
			sys->status.ok = FALSE;
			sys->status.panic = TRUE;
			return 1;
		}
		if(a4sqp_prepare_opt(server,sys))return 1;
	}
}

static int a4sqp_iterate(slv_system_t server, SlvClientToken asys){
	return a4sqp_solve(server,asys);
}

static int a4sqp_resolve(slv_system_t server, SlvClientToken asys){
	return a4sqp_solve(server,asys);
}

static void a4sqp_dumpinternals(slv_system_t server, SlvClientToken asys, int level){
	struct A4SqpSystem *sys = (struct A4SqpSystem *)asys;
	(void)server;
	if(sys == NULL || level <= 0){
		return;
	}
	asc_a4sqp_report_view(sys);
}

static int a4sqp_get_version(char *buf, size_t buflen){
	const SlvFunctionsT *S;
	char version[128];
	if(buf == NULL || buflen == 0){
		return 1;
	}
	S = solver_engine_named("HiGHS");
	if(S != NULL){
		version[0] = '\0';
		if(solver_get_version("HiGHS",version,sizeof(version)) == 0 && version[0] != '\0'){
			snprintf(buf,buflen,"A4SQP; HiGHS: %s",version);
			return 0;
		}
	}
	snprintf(buf,buflen,"A4SQP; HiGHS: unavailable");
	return 0;
}

static const SlvFunctionsT a4sqp_internals = {
	A4SQP_SOLVER_NUMBER,
	A4SQP_SOLVER_NAME,
	a4sqp_create,
	a4sqp_destroy,
	a4sqp_eligible,
	a4sqp_get_default_parameters,
	a4sqp_get_parameters,
	a4sqp_set_parameters,
	a4sqp_get_status,
	a4sqp_solve,
	a4sqp_presolve,
	a4sqp_iterate,
	a4sqp_resolve,
	NULL,
	NULL,
	a4sqp_dumpinternals
};

ASC_EXPORT int a4sqp_register(void){
	if(solver_register(&a4sqp_internals)){
		return 1;
	}
	solver_register_version(A4SQP_SOLVER_NAME,a4sqp_get_version);
	return 0;
}
