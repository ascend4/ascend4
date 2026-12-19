/*
 * IPOPT-like C interface for callback-based A4SQP solves.
 */

#define ASC_BUILDING_INTERFACE

#include "a4sqp_adapter.h"
#include "a4sqp_fit.h"

#include "a4sqp_core.h"
#include "a4sqp_hessian.h"
#include "a4sqp_qp_highs.h"
#include "a4sqp_scale.h"
#include "a4sqp_trust.h"
#include "a4sqp_view.h"

#include <ctype.h>
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define A4SQP_C_DEFAULT_LOWER_INF (-1e19)
#define A4SQP_C_DEFAULT_UPPER_INF (1e19)

struct A4SqpCOptions {
	int max_iter;
	int max_backtrack;
	int trust_qp_retries;
	int verbosity;
	double feas_tol;
	double step_tol;
	double acceptable_tol;
	int acceptable_iter;
	double merit_tol;
	double armijo_coeff;
	double elastic_penalty;
	double elastic_penalty_growth;
	double elastic_penalty_max;
	int filter_accept;
	double filter_margin;
	int second_order_correction;
	int soc_max_iter;
	int trust_unconstrained;
	int kkt_convergence;
	int restoration;
	int active_bound_release;
	int reduced_gradient_polish;
	char reduced_gradient_polish_mode[32];
	int restoration_trigger_iter;
	int restoration_max_iter;
	double restoration_improve;
	double restoration_margin;
	double restoration_handoff_reduction;
	double restoration_reentry_factor;
	double trust_radius_init;
	double trust_radius_min;
	double trust_radius_max;
	double trust_shrink;
	double trust_grow;
	double trust_accept;
	double trust_good;
	double trust_tiny_alpha;
	double trust_tiny_radius_factor;
	double hess_reg;
	double hess_fallback_ratio;
	double bound_push;
	double qp_time_limit;
	int qp_iteration_limit;
	int constraint_probe_limit;
	double nlp_lower_bound_inf;
	double nlp_upper_bound_inf;
	char hessian[32];
	char exact_lagrangian_multipliers[32];
	char scaleopt[32];
	char variable_scale_priority[8];
	char feasibility_start[12];
	char lsq_variable_projection[32];
	char lsq_damping_update[32];
	double lsq_lambda_init;
};

struct A4SqpProblemInfo {
	A4SqpIndex n;
	A4SqpIndex m;
	A4SqpIndex nele_jac;
	A4SqpIndex nele_hess;
	A4SqpIndex index_style;
	A4SqpNumber *x_l;
	A4SqpNumber *x_u;
	A4SqpNumber *g_l;
	A4SqpNumber *g_u;
	A4SqpNumber *x_scale;
	A4SqpNumber *g_scale;
	A4SqpNumber obj_scaling;
	A4SqpEvalFCB eval_f;
	A4SqpEvalGCB eval_g;
	A4SqpEvalGradFCB eval_grad_f;
	A4SqpEvalJacGCB eval_jac_g;
	A4SqpEvalHCB eval_h;
	struct A4SqpFitWorkspace *fit_workspace;
	A4SqpIntermediateCB intermediate_cb;
	struct A4SqpCOptions opt;
	struct A4SqpSolveStats stats;
	/* Four ordinary attempts plus one optional SQP attempt from a repaired start. */
	struct A4SqpTermination attempts[5];
	char repair_message[384];
	int attempt_count;
	/* Slots stay at fixed addresses for the duration of a solve. */
	struct A4SqpTermination *returned;
};

#define A4SQP_OPT_INT(NAME,LABEL,PAGE,DESC,DEFAULT,LOW,HIGH,PROBLEM) \
	{NAME,LABEL,DESC,PAGE,A4SqpOptionInteger,(A4SqpNumber)(DEFAULT),(A4SqpNumber)(LOW),(A4SqpNumber)(HIGH),NULL,NULL,PROBLEM}
#define A4SQP_OPT_BOOL(NAME,LABEL,PAGE,DESC,DEFAULT,PROBLEM) \
	{NAME,LABEL,DESC,PAGE,A4SqpOptionBool,(A4SqpNumber)(DEFAULT),0.0,1.0,NULL,NULL,PROBLEM}
#define A4SQP_OPT_NUM(NAME,LABEL,PAGE,DESC,DEFAULT,LOW,HIGH,PROBLEM) \
	{NAME,LABEL,DESC,PAGE,A4SqpOptionNumber,(A4SqpNumber)(DEFAULT),(A4SqpNumber)(LOW),(A4SqpNumber)(HIGH),NULL,NULL,PROBLEM}
#define A4SQP_OPT_STR(NAME,LABEL,PAGE,DESC,DEFAULT,CHOICES,PROBLEM) \
	{NAME,LABEL,DESC,PAGE,A4SqpOptionString,0.0,0.0,0.0,DEFAULT,CHOICES,PROBLEM}

static const char *const lsq_modes[] = {"OFF","GAUSS","LM","PROJECTED_NEWTON",
#ifdef A4SQP_WITH_LAPACK
	"CONTINUATION",
#endif
	"AUTO",NULL
};

static const struct A4SqpOptionInfo a4sqp_c_option_info[] = {
#define A4SQP_OPTION(ID,TYPE,KEY,...) A4SQP_OPT_##TYPE(#KEY,__VA_ARGS__),
#define A4SQP_METADATA A4SQP_OPTION
#include "a4sqp_options.inc"
#undef A4SQP_METADATA
#undef A4SQP_OPTION
};

#undef A4SQP_OPT_INT
#undef A4SQP_OPT_BOOL
#undef A4SQP_OPT_NUM
#undef A4SQP_OPT_STR

/* Contiguous scaled secant pair s and y for replay of a backup BFGS update. */
struct A4SqpPendingUpdate {
	struct A4SqpPendingUpdate *next;
	double data[];
};

struct A4SqpCSolve {
	/* Only set for the first ordinary attempt. Owned by the run. */
	double *initial_scales;
	int monitor_exact_progress;
	int stalled_exact_attempt;
	int probe_calls_left;
	int row_hessians_valid;
	double *row_hessian_cache;
	A4SqpProblem problem;
	A4SqpUserDataPtr user_data;
	struct A4SqpView view;
	/* Fixed dimensions for this attempt. Coordinates can change at each x. */
	A4SqpIndex *jac_rows, *jac_cols;
	double *jac_values;
	int32 *jac_next;
	struct A4SqpQp qp;
	struct A4SqpDenseHessian hess;
	struct A4SqpDenseHessian bfgs_hess;
	struct A4SqpSparseHessian sparse;
	struct A4SqpPendingUpdate *first_update, *last_update;
	int pending_updates;
	int backup_error;
	double *lambda;
	double *secant_multiplier;
	const double *scale_start; /* Borrowed from A4SqpSolve for this attempt. */
	double *old_constraint_gradient;
	double *new_constraint_gradient;
	double trust_radius;
	int has_objective;
	int callback_error;
	int view_valid;
	int trial_jacobian_ready;
	enum A4SqpCoreStepStatus terminal_step;
	int terminal_highs_model_status;
	int step_evaluation_errors;
	int last_ls_trials;
	double last_merit_before;
	double last_merit_after;
	double last_model_merit_after;
	double last_predicted_reduction;
	double last_linearized_violation;
	double last_step_norm;
	double last_scaled_step_inf;
	double last_alpha;
	double last_trust_ratio;
	double last_elastic_max;
	double elastic_penalty;
	int elastic_penalty_saturated;
	int accepted_step_count;
	int retry_without_row_scaling;
	int restored_stationary_start;
	int acceptable_count;
	double exact_hess_norm_inf;
	double exact_hess_reg_ratio;
	int using_bfgs_fallback;
	int bfgs_fallback_count;
	struct A4SqpCoreRestorationState restoration_state;
	struct A4SqpCoreMultiplierEstimate lambda_est;
	/* lambda_est can also hold QP duals. Only a successful stationarity
	 * fit for the current complete view can be reused by KKT checks. */
	int stationarity_valid;
	double stationarity_tol;
	int projection_valid;
	double projection_tol;
	double projection_inf;
};

static void a4sqp_c_refresh_stats(struct A4SqpCSolve *solve, int iterations);
static int a4sqp_c_has_converged(struct A4SqpCSolve *solve);
static int a4sqp_c_acceptability_satisfied(struct A4SqpCSolve *solve);

static int a4sqp_c_streq(const char *a, const char *b){
	if(a == NULL || b == NULL){
		return 0;
	}
	return strcmp(a,b) == 0;
}

static void a4sqp_c_trust_options(
	const struct A4SqpCOptions *copt,
	struct A4SqpTrustOptions *opt
){
	if(copt == NULL || opt == NULL){
		return;
	}
	opt->radius_init = copt->trust_radius_init;
	opt->radius_min = copt->trust_radius_min;
	opt->radius_max = copt->trust_radius_max;
	opt->shrink = copt->trust_shrink;
	opt->grow = copt->trust_grow;
	opt->good_ratio = copt->trust_good;
}

static const struct A4SqpCOptions a4sqp_c_defaults = {
#define A4SQP_OPTION(ID,TYPE,KEY,LABEL,PAGE,DESC,DEFAULT,...) .KEY = DEFAULT,
#define A4SQP_METADATA(...)
#include "a4sqp_options.inc"
#undef A4SQP_METADATA
#undef A4SQP_OPTION
};

static int a4sqp_c_alloc_array(double **ptr, int n){
	*ptr = NULL;
	if(n <= 0){
		return 0;
	}
	*ptr = A4SQP_NEW_ARRAY_OR_NULL(double,n);
	return *ptr == NULL ? 1 : 0;
}

static int a4sqp_c_alloc_problem_arrays(struct A4SqpProblemInfo *p){
	if(a4sqp_c_alloc_array(&p->x_l,p->n)
		|| a4sqp_c_alloc_array(&p->x_u,p->n)
		|| a4sqp_c_alloc_array(&p->g_l,p->m)
		|| a4sqp_c_alloc_array(&p->g_u,p->m)
	){
		return 1;
	}
	return 0;
}

A4SqpProblem CreateA4SqpProblem(
	A4SqpIndex n,
	A4SqpNumber *x_L,
	A4SqpNumber *x_U,
	A4SqpIndex m,
	A4SqpNumber *g_L,
	A4SqpNumber *g_U,
	A4SqpIndex nele_jac,
	A4SqpIndex nele_hess,
	A4SqpIndex index_style,
	A4SqpEvalFCB eval_f,
	A4SqpEvalGCB eval_g,
	A4SqpEvalGradFCB eval_grad_f,
	A4SqpEvalJacGCB eval_jac_g,
	A4SqpEvalHCB eval_h
){
	struct A4SqpProblemInfo *p;
	int i;
	if(!a4sqp_qp_dimensions_fit(n,m,nele_jac) || nele_hess < 0
		|| !a4sqp_dense_square_fits(n) || a4sqp_hessian_lower_triangle_nnz(n) < 0){
		return NULL;
	}
	if(index_style != 0 && index_style != 1){
		return NULL;
	}
	if(n > 0 && (x_L == NULL || x_U == NULL)){
		return NULL;
	}
	if(m > 0 && (g_L == NULL || g_U == NULL || eval_g == NULL || eval_jac_g == NULL)){
		return NULL;
	}
	if(eval_f != NULL && eval_grad_f == NULL){
		return NULL;
	}
	p = A4SQP_NEW_CLEAR(struct A4SqpProblemInfo);
	if(p == NULL){
		return NULL;
	}
	p->n = n;
	p->m = m;
	p->nele_jac = nele_jac;
	p->nele_hess = nele_hess;
	p->index_style = index_style;
	p->eval_f = eval_f;
	p->eval_g = eval_g;
	p->eval_grad_f = eval_grad_f;
	p->eval_jac_g = eval_jac_g;
	p->eval_h = eval_h;
	p->obj_scaling = 1.0;
	p->opt = a4sqp_c_defaults;
	if(a4sqp_c_alloc_problem_arrays(p)){
		FreeA4SqpProblem(p);
		return NULL;
	}
	for(i = 0; i < n; ++i){
		p->x_l[i] = x_L[i];
		p->x_u[i] = x_U[i];
	}
	for(i = 0; i < m; ++i){
		p->g_l[i] = g_L[i];
		p->g_u[i] = g_U[i];
	}
	return p;
}

void FreeA4SqpProblem(A4SqpProblem problem){
	struct A4SqpProblemInfo *p = (struct A4SqpProblemInfo *)problem;
	if(p == NULL){
		return;
	}
	A4SQP_FREE(p->x_l);
	A4SQP_FREE(p->x_u);
	A4SQP_FREE(p->g_l);
	A4SQP_FREE(p->g_u);
	A4SQP_FREE(p->x_scale);
	A4SQP_FREE(p->g_scale);
	A4SQP_FREE(p);
}

enum A4SqpOptionIndex {
#define A4SQP_OPTION(ID,...) A4SQP_INDEX_##ID,
#define A4SQP_METADATA A4SQP_OPTION
#include "a4sqp_options.inc"
#undef A4SQP_METADATA
#undef A4SQP_OPTION
	A4SQP_INDEX_COUNT
};

/* Resolve LSQ choices against the actual build's metadata, including
 * whether LAPACK-backed continuation is available. */
static const char *a4sqp_lsq_choice(int index, const char *value){
	if(!value)return NULL;
	for(const char *const *choice = a4sqp_c_option_info[index].choices; *choice; ++choice){
		const char *s = value, *c = *choice;
		while(*s && toupper((unsigned char)*s) == *c){
			++s;
			++c;
		}
		if(!*s && !*c)return *choice;
	}
	return NULL;
}

/* Use the same option source for the pre-solve and for the SQP problem.
 * Problem construction can be expensive, so read just the LSQ subset first. */
const char *a4sqp_lsq_settings(A4SqpReadOption read_option, void *data, struct A4SqpLsqSettings *out){
	struct A4SqpLsqSettings settings = {0};
	struct A4SqpLsqOptions *opt = &settings.options;
#define VALUE(ID) read_option(data,A4SQP_INDEX_##ID,&a4sqp_c_option_info[A4SQP_INDEX_##ID])
#define CHOICE(ID) a4sqp_lsq_choice(A4SQP_INDEX_##ID,VALUE(ID).text)
	const char *mode = CHOICE(TRY_LSQ);
	const char *fallback = CHOICE(LSQ_FALLBACK_START);
	const char *linear_solver = CHOICE(LSQ_LINEAR_SOLVER);
	const char *damping = CHOICE(LSQ_DAMPING_UPDATE);
#undef CHOICE
	if(!mode)return "try_lsq";
	if(!fallback)return "lsq_fallback_start";
	if(!linear_solver)return "lsq_linear_solver";
	if(!damping)return "lsq_damping_update";
	settings.mode_name = mode;
	settings.automatic = a4sqp_c_streq(mode,"AUTO");
	settings.hessian = VALUE(HESS_MODE).text;
	settings.sqp_limit = (int)VALUE(MAX_ITER).number;
	settings.keep_improved = a4sqp_c_streq(fallback,"IMPROVED");
	settings.scaling_enabled = !a4sqp_c_streq(VALUE(SCALEOPT).text,"NONE");
	settings.scale_from_start = settings.scaling_enabled && a4sqp_c_streq(VALUE(VARIABLE_SCALE_PRIORITY).text,"START");
	settings.lower_inf = VALUE(NLP_LOWER_BOUND_INF).number;
	settings.upper_inf = VALUE(NLP_UPPER_BOUND_INF).number;
	opt->mode = a4sqp_c_streq(mode,"CONTINUATION") ? A4SQP_LSQ_MODE_CONTINUATION
		: a4sqp_c_streq(mode,"PROJECTED_NEWTON") ? A4SQP_LSQ_MODE_PROJECTED_NEWTON
		: a4sqp_c_streq(mode,"GAUSS") ? A4SQP_LSQ_MODE_GAUSS : A4SQP_LSQ_MODE_LM;
	opt->max_iter = (int)VALUE(LSQ_MAX_ITER).number;
	opt->max_backtrack = (int)VALUE(MAX_BACKTRACK).number;
	opt->grad_tol = VALUE(FEAS_TOL).number;
	opt->acceptable_tol = VALUE(ACCEPTABLE_ITER).number > 0 ? VALUE(ACCEPTABLE_TOL).number : 0.0;
	opt->step_tol = VALUE(STEP_TOL).number;
	opt->scaled_stationarity = VALUE(LSQ_SCALED_STATIONARITY).number != 0;
	opt->linear_solver = a4sqp_c_streq(linear_solver,"NORMAL")
		? A4SQP_LSQ_LINEAR_NORMAL : A4SQP_LSQ_LINEAR_DENSE_QR;
	opt->damping_update = a4sqp_c_streq(damping,"MINPACK") ? A4SQP_LSQ_DAMPING_MINPACK
		: a4sqp_c_streq(damping,"BOLD") ? A4SQP_LSQ_DAMPING_BOLD
		: a4sqp_c_streq(damping,"TRUST") ? A4SQP_LSQ_DAMPING_TRUST : A4SQP_LSQ_DAMPING_NIELSEN;
	opt->lambda_init = VALUE(LSQ_LAMBDA_INIT).number;
#undef VALUE
	*out = settings;
	return NULL;
}

const char *a4sqp_apply_options(A4SqpProblem problem, A4SqpReadOption read_option, void *data, int remaining){
	for(int i = 0; i < A4SQP_INDEX_COUNT; ++i){
		const struct A4SqpOptionInfo *info = &a4sqp_c_option_info[i];
		if(!info->problem_option)continue;
		struct A4SqpOptionValue value = read_option(data,i,info);
		if(i == A4SQP_INDEX_MAX_ITER && remaining > 0)value.number = remaining;
		char *key = (char *)info->keyword;
		A4SqpBool ok;
		switch(info->type){
		case A4SqpOptionInteger:
		case A4SqpOptionBool: ok = AddA4SqpIntOption(problem,key,(int)value.number); break;
		case A4SqpOptionNumber: ok = AddA4SqpNumOption(problem,key,value.number); break;
		case A4SqpOptionString: ok = AddA4SqpStrOption(problem,key,(char *)value.text); break;
		default: return key;
		}
		if(!ok)return key;
	}
	return NULL;
}

static int a4sqp_c_option_index(const char *keyword){
	for(int i = 0; i < A4SQP_INDEX_COUNT; ++i){
		if(a4sqp_c_streq(keyword,a4sqp_c_option_info[i].keyword))return i;
	}
	return -1;
}

static A4SqpBool a4sqp_c_assign_choice(char *dest, size_t capacity, const char *choice){
	if(!choice)return A4SQP_FALSE;
	size_t len = strlen(choice);
	if(len >= capacity)return A4SQP_FALSE;
	memcpy(dest,choice,len+1);
	return A4SQP_TRUE;
}

/* The public setters validate the type and resolve aliases first. Generate
 * direct member assignments so the compiler checks each destination. */
static A4SqpBool a4sqp_c_assign(struct A4SqpCOptions *opt, int index, double number, const char *text){
	switch(index){
#define A4SQP_SET_INT(KEY) opt->KEY = (int)number
#define A4SQP_SET_NUM(KEY) opt->KEY = number
#define A4SQP_SET_BOOL(KEY) opt->KEY = number != 0
#define A4SQP_SET_STR(KEY) return a4sqp_c_assign_choice(opt->KEY,sizeof(opt->KEY),text)
#define A4SQP_OPTION(ID,TYPE,KEY,...) case A4SQP_INDEX_##ID: A4SQP_SET_##TYPE(KEY); break;
#define A4SQP_METADATA(...)
#include "a4sqp_options.inc"
#undef A4SQP_METADATA
#undef A4SQP_OPTION
#undef A4SQP_SET_STR
#undef A4SQP_SET_BOOL
#undef A4SQP_SET_NUM
#undef A4SQP_SET_INT
	default: return A4SQP_FALSE;
	}
	return A4SQP_TRUE;
}

static const char *a4sqp_c_string_value(A4SqpProblem p, int index, const char *val){
	switch(index){
	case A4SQP_INDEX_HESS_MODE:
		return a4sqp_resolve_hessian(val,p->eval_h != NULL);
	case A4SQP_INDEX_EXACT_LAGRANGIAN_MULTIPLIERS:
		if(a4sqp_c_streq(val,"SIGNED_ROW_DUAL"))return "ROW_DUAL_SIGNED";
		if(a4sqp_c_streq(val,"UNSIGNED_ROW_DUAL"))return "ROW_DUAL";
		break;
	case A4SQP_INDEX_REDUCED_GRADIENT_POLISH_MODE:
	case A4SQP_INDEX_LSQ_VARIABLE_PROJECTION:
		if(index == A4SQP_INDEX_REDUCED_GRADIENT_POLISH_MODE && a4sqp_c_streq(val,"AUTO"))return "FALLBACK";
		if(a4sqp_c_streq(val,"FALSE") || a4sqp_c_streq(val,"0"))return "OFF";
		if(a4sqp_c_streq(val,"TRUE") || a4sqp_c_streq(val,"1"))return "ON";
		break;
	}
	return val;
}

A4SqpBool AddA4SqpStrOption(A4SqpProblem p, char *keyword, char *val){
	if(!p || !keyword || !val)return A4SQP_FALSE;
	if(a4sqp_c_streq(keyword,"hessian_approximation"))keyword = "hessian";
	int index = a4sqp_c_option_index(keyword);
	if(index < 0 || a4sqp_c_option_info[index].type != A4SqpOptionString)return A4SQP_FALSE;
	const char *value = a4sqp_c_string_value(p,index,val);
	for(const char *const *choice = a4sqp_c_option_info[index].choices; *choice; ++choice){
		if(!a4sqp_c_streq(value,*choice))continue;
		if(!a4sqp_c_assign(&p->opt,index,0,*choice))return A4SQP_FALSE;
		if(index == A4SQP_INDEX_REDUCED_GRADIENT_POLISH_MODE){
			p->opt.reduced_gradient_polish = a4sqp_c_streq(value,"FALLBACK") ? 2 : a4sqp_c_streq(value,"ON");
		}
		return A4SQP_TRUE;
	}
	return A4SQP_FALSE;
}

/* The parameter editor's ranges are narrower than the historical C API
 * for some options. Preserve the C API's open endpoints and dependencies. */
static int a4sqp_c_valid_number(const struct A4SqpCOptions *opt, int index, double value){
	const struct A4SqpOptionInfo *info = &a4sqp_c_option_info[index];
	switch(index){
	case A4SQP_INDEX_ELASTIC_PENALTY_MAX:
		return value >= opt->elastic_penalty;
	case A4SQP_INDEX_FILTER_MARGIN:
	case A4SQP_INDEX_RESTORATION_IMPROVE:
	case A4SQP_INDEX_RESTORATION_MARGIN:
	case A4SQP_INDEX_RESTORATION_HANDOFF_REDUCTION:
		return value >= info->lower && value < 1.0;
	case A4SQP_INDEX_TRUST_TINY_ALPHA:
		return value >= info->lower && value <= info->upper;
	case A4SQP_INDEX_ELASTIC_PENALTY_GROWTH:
	case A4SQP_INDEX_RESTORATION_REENTRY_FACTOR:
	case A4SQP_INDEX_TRUST_TINY_RADIUS_FACTOR:
	case A4SQP_INDEX_HESS_REG:
	case A4SQP_INDEX_HESS_FALLBACK_RATIO:
	case A4SQP_INDEX_BOUND_PUSH:
	case A4SQP_INDEX_LSQ_LAMBDA_INIT:
	case A4SQP_INDEX_QP_TIME_LIMIT:
		return value >= info->lower;
	default: return 1;
	}
}

A4SqpBool AddA4SqpNumOption(A4SqpProblem p, char *keyword, A4SqpNumber val){
	if(!p || !keyword || !isfinite(val))return A4SQP_FALSE;
	if(a4sqp_c_streq(keyword,"tol")){
		p->opt.feas_tol = p->opt.step_tol = val;
		return A4SQP_TRUE;
	}
	if(a4sqp_c_streq(keyword,"constr_viol_tol"))keyword = "feas_tol";
	int index = a4sqp_c_option_index(keyword);
	if(index < 0 || a4sqp_c_option_info[index].type != A4SqpOptionNumber
		|| !a4sqp_c_valid_number(&p->opt,index,val))return A4SQP_FALSE;
	return a4sqp_c_assign(&p->opt,index,val,NULL);
}

A4SqpBool AddA4SqpIntOption(A4SqpProblem p, char *keyword, A4SqpInt val){
	if(!p || !keyword)return A4SQP_FALSE;
	if(a4sqp_c_streq(keyword,"print_level"))keyword = "verbosity";
	int index = a4sqp_c_option_index(keyword);
	if(index < 0)return A4SQP_FALSE;
	const struct A4SqpOptionInfo *info = &a4sqp_c_option_info[index];
	if(info->type != A4SqpOptionInteger && info->type != A4SqpOptionBool)return A4SQP_FALSE;
	switch(index){
	case A4SQP_INDEX_ACTIVE_BOUND_RESTORATION:
		return A4SQP_TRUE; /* Retired, retained for old parameter sets. */
	case A4SQP_INDEX_REDUCED_GRADIENT_POLISH:
		return AddA4SqpStrOption(p,"reduced_gradient_polish_mode",val ? "ON" : "OFF");
	case A4SQP_INDEX_CONSTRAINT_PROBE_LIMIT:
		if(val < info->lower || val > info->upper)return A4SQP_FALSE;
		break;
	case A4SQP_INDEX_SOC_MAX_ITER:
	case A4SQP_INDEX_RESTORATION_TRIGGER_ITER:
	case A4SQP_INDEX_RESTORATION_MAX_ITER:
	case A4SQP_INDEX_QP_ITERATION_LIMIT:
		if(val < info->lower)return A4SQP_FALSE;
		break;
	}
	return a4sqp_c_assign(&p->opt,index,val,NULL);
}

A4SqpBool OpenA4SqpOutputFile(A4SqpProblem problem, char *file_name, A4SqpInt print_level){
	(void)problem;
	(void)file_name;
	(void)print_level;
	return A4SQP_FALSE;
}

A4SqpBool SetA4SqpProblemScaling(
	A4SqpProblem problem,
	A4SqpNumber obj_scaling,
	A4SqpNumber *x_scaling,
	A4SqpNumber *g_scaling
){
	struct A4SqpProblemInfo *p = (struct A4SqpProblemInfo *)problem;
	int i;
	if(p == NULL || !isfinite(obj_scaling)){
		return A4SQP_FALSE;
	}
	p->obj_scaling = obj_scaling;
	A4SQP_FREE(p->x_scale);
	A4SQP_FREE(p->g_scale);
	p->x_scale = NULL;
	p->g_scale = NULL;
	if(x_scaling != NULL && p->n > 0){
		p->x_scale = A4SQP_NEW_ARRAY_OR_NULL(double,p->n);
		if(p->x_scale == NULL){
			return A4SQP_FALSE;
		}
		for(i = 0; i < p->n; ++i){
			p->x_scale[i] = a4sqp_c_safe_scale(x_scaling[i]);
		}
	}
	if(g_scaling != NULL && p->m > 0){
		p->g_scale = A4SQP_NEW_ARRAY_OR_NULL(double,p->m);
		if(p->g_scale == NULL){
			return A4SQP_FALSE;
		}
		for(i = 0; i < p->m; ++i){
			p->g_scale[i] = a4sqp_c_safe_scale(g_scaling[i]);
		}
	}
	return A4SQP_TRUE;
}

A4SqpBool SetA4SqpIntermediateCallback(A4SqpProblem problem, A4SqpIntermediateCB intermediate_cb){
	struct A4SqpProblemInfo *p = (struct A4SqpProblemInfo *)problem;
	if(p == NULL){
		return A4SQP_FALSE;
	}
	p->intermediate_cb = intermediate_cb;
	return A4SQP_TRUE;
}

A4SqpIndex GetA4SqpOptionCount(void){
	return A4SQP_INDEX_COUNT;
}

A4SqpBool GetA4SqpOptionInfo(A4SqpIndex index, struct A4SqpOptionInfo *info){
	if(index < 0 || index >= GetA4SqpOptionCount() || info == NULL){
		return A4SQP_FALSE;
	}
	*info = a4sqp_c_option_info[index];
	return A4SQP_TRUE;
}

A4SqpBool GetA4SqpOptionInfoByName(char *keyword, struct A4SqpOptionInfo *info){
	return GetA4SqpOptionInfo(a4sqp_c_option_index(keyword),info);
}

/* Check the base before subtracting it, including for INT_MIN. */
static int a4sqp_c_valid_index(int index, int base, int count){
	return index >= base && index - base < count;
}

/* A callback may rewrite coordinates on a values request. Check both
 * passes for Jacobians and Hessians, including explicit zero entries. */
static int a4sqp_c_valid_entries(const struct A4SqpProblemInfo *p, int nrows, int nnz,
		const A4SqpIndex *row, const A4SqpIndex *col, const double *values){
	for(int k = 0; k < nnz; ++k){
		if(!a4sqp_c_valid_index(row[k],p->index_style,nrows)
			|| !a4sqp_c_valid_index(col[k],p->index_style,p->n)
			|| (values && !isfinite(values[k]))) return 0;
	}
	return 1;
}

static int a4sqp_c_eval_jacobian(const struct A4SqpProblemInfo *p, double *x, A4SqpBool new_x,
		int nnz, A4SqpIndex *row, A4SqpIndex *col, double *values, void *user){
	for(int k = 0; k < nnz; ++k){
		if(values) values[k] = NAN;
		else row[k] = col[k] = -1;
	}
	return p->eval_jac_g(p->n,x,new_x,p->m,nnz,row,col,values,user)
		&& a4sqp_c_valid_entries(p,p->m,nnz,row,col,values);
}

static int a4sqp_c_view_jacobian(struct A4SqpCSolve *solve, const double *x){
	struct A4SqpProblemInfo *p = solve->problem;
	struct A4SqpView *view = &solve->view;
	const int nnz = p->nele_jac, m = p->m;
	if(a4sqp_view_prepare_jacobian(view,nnz))return 1;
	/* Even an empty Jacobian needs a non-null values request. */
	const int size = nnz ? nnz : 1;
	if(!solve->jac_rows)solve->jac_rows = A4SQP_NEW_ARRAY(A4SqpIndex,size);
	if(!solve->jac_cols)solve->jac_cols = A4SQP_NEW_ARRAY(A4SqpIndex,size);
	if(!solve->jac_values)solve->jac_values = A4SQP_NEW_ARRAY(double,size);
	if(!solve->jac_next)solve->jac_next = A4SQP_NEW_ARRAY(int32,m);
	if(!solve->jac_rows || !solve->jac_cols || !solve->jac_values || !solve->jac_next)return 1;
	A4SqpIndex *irow = solve->jac_rows, *jcol = solve->jac_cols;
	double *jac = solve->jac_values;
	int32 *next = solve->jac_next;
	int i, k;
	if(!a4sqp_c_eval_jacobian(p,(double *)x,A4SQP_FALSE,nnz,irow,jcol,NULL,solve->user_data)
		|| !a4sqp_c_eval_jacobian(p,(double *)x,A4SQP_FALSE,nnz,irow,jcol,jac,solve->user_data)
	){
		++view->derivative_errors;
		solve->callback_error = 1;
		return 0;
	}
	for(i = 0; i <= m; ++i){
		view->jac_row_start[i] = 0;
	}
	for(k = 0; k < nnz; ++k){
		int row = irow[k] - p->index_style;
		++view->jac_row_start[row + 1];
	}
	for(i = 0; i < m; ++i){
		view->jac_row_start[i + 1] += view->jac_row_start[i];
	}
	for(i = 0; i < m; ++i){
		next[i] = view->jac_row_start[i];
	}
	for(k = 0; k < nnz; ++k){
		int row = irow[k] - p->index_style;
		int col = jcol[k] - p->index_style;
		int pos = next[row]++;
		view->jac_col_index[pos] = col;
		view->jac_value[pos] = jac[k];
		view->scaled_jac_value[pos] = view->rel_scale[row] * jac[k] * view->var_scale[col];
	}
	return 0;
}

static int a4sqp_c_view_values(struct A4SqpCSolve *solve, const double *x){
	struct A4SqpProblemInfo *p = solve->problem;
	struct A4SqpView *view = &solve->view;
	int i;

	const int n = p->n, m = p->m;
	solve->view_valid = 0;
	solve->stationarity_valid = 0;
	solve->projection_valid = 0;
	solve->trial_jacobian_ready = 0;
	if(a4sqp_view_prepare(view,n,m,0))return 1;
	for(i = 0; i < n; ++i){
		double scale = p->x_scale ? p->x_scale[i] : 1.0;
		if(solve->scale_start){
			scale = a4sqp_start_nominal(solve->scale_start[i],scale);
		}
		double lower = a4sqp_lower_bound(p->x_l[i],p->opt.nlp_lower_bound_inf);
		double upper = a4sqp_upper_bound(p->x_u[i],p->opt.nlp_upper_bound_inf);
		view->var_value[i] = x[i];
		view->var_lower[i] = lower;
		view->var_upper[i] = upper;
		view->var_nominal[i] = scale;
		view->var_fixed[i] = 0;
		view->var_scale[i] = scale;
		view->scaled_var_value[i] = x[i] / scale;
		view->scaled_var_lower[i] = a4sqp_core_is_lower_inf(lower) ? A4SQP_NO_LOWER_BOUND : lower / scale;
		view->scaled_var_upper[i] = a4sqp_core_is_upper_inf(upper) ? A4SQP_NO_UPPER_BOUND : upper / scale;
		view->obj_gradient[i] = 0.0;
		view->scaled_obj_gradient[i] = 0.0;
	}
	if(solve->has_objective){
		double obj = 0.0;
		if(!p->eval_f(n,(double *)x,A4SQP_TRUE,&obj,solve->user_data)){
			++view->obj_calc_errors;
			solve->callback_error = 1;
			return 0;
		}
		if(!isfinite(obj)){
			++view->obj_calc_errors;
			solve->callback_error = 1;
			return 0;
		}
		view->obj_value = p->obj_scaling * obj;
		if(!isfinite(view->obj_value)){
			++view->obj_calc_errors;
			solve->callback_error = 1;
			return 0;
		}
	}else{
		view->obj_value = 0.0;
	}
	if(m > 0){
		if(!p->eval_g(n,(double *)x,!solve->has_objective,m,view->rel_residual,solve->user_data)){
			++view->calc_errors;
			solve->callback_error = 1;
			return 0;
		}
		for(i = 0; i < m; ++i){
			double rscale = p->g_scale != NULL ? p->g_scale[i] : 1.0;
			double lower = a4sqp_lower_bound(p->g_l[i],p->opt.nlp_lower_bound_inf);
			double upper = a4sqp_upper_bound(p->g_u[i],p->opt.nlp_upper_bound_inf);
			if(!isfinite(view->rel_residual[i])){
				++view->calc_errors;
				solve->callback_error = 1;
				return 0;
			}
			view->rel_kind[i] = (
				!a4sqp_core_is_lower_inf(lower)
				&& !a4sqp_core_is_upper_inf(upper)
				&& fabs(lower - upper) <= p->opt.feas_tol
			) ? A4SQP_REL_KIND_EQUALITY : A4SQP_REL_KIND_INEQUALITY;
			view->rel_lower[i] = lower;
			view->rel_upper[i] = upper;
			view->rel_nominal[i] = 1.0;
			view->rel_scale[i] = rscale;
			view->scaled_rel_residual[i] = view->rel_residual[i] * rscale;
			view->scaled_rel_lower[i] = a4sqp_core_is_lower_inf(lower) ? A4SQP_NO_LOWER_BOUND : lower * rscale;
			view->scaled_rel_upper[i] = a4sqp_core_is_upper_inf(upper) ? A4SQP_NO_UPPER_BOUND : upper * rscale;
		}
	}
	return 0;
}

static int a4sqp_c_view_gradient(struct A4SqpCSolve *solve, const double *x){
	struct A4SqpProblemInfo *p = solve->problem;
	struct A4SqpView *view = &solve->view;
	if(!solve->has_objective || !p->n)return 0;
	if(!p->eval_grad_f(p->n,(double *)x,A4SQP_FALSE,view->obj_gradient,solve->user_data))return 1;
	for(int i = 0; i < p->n; ++i){
		if(!isfinite(view->obj_gradient[i]))return 1;
		view->obj_gradient[i] *= p->obj_scaling;
		view->scaled_obj_gradient[i] = view->obj_gradient[i] * view->var_scale[i];
		if(!isfinite(view->scaled_obj_gradient[i]))return 1;
	}
	return 0;
}

static int a4sqp_c_build_view(struct A4SqpCSolve *solve, const double *x, enum A4SqpViewRequest request){
	struct A4SqpProblemInfo *p = solve->problem;
	struct A4SqpView *view = &solve->view;
	if(request != A4SQP_VIEW_COMPLETE){
		if(a4sqp_c_view_values(solve,x))return 1;
		if(solve->callback_error)return 0;
	}else if(solve->view_valid){
		return 0;
	}

	/* Supplied row scales (including ASCEND's presolve scales) are fixed.
	 * For row norms the merit itself depends on the trial Jacobian. */
	int rescale = !p->g_scale && !a4sqp_c_streq(p->opt.scaleopt,"NONE");
	if(request == A4SQP_VIEW_VIOLATION)return 0;
	if(request == A4SQP_VIEW_TRIAL){
		if(!p->m || !rescale || a4sqp_c_streq(p->opt.scaleopt,"RELNOM"))return 0;
	}else if(a4sqp_c_view_gradient(solve,x)){
		++view->obj_derivative_errors;
		solve->callback_error = 1;
		return 0;
	}
	if(!solve->trial_jacobian_ready){
		if(p->m && a4sqp_c_view_jacobian(solve,x))return 1;
		if(view->derivative_errors)return 0;
		if(rescale && a4sqp_view_apply_scaling(view,p->opt.scaleopt))return 1;
		solve->trial_jacobian_ready = 1;
	}
	solve->view_valid = request != A4SQP_VIEW_TRIAL;
	return 0;
}

static double a4sqp_c_view_violation(const struct A4SqpView *view, double *max_violation){
	return a4sqp_core_view_violation(view,max_violation,NULL);
}

static double a4sqp_c_original_max_violation(const struct A4SqpView *view){
	double largest = 0.0;
	for(int row = 0; row < view->n_rel; ++row){
		double value = view->rel_residual[row];
		if(!a4sqp_core_is_lower_inf(view->rel_lower[row])){
			largest = fmax(largest,view->rel_lower[row] - value);
		}
		if(!a4sqp_core_is_upper_inf(view->rel_upper[row])){
			largest = fmax(largest,value - view->rel_upper[row]);
		}
	}
	return largest;
}

static const double *a4sqp_c_stationarity_multipliers(struct A4SqpCSolve *solve){
	struct A4SqpCoreView core;
	if(
		solve == NULL
		|| solve->problem == NULL
		|| !solve->has_objective
		|| solve->problem->m <= 0
		|| solve->lambda == NULL
	){
		return solve != NULL ? solve->lambda : NULL;
	}
	if(
		!solve->problem->opt.kkt_convergence
		&& !a4sqp_c_streq(solve->problem->opt.hessian,"EXACT_LAGRANGIAN")
	){
		return solve->lambda;
	}
	if(solve->stationarity_valid && solve->stationarity_tol == solve->problem->opt.feas_tol){
		return solve->lambda_est.lambda;
	}
	solve->stationarity_valid = 0;
	a4sqp_view_get_core(&solve->view,&core);
	core.has_objective = solve->has_objective;
	if(a4sqp_core_multiplier_estimate_recover_stationarity(
		&solve->lambda_est,
		&core,
		solve->problem->opt.feas_tol
	)){
		return solve->lambda;
	}
	if(solve->lambda_est.lambda == NULL || solve->lambda_est.n != solve->problem->m){
		return solve->lambda;
	}
	solve->stationarity_tol = solve->problem->opt.feas_tol;
	solve->stationarity_valid = solve->view_valid && !solve->callback_error;
	return solve->lambda_est.lambda;
}

/* The usual least-squares multiplier estimate minimizes a different norm
 * from the infinity norm used for convergence. Near the acceptable cutoff,
 * try a sign-constrained minimax fit and verify the complete KKT residual. */
static double *a4sqp_c_refit_kkt(struct A4SqpCSolve *solve, struct A4SqpKktResidual *residual){
	struct A4SqpProblemInfo *p = solve->problem;
	if(!p->opt.kkt_convergence || !solve->has_objective || p->m <= 0 || p->n <= 0
		|| !solve->accepted_step_count || p->opt.acceptable_iter <= 0
		|| residual->primal_inf > p->opt.feas_tol || residual->kkt_error <= p->opt.acceptable_tol
		|| residual->kkt_error > 2.0 * p->opt.acceptable_tol
	){
		return NULL;
	}
	struct A4SqpQpSolveOptions options = {0};
	options.time_limit = p->opt.qp_time_limit;
	options.iteration_limit = p->opt.qp_iteration_limit;
	double *fit = A4SQP_NEW_ARRAY(double,(size_t)p->m+1);
	if(fit && a4sqp_qp_fit_stationarity(&solve->view,p->opt.feas_tol,&options,fit)
		&& fit[p->m] <= p->opt.acceptable_tol
	){
		struct A4SqpKktResidual check;
		a4sqp_core_kkt_error(&solve->view,1,fit,p->opt.feas_tol,&check);
		if(check.lambda_sign == 1 && check.kkt_error <= p->opt.acceptable_tol){
			*residual = check;
			return fit;
		}
	}
	A4SQP_FREE(fit);
	return NULL;
}

static void a4sqp_c_update_kkt_stats(struct A4SqpCSolve *solve){
	struct A4SqpKktResidual residual;
	struct A4SqpCoreBoundStats bound_stats;
	const double *stat_lambda;
	if(solve == NULL || solve->problem == NULL){
		return;
	}
	/* KKT reporting may use recovered stationarity multipliers, but those
	 * estimates must not overwrite the QP row duals used by subsequent Hessian
	 * construction.
	 */
	stat_lambda = a4sqp_c_stationarity_multipliers(solve);
	a4sqp_core_kkt_error(
		&solve->view,
		solve->has_objective,
		stat_lambda,
		solve->problem->opt.feas_tol,
		&residual
	);
	double *fit = a4sqp_c_refit_kkt(solve,&residual);
	if(fit) stat_lambda = fit;
	solve->problem->stats.kkt_error = residual.kkt_error;
	solve->problem->stats.dual_infeasibility_inf = residual.dual_inf;
	solve->problem->stats.complementarity_inf = residual.complementarity_inf;
	solve->problem->stats.kkt_lambda_sign = residual.lambda_sign;
	if(!a4sqp_core_bound_stats(
		&solve->view,
		solve->has_objective,
		stat_lambda,
		residual.lambda_sign != 0 ? (double)residual.lambda_sign : 1.0,
		solve->problem->opt.feas_tol,
		&bound_stats
	)){
		solve->problem->stats.bound_lower_active = bound_stats.lower_active;
		solve->problem->stats.bound_upper_active = bound_stats.upper_active;
		solve->problem->stats.bound_fixed_active = bound_stats.fixed_active;
		solve->problem->stats.bound_worst_index = bound_stats.worst_index;
		solve->problem->stats.bound_stationarity_inf = bound_stats.stationarity_inf;
		solve->problem->stats.bound_worst_lagrangian_gradient = bound_stats.worst_lagrangian_gradient;
	}
	A4SQP_FREE(fit);
}

static int a4sqp_c_hess_reset_identity(struct A4SqpCSolve *solve, double diag){
	return a4sqp_dense_hessian_reset_identity(&solve->hess,solve->problem->n,diag);
}

static int a4sqp_c_hess_add_scaled_equality_normal_matrix(
	const struct A4SqpView *view,
	double scale,
	double *target
){
	int row;
	if(view == NULL || target == NULL || view->n_var <= 0 || view->n_rel <= 0 || !isfinite(scale) || scale == 0.0){
		return 1;
	}
	for(row = 0; row < view->n_rel; ++row){
		int k1;
		if(view->rel_kind == NULL || view->rel_kind[row] != A4SQP_REL_KIND_EQUALITY){
			continue;
		}
		for(k1 = view->jac_row_start[row]; k1 < view->jac_row_start[row + 1]; ++k1){
			int k2;
			int col1 = view->jac_col_index[k1];
			double jac1 = view->scaled_jac_value[k1];
			if(col1 < 0 || col1 >= view->n_var || !isfinite(jac1)){
				continue;
			}
			for(k2 = view->jac_row_start[row]; k2 < view->jac_row_start[row + 1]; ++k2){
				int col2 = view->jac_col_index[k2];
				double jac2 = view->scaled_jac_value[k2];
				if(col2 < 0 || col2 >= view->n_var || !isfinite(jac2)){
					continue;
				}
				target[(size_t)col1 * (size_t)view->n_var + (size_t)col2] += scale * jac1 * jac2;
			}
		}
	}
	return 0;
}

static double a4sqp_c_hess_regularize_equality_normal(struct A4SqpCSolve *solve, double min_diag){
	double *candidate = NULL;
	double beta = 0.0;
	double scale = 1.0;
	int i;
	int n;
	int tries;
	int has_equality = 0;
	if(solve == NULL || solve->problem == NULL || solve->hess.dense == NULL){
		return -1.0;
	}
	n = solve->problem->n;
	if(n <= 0 || solve->problem->m <= 0 || solve->view.n_rel <= 0){
		return -1.0;
	}
	for(i = 0; i < solve->view.n_rel; ++i){
		if(solve->view.rel_kind != NULL && solve->view.rel_kind[i] == A4SQP_REL_KIND_EQUALITY){
			has_equality = 1;
			break;
		}
	}
	if(!has_equality){
		return -1.0;
	}
	if(!isfinite(min_diag) || min_diag < 0.0){
		min_diag = 1e-8;
	}
	for(size_t k = 0; k < (size_t)n * n; ++k){
		double value = solve->hess.dense[k];
		if(!isfinite(value)){
			value = 0.0;
		}
		if(fabs(value) > scale){
			scale = fabs(value);
		}
	}
	candidate = A4SQP_NEW_ARRAY_OR_NULL(double,(size_t)n * (size_t)n);
	if(candidate == NULL){
		return -1.0;
	}
	for(tries = 0; tries < 12; ++tries){
		memcpy(candidate,solve->hess.dense,(size_t)n * (size_t)n * sizeof(*candidate));
		if(beta > 0.0){
			(void)a4sqp_c_hess_add_scaled_equality_normal_matrix(&solve->view,beta,candidate);
		}
		if(a4sqp_hessian_dense_try_cholesky(candidate,n,0.0,min_diag)){
			memcpy(solve->hess.dense,candidate,(size_t)n * (size_t)n * sizeof(*candidate));
			A4SQP_FREE(candidate);
			return beta;
		}
		if(beta <= 0.0){
			beta = fmax(min_diag,1e-8 * scale);
		}else{
			beta *= 10.0;
		}
	}
	A4SQP_FREE(candidate);
	return -1.0;
}

static void a4sqp_c_project_x_to_bounds(const struct A4SqpProblemInfo *p, double *x){
	int i;
	double bound_push;
	if(p == NULL || x == NULL){
		return;
	}
	bound_push = p->opt.bound_push;
	for(i = 0; i < p->n; ++i){
		double lower = a4sqp_lower_bound(p->x_l[i],p->opt.nlp_lower_bound_inf);
		double upper = a4sqp_upper_bound(p->x_u[i],p->opt.nlp_upper_bound_inf);
		if(!a4sqp_core_is_lower_inf(lower) && x[i] < lower){
			x[i] = (!a4sqp_core_is_upper_inf(upper) && lower + bound_push > upper)
				? lower
				: lower + bound_push;
		}
		if(!a4sqp_core_is_upper_inf(upper) && x[i] > upper){
			x[i] = (!a4sqp_core_is_lower_inf(lower) && upper - bound_push < lower)
				? upper
				: upper - bound_push;
		}
	}
}

static double a4sqp_c_hess_dense_inf_norm(const double *hess, int n){
	double norm = 0.0;
	int i;
	int j;
	if(hess == NULL || n <= 0){
		return 0.0;
	}
	for(i = 0; i < n; ++i){
		double row_sum = 0.0;
		for(j = 0; j < n; ++j){
			double value = hess[(size_t)i * (size_t)n + (size_t)j];
			if(!isfinite(value)){
				value = 0.0;
			}
			row_sum += fabs(value);
		}
		if(row_sum > norm){
			norm = row_sum;
		}
	}
	return norm;
}

static double a4sqp_c_hess_regularize_psd(struct A4SqpCSolve *solve){
	double min_diag;
	double normal_reg;
	if(solve == NULL){
		return 0.0;
	}
	min_diag = solve->problem->opt.hess_reg;
	normal_reg = a4sqp_c_hess_regularize_equality_normal(solve,min_diag);
	if(normal_reg >= 0.0){
		solve->hess.last_reg = normal_reg;
		return normal_reg;
	}
	return a4sqp_dense_hessian_regularize_psd(&solve->hess,min_diag);
}

static int a4sqp_c_uses_exact_hessian(const struct A4SqpProblemInfo *p){
	return p != NULL
		&& p->eval_h != NULL
		&& (
			a4sqp_c_streq(p->opt.hessian,"EXACT_OBJ")
			|| a4sqp_c_streq(p->opt.hessian,"EXACT_LAGRANGIAN")
		);
}

/* Estimate row Hessians in physical coordinates. Keep each row separate so
 * its multiplier can change while the Jacobian remains locally affine. */
#define A4SQP_PROBE_MAX_VARIABLES 9

static int a4sqp_c_probe_jacobian(struct A4SqpCSolve *solve, double *point,
		int nnz, A4SqpIndex *row, A4SqpIndex *col, double *values, double *dense){
	struct A4SqpProblemInfo *p = solve->problem;
	--solve->probe_calls_left;
	if(!a4sqp_c_eval_jacobian(p,point,A4SQP_TRUE,nnz,row,col,values,solve->user_data)) return 0;
	if(!values || !dense) return 1;
	memset(dense,0,(size_t)p->m*p->n*sizeof(double));
	for(int k = 0; k < nnz; ++k){
		dense[(size_t)(row[k]-p->index_style)*p->n + (col[k]-p->index_style)] += values[k];
	}
	return 1;
}

static int a4sqp_c_refresh_row_hessians(struct A4SqpCSolve *solve, const double *x,
		const double *current, double *lower_jac, double *upper_jac, double *hessians){
	struct A4SqpProblemInfo *p = solve->problem;
	int n = p->n;
	size_t entries = (size_t)p->m*n;
	/* Preflight includes the structure request and restoring the caller's point. */
	if(solve->probe_calls_left < 2*n+2) return 0;
	const int nnz = p->nele_jac;
	A4SqpIndex *row = A4SQP_NEW_ARRAY(A4SqpIndex,nnz);
	A4SqpIndex *col = A4SQP_NEW_ARRAY(A4SqpIndex,nnz);
	double *values = A4SQP_NEW_ARRAY(double,nnz);
	int ok = 0;
	if(row && col && values){
		double point[A4SQP_PROBE_MAX_VARIABLES];
		memcpy(point,x,n*sizeof(double));
		int have_structure = a4sqp_c_probe_jacobian(solve,point,nnz,row,col,NULL,NULL);
		ok = have_structure;
		memset(hessians,0,entries*n*sizeof(double));
		for(int j = 0; ok && j < n; ++j){
			double step = 1e-5*fmax(1.0,fabs(x[j]));
			double lower = fmax(x[j]-step,solve->view.var_lower[j]);
			double upper = fmin(x[j]+step,solve->view.var_upper[j]);
			if(upper <= lower) continue;
			point[j] = lower;
			if(lower == x[j]) memcpy(lower_jac,current,entries*sizeof(double));
			else ok = a4sqp_c_probe_jacobian(solve,point,nnz,row,col,values,lower_jac);
			point[j] = upper;
			if(upper == x[j]) memcpy(upper_jac,current,entries*sizeof(double));
			else if(ok) ok = a4sqp_c_probe_jacobian(solve,point,nnz,row,col,values,upper_jac);
			point[j] = x[j];
			for(size_t k = 0; ok && k < entries; ++k){
				hessians[k*n+j] = (upper_jac[k]-lower_jac[k])/(upper-lower);
				ok = isfinite(hessians[k*n+j]);
			}
		}
		if(!a4sqp_c_probe_jacobian(solve,point,nnz,row,col,have_structure ? values : NULL,NULL)){
			solve->callback_error = 1;
			ok = 0;
		}
	}
	A4SQP_FREE(values);
	A4SQP_FREE(col);
	A4SQP_FREE(row);
	return ok;
}

static int a4sqp_c_add_constraint_curvature(struct A4SqpCSolve *solve, const double *x){
	struct A4SqpProblemInfo *p = solve->problem;
	int n = p->n;
	if(!solve->probe_calls_left && !solve->row_hessians_valid) return 0;
	if(!solve->lambda || n <= 0 || n > A4SQP_PROBE_MAX_VARIABLES || p->m <= 0 || p->nele_jac <= 0) return 0;
	/* Bound the optional dense cache to 1 MiB and the sparse scratch separately. */
	if((size_t)p->m > (131072u-n)/(n*(n+3)) || p->nele_jac > 131072) return 0;
	int r = 0;
	while(r < p->m && solve->lambda[r] == 0.0) ++r;
	if(r == p->m) return 0;
	size_t entries = (size_t)p->m*n;
	if(!solve->row_hessian_cache){
		if(solve->probe_calls_left < 2*n+2) return 0;
		solve->row_hessian_cache = A4SQP_NEW_ARRAY(double,n+entries*(n+3));
		if(!solve->row_hessian_cache) return 0;
	}
	double *anchor = solve->row_hessian_cache;
	double *anchor_jac = anchor+n, *current = anchor_jac+entries;
	double *lower_jac = current+entries, *hessians = lower_jac+entries;
	memset(current,0,entries*sizeof(double));
	for(r = 0; r < p->m; ++r){
		for(int k = solve->view.jac_row_start[r]; k < solve->view.jac_row_start[r+1]; ++k){
			int col = solve->view.jac_col_index[k];
			if(col < 0 || col >= n) return 0;
			current[r*n+col] += solve->view.jac_value[k];
		}
	}
	for(size_t k = 0; solve->row_hessians_valid && k < entries; ++k){
		double predicted = anchor_jac[k];
		for(int j = 0; j < n; ++j) predicted += hessians[k*n+j]*(x[j]-anchor[j]);
		double tolerance = 1e-5*fmax(1.0,fmax(fabs(current[k]),fabs(anchor_jac[k])));
		if(!isfinite(predicted) || fabs(predicted-current[k]) > tolerance) solve->row_hessians_valid = 0;
	}
	if(!solve->row_hessians_valid){
		if(!a4sqp_c_refresh_row_hessians(solve,x,current,lower_jac,anchor_jac,hessians)) return 0;
		memcpy(anchor,x,n*sizeof(double));
		memcpy(anchor_jac,current,entries*sizeof(double));
		solve->row_hessians_valid = 1;
	}
	double correction[A4SQP_PROBE_MAX_VARIABLES*A4SQP_PROBE_MAX_VARIABLES];
	for(int i = 0; i < n; ++i){
		for(int j = 0; j < n; ++j){
			double value = 0.0;
			for(r = 0; r < p->m; ++r){
				const double *row = hessians+(size_t)r*n*n;
				value -= solve->lambda[r]*solve->view.rel_scale[r]*0.5*(row[i*n+j]+row[j*n+i]);
			}
			double objective = p->nele_hess > 0 ? solve->hess.dense[i*n+j] : 0.0;
			correction[i*n+j] = objective + value*solve->view.var_scale[i]*solve->view.var_scale[j];
			if(!isfinite(correction[i*n+j])) return 0;
		}
	}
	memcpy(solve->hess.dense,correction,n*n*sizeof(double));
	return 1;
}

static void a4sqp_c_regularize_exact_model(struct A4SqpCSolve *solve){
	solve->exact_hess_norm_inf = a4sqp_c_hess_dense_inf_norm(solve->hess.dense,solve->problem->n);
	solve->problem->stats.regularization_size = a4sqp_c_hess_regularize_psd(solve);
	if(solve->exact_hess_norm_inf > 0.0 && isfinite(solve->exact_hess_norm_inf)){
		solve->exact_hess_reg_ratio = solve->hess.last_reg / fmax(1.0,solve->exact_hess_norm_inf);
	}else{
		solve->exact_hess_reg_ratio = solve->hess.last_reg;
	}
}

static int a4sqp_c_assemble_exact(struct A4SqpCSolve *solve, const double *x,
		struct A4SqpStepHessian *step, int nnz, int *rows, int *cols, double *values){
	struct A4SqpProblemInfo *p = solve->problem;
	int n = p->n;
	/* Normalise once for both representations. Preserve callback order
	 * when summing duplicates, including entries from opposite triangles. */
	for(int k = 0; k < nnz; ++k){
		int i = rows[k] - p->index_style;
		int j = cols[k] - p->index_style;
		rows[k] = i >= j ? i : j;
		cols[k] = i >= j ? j : i;
		values[k] *= solve->view.var_scale[i] * solve->view.var_scale[j];
	}
	/* Correction solves and small constraint-curvature probes need dense
	 * access. Leave all shifts and equality-normal regularization to them. */
	if(step && (n > A4SQP_PROBE_MAX_VARIABLES || (!solve->probe_calls_left && !solve->row_hessians_valid))){
		int ok = a4sqp_hessian_try_band(&solve->sparse,n,nnz,rows,cols,values,p->opt.hess_reg);
		if(ok < 0)return 1;
		if(ok){
			step->is_sparse = 1;
			step->start = solve->sparse.start;
			step->index = solve->sparse.index;
			step->value = solve->sparse.value;
			step->nnz = step->start[n];
			solve->hess.last_reg = solve->exact_hess_reg_ratio = p->stats.regularization_size = 0.0;
			return 0;
		}
	}
	if(!solve->hess.dense && a4sqp_c_hess_reset_identity(solve,1.0))return 1;
	double *dense = solve->hess.dense;
	memset(dense,0,(size_t)n * n * sizeof(*dense));
	for(int k = 0; k < nnz; ++k){
		int i = rows[k], j = cols[k];
		dense[(size_t)i*n+j] += values[k];
		if(i != j)dense[(size_t)j*n+i] += values[k];
	}
	a4sqp_c_add_constraint_curvature(solve,x);
	a4sqp_c_regularize_exact_model(solve);
	return 0;
}

static int a4sqp_c_hess_update_exact(struct A4SqpCSolve *solve, const double *x,
		struct A4SqpStepHessian *step){
	struct A4SqpProblemInfo *p = solve->problem;
	A4SqpIndex *irow = NULL;
	A4SqpIndex *jcol = NULL;
	double *values = NULL;
	double *lambda = NULL;
	double obj_factor;
	int k;
	const int nnz = p->nele_hess;
	a4sqp_sparse_hessian_destroy(&solve->sparse);
	if(nnz <= 0){
		if(a4sqp_c_hess_reset_identity(solve,1.0)) return 1;
		if(a4sqp_c_add_constraint_curvature(solve,x)) a4sqp_c_regularize_exact_model(solve);
		return 0;
	}
	irow = A4SQP_NEW_ARRAY(A4SqpIndex,nnz);
	jcol = A4SQP_NEW_ARRAY(A4SqpIndex,nnz);
	values = A4SQP_NEW_ARRAY(double,nnz);
	lambda = A4SQP_NEW_ARRAY_CLEAR(double,p->m > 0 ? p->m : 1);
	if(irow == NULL || jcol == NULL || values == NULL || lambda == NULL){
		A4SQP_FREE(irow);
		A4SQP_FREE(jcol);
		A4SQP_FREE(values);
		A4SQP_FREE(lambda);
		return 1;
	}
	obj_factor = p->obj_scaling;
	if(a4sqp_c_streq(p->opt.hessian,"EXACT_LAGRANGIAN")){
		for(k = 0; k < p->m; ++k){
			double row_dual = solve->lambda != NULL ? solve->lambda[k] : 0.0;
			double rel_scale = solve->view.rel_scale != NULL ? solve->view.rel_scale[k] : 1.0;
			if(
				a4sqp_c_streq(p->opt.exact_lagrangian_multipliers,"RECOVERED")
				&& solve->lambda_est.ready
				&& solve->lambda_est.lambda != NULL
				&& solve->lambda_est.n == p->m
			){
				lambda[k] = solve->lambda_est.lambda[k];
			}else if(a4sqp_c_streq(p->opt.exact_lagrangian_multipliers,"ROW_DUAL")){
				lambda[k] = row_dual * rel_scale;
			}else{
				/* CUTEst/IPOPT-style eval_h uses the opposite constraint multiplier
				 * sign to the HiGHS row-dual convention used internally here.
				 */
				lambda[k] = -row_dual * rel_scale;
			}
		}
	}
	void *hessian_data = p->fit_workspace ? p->fit_workspace : solve->user_data;
	/* A linear objective or a locally flat point can have an all-zero
	 * Hessian. Detect missing entries directly, without probing gradients. */
	for(k = 0; k < nnz; ++k){
		irow[k] = jcol[k] = -1;
		values[k] = NAN;
	}
	int status = 0;
	if(!p->eval_h(p->n,(double *)x,A4SQP_TRUE,obj_factor,p->m,lambda,A4SQP_TRUE,
			nnz,irow,jcol,NULL,hessian_data)
		|| !a4sqp_c_valid_entries(p,p->n,nnz,irow,jcol,NULL)
		|| !p->eval_h(p->n,(double *)x,A4SQP_FALSE,obj_factor,p->m,lambda,A4SQP_FALSE,
			nnz,irow,jcol,values,hessian_data)
		|| !a4sqp_c_valid_entries(p,p->n,nnz,irow,jcol,values)){
		solve->callback_error = 1;
	}else{
		status = a4sqp_c_assemble_exact(solve,x,step,nnz,irow,jcol,values);
	}
	A4SQP_FREE(irow);
	A4SQP_FREE(jcol);
	A4SQP_FREE(values);
	A4SQP_FREE(lambda);
	return status;
}

/* D_x J(x)^T lambda, with lambda in the original constraint units. */
static void a4sqp_c_constraint_gradient(
	const struct A4SqpView *view, const double *multiplier, double *gradient
){
	int row;
	memset(gradient,0,(size_t)view->n_var * sizeof(*gradient));
	for(row = 0; row < view->n_rel; ++row){
		int k;
		for(k = view->jac_row_start[row]; k < view->jac_row_start[row + 1]; ++k){
			int col = view->jac_col_index[k];
			gradient[col] += view->jac_value[k] * multiplier[row];
		}
	}
	for(int col = 0; col < view->n_var; ++col){
		gradient[col] *= view->var_scale[col];
	}
}

static void a4sqp_c_hess_bfgs_update(
	struct A4SqpCSolve *solve,
	const double *old_x,
	const double *old_grad
){
	if(solve == NULL || solve->problem == NULL){
		return;
	}
	const double *new_grad = solve->view.scaled_obj_gradient;
	int scale_initial_model = 1;
	if(solve->secant_multiplier != NULL){
		double *adjusted = solve->new_constraint_gradient;
		/* A constant objective gradient supplies no evidence for a global scale.
		 * Still apply the full Lagrangian rank-two update along the accepted step. */
		scale_initial_model = 0;
		a4sqp_c_constraint_gradient(&solve->view,solve->secant_multiplier,adjusted);
		for(int col = 0; col < solve->view.n_var; ++col){
			if(new_grad[col] != old_grad[col]){
				scale_initial_model = 1;
			}
			adjusted[col] = new_grad[col] + (adjusted[col] - solve->old_constraint_gradient[col]);
			if(!isfinite(adjusted[col])){
				return;
			}
		}
		new_grad = adjusted;
	}
	(void)a4sqp_dense_hessian_bfgs_update_with_scaling(
		&solve->hess,
		solve->view.scaled_var_value,
		new_grad,
		old_x,
		old_grad,
		solve->problem->opt.hess_reg,
		scale_initial_model
	);
	solve->problem->stats.regularization_size = solve->hess.last_reg;
}

struct A4SqpCLineSearchCtx {
	struct A4SqpCSolve *solve;
};

static int a4sqp_c_ls_evaluate(void *ctx, const real64 *x, struct A4SqpView *view,
		enum A4SqpViewRequest request){
	struct A4SqpCLineSearchCtx *ls = (struct A4SqpCLineSearchCtx *)ctx;
	if(ls == NULL || ls->solve == NULL || x == NULL || view == NULL || view != &ls->solve->view){
		return 1;
	}
	if(a4sqp_c_build_view(ls->solve,x,request)){
		return 1;
	}
	if(ls->solve->callback_error){
		++ls->solve->step_evaluation_errors;
		ls->solve->callback_error = 0;
		return 1;
	}
	return 0;
}

static void a4sqp_c_clear_updates(struct A4SqpCSolve *solve){
	while(solve->first_update){
		struct A4SqpPendingUpdate *u = solve->first_update;
		solve->first_update = u->next;
		A4SQP_FREE(u);
	}
	solve->last_update = NULL;
	solve->pending_updates = 0;
}

static int a4sqp_c_prepare_backup(struct A4SqpCSolve *solve){
	int n = solve->problem->n;
	if(solve->backup_error)return 1;
	if(solve->bfgs_hess.dense)return 0;
	if(a4sqp_dense_hessian_reset_identity(&solve->bfgs_hess,n,1.0))return 1;
	for(struct A4SqpPendingUpdate *u = solve->first_update; u; u = u->next){
		if(a4sqp_dense_hessian_apply_secant(&solve->bfgs_hess,u->data,u->data+n,
				solve->problem->opt.hess_reg,1))return 1;
	}
	a4sqp_c_clear_updates(solve);
	return 0;
}

static int a4sqp_c_update_backup(struct A4SqpCSolve *solve, const double *old_x, const double *old_grad){
	if(solve->problem->opt.hess_fallback_ratio <= 0.0)return 0;
	int n = solve->problem->n;
	/* Each deferred pair costs 2n doubles. Use at most half a dense
	 * matrix for pairs, then replay in order. Never drop an update. */
	if(solve->sparse.start && !solve->bfgs_hess.dense && solve->pending_updates < n/4){
		struct A4SqpPendingUpdate *u = malloc(sizeof(*u) + 2*(size_t)n*sizeof(double));
		if(!u)return 1;
		u->next = NULL;
		for(int i = 0; i < n; ++i){
			u->data[i] = solve->view.scaled_var_value[i] - old_x[i];
			u->data[n+i] = solve->view.scaled_obj_gradient[i] - old_grad[i];
		}
		if(solve->last_update)solve->last_update->next = u;
		else solve->first_update = u;
		solve->last_update = u;
		++solve->pending_updates;
		return 0;
	}
	if(a4sqp_c_prepare_backup(solve))return 1;
	return a4sqp_dense_hessian_bfgs_update(&solve->bfgs_hess,solve->view.scaled_var_value,
		solve->view.scaled_obj_gradient,old_x,old_grad,solve->problem->opt.hess_reg);
}

static void a4sqp_c_ls_accepted(
	void *ctx,
	const real64 *old_scaled_x,
	const real64 *old_scaled_grad,
	int restoration
){
	struct A4SqpCLineSearchCtx *ls = (struct A4SqpCLineSearchCtx *)ctx;
	if(ls == NULL || ls->solve == NULL || restoration){
		return;
	}
	if(a4sqp_c_uses_exact_hessian(ls->solve->problem)){
		ls->solve->backup_error = a4sqp_c_update_backup(ls->solve,old_scaled_x,old_scaled_grad);
	}else{
		a4sqp_c_hess_bfgs_update(ls->solve,old_scaled_x,old_scaled_grad);
	}
}

static void a4sqp_c_record_line_search_result(
	struct A4SqpCSolve *solve,
	const struct A4SqpLineSearchResult *result
){
	if(solve == NULL || solve->problem == NULL || result == NULL){
		return;
	}
	solve->last_merit_before = result->merit_before;
	solve->last_merit_after = result->merit_after;
	solve->last_model_merit_after = result->model_merit_after;
	solve->last_predicted_reduction = result->predicted_reduction;
	solve->last_linearized_violation = a4sqp_core_qp_elastic_sum(&solve->qp);
	solve->last_alpha = result->alpha;
	solve->last_step_norm = result->step_norm;
	solve->last_scaled_step_inf = result->scaled_step_inf;
	solve->last_trust_ratio = result->trust_ratio;
	solve->last_ls_trials = result->trials;
}

/* A near-active constraint can pass both feasibility and stationarity
 * while its multiplier times the remaining gap still prevents convergence. */
static int a4sqp_c_refine_complementarity(const struct A4SqpProblemInfo *p){
	double tol = fmax(p->opt.feas_tol,p->opt.step_tol);
	return p->opt.kkt_convergence && p->stats.max_constraint_violation <= p->opt.feas_tol
		&& p->stats.dual_infeasibility_inf <= tol && p->stats.complementarity_inf > tol;
}

static int a4sqp_c_try_stationarity_correction(
	struct A4SqpCSolve *solve, double *x, int terminal_face
){
	struct A4SqpProblemInfo *p;
	struct A4SqpCoreView core;
	double *old_x = NULL;
	double *lag_grad = NULL;
	double *system = NULL;
	double *rhs = NULL;
	int *eq_rows = NULL;
	double old_kkt;
	double old_vio;
	double old_merit;
	const double *stat_lambda;
	int n;
	int nactive = 0;
	int row;
	int i;
	int dim;
	int accepted = 0;
	if(solve == NULL || solve->problem == NULL || x == NULL || !solve->has_objective){
		return 0;
	}
	p = solve->problem;
	n = p->n;
	if(n <= 0 || p->m <= 0 || solve->lambda == NULL || solve->view.n_rel <= 0){
		return 0;
	}
	if(p->stats.max_constraint_violation > p->opt.acceptable_tol){
		return 0;
	}
	if(p->stats.kkt_error <= p->opt.feas_tol || p->stats.kkt_error <= 0.0 || !isfinite(p->stats.kkt_error)){
		return 0;
	}
	if(terminal_face && (!solve->accepted_step_count || solve->callback_error || !p->opt.kkt_convergence
		|| !p->opt.restoration || !a4sqp_c_uses_exact_hessian(p) || p->nele_hess <= 0
		|| a4sqp_c_original_max_violation(&solve->view) > p->opt.acceptable_tol)){
		return 0;
	}
	if(!terminal_face && solve->last_alpha > 0.0){
		double stationarity_step_trigger = fmax(10.0 * p->opt.step_tol,1e-8);
		if(p->opt.acceptable_tol > 0.0 && p->opt.acceptable_tol < 1.0){
			stationarity_step_trigger = fmax(stationarity_step_trigger,sqrt(p->opt.acceptable_tol));
		}
		if(solve->last_scaled_step_inf > stationarity_step_trigger){
			return 0;
		}
	}
	a4sqp_view_get_core(&solve->view,&core);
	core.has_objective = solve->has_objective;
	for(row = 0; row < solve->view.n_rel; ++row){
		enum A4SqpRowActivity activity = a4sqp_core_row_activity_for_view(
			&core,
			row,
			p->opt.acceptable_tol,
			fmax(10.0 * p->opt.acceptable_tol,1e-8)
		);
		if(activity == A4SQP_ROW_EQUALITY || activity == A4SQP_ROW_ACTIVE){
			++nactive;
		}
		if(terminal_face && activity != A4SQP_ROW_EQUALITY){
			return 0;
		}
	}
	if(nactive <= 0 || nactive > INT_MAX - n){
		return 0;
	}
	dim = n + nactive;
	if(!a4sqp_dense_square_fits(dim)){
		return 0;
	}
	const double old_obj = solve->view.obj_value;
	old_kkt = p->stats.kkt_error;
	old_vio = p->stats.max_constraint_violation;
	old_merit = a4sqp_core_view_merit(&solve->view,solve->has_objective,solve->elastic_penalty);
	stat_lambda = a4sqp_c_stationarity_multipliers(solve);
	if(a4sqp_c_uses_exact_hessian(p)){
		if(a4sqp_c_hess_update_exact(solve,x,NULL) || solve->callback_error){
			solve->callback_error = 0;
			return 0;
		}
	}
	if(solve->hess.dense == NULL || solve->hess.n != n){
		return 0;
	}
	old_x = A4SQP_NEW_ARRAY_OR_NULL(double,n);
	lag_grad = A4SQP_NEW_ARRAY_CLEAR(double,n);
	eq_rows = A4SQP_NEW_ARRAY_OR_NULL(int,nactive);
	system = A4SQP_NEW_ARRAY_CLEAR(double,(size_t)dim * (size_t)dim);
	rhs = A4SQP_NEW_ARRAY_CLEAR(double,dim);
	if(old_x == NULL || lag_grad == NULL || eq_rows == NULL || system == NULL || rhs == NULL){
		goto cleanup;
	}
	memcpy(old_x,x,(size_t)n * sizeof(*old_x));
	if(a4sqp_core_lagrangian_gradient_for_view(
		&core,
		stat_lambda,
		p->stats.kkt_lambda_sign != 0 ? (double)p->stats.kkt_lambda_sign : 1.0,
		lag_grad
	)){
		goto cleanup;
	}
	int filled = 0;
	for(row = 0; row < solve->view.n_rel; ++row){
		enum A4SqpRowActivity activity = a4sqp_core_row_activity_for_view(
			&core,
			row,
			p->opt.acceptable_tol,
			fmax(10.0 * p->opt.acceptable_tol,1e-8)
		);
		if(activity == A4SQP_ROW_EQUALITY || activity == A4SQP_ROW_ACTIVE){
			if(filled >= nactive)goto cleanup;
			eq_rows[filled++] = row;
		}
	}
	if(filled != nactive)goto cleanup;
	for(i = 0; i < n; ++i){
		int j;
		for(j = 0; j < n; ++j){
			system[(size_t)i * (size_t)dim + (size_t)j] = solve->hess.dense[(size_t)i * (size_t)n + (size_t)j];
		}
		system[(size_t)i * (size_t)dim + (size_t)i] += p->opt.hess_reg > 0.0 ? p->opt.hess_reg : 1e-8;
		rhs[i] = -lag_grad[i];
	}
	const int regularize = terminal_face || a4sqp_c_refine_complementarity(p);
	for(i = 0; i < nactive; ++i){
		int erow = eq_rows[i];
		int k;
		double lower = solve->view.scaled_rel_lower[erow];
		double upper = solve->view.scaled_rel_upper[erow];
		double residual = solve->view.scaled_rel_residual[erow];
		double lower_gap = a4sqp_core_is_lower_inf(lower) ? HUGE_VAL : fabs(residual - lower);
		double upper_gap = a4sqp_core_is_upper_inf(upper) ? HUGE_VAL : fabs(upper - residual);
		double target = lower_gap <= upper_gap ? lower : upper;
		int sys_row = n + i;
		/* A redundant balance leaves its multiplier undetermined. Regularize the
		 * multiplier block in scaled units and check the original rows at the trial. */
		if(regularize){
			system[(size_t)sys_row * (size_t)dim + (size_t)sys_row] = -DBL_EPSILON;
		}
		rhs[sys_row] = -(solve->view.scaled_rel_residual[erow] - target);
		for(k = solve->view.jac_row_start[erow]; k < solve->view.jac_row_start[erow + 1]; ++k){
			int col = solve->view.jac_col_index[k];
			double jac = solve->view.scaled_jac_value[k];
			if(col < 0 || col >= n || !isfinite(jac)){
				continue;
			}
			system[(size_t)col * (size_t)dim + (size_t)sys_row] = jac;
			system[(size_t)sys_row * (size_t)dim + (size_t)col] = jac;
		}
	}
	/* Substitute active bound displacements before solving so the free
	 * variables can satisfy the linearized constraints in the same step. */
	for(i = 0; i < n; ++i){
		double value = core.scaled_var_value[i];
		double lower = core.scaled_var_lower[i];
		double upper = core.scaled_var_upper[i];
		double displacement;
		size_t row_offset = (size_t)i * (size_t)dim;
		if(!a4sqp_core_is_lower_inf(lower)
			&& (lower == upper || (value - lower <= p->opt.feas_tol && (terminal_face || lag_grad[i] >= 0.0)))){
			displacement = lower - value;
		}else if(!a4sqp_core_is_upper_inf(upper)
			&& upper - value <= p->opt.feas_tol && (terminal_face || lag_grad[i] <= 0.0)){
			displacement = upper - value;
		}else{
			continue;
		}
		for(int j = 0; j < dim; ++j){
			size_t entry = (size_t)j * (size_t)dim + (size_t)i;
			rhs[j] -= system[entry] * displacement;
			system[entry] = 0.0;
			system[row_offset + (size_t)j] = 0.0;
		}
		system[row_offset + (size_t)i] = 1.0;
		rhs[i] = displacement;
	}
	if(a4sqp_core_solve_dense_system(system,rhs,dim,A4SQP_DENSE_SQP)){
		goto cleanup;
	}
	{
		double step_inf = 0.0;
		double limit = solve->trust_radius > 0.0 ? solve->trust_radius : 1.0;
		double step_scale = 1.0;
		for(i = 0; i < n; ++i){
			if(fabs(rhs[i]) > step_inf){
				step_inf = fabs(rhs[i]);
			}
		}
		if(step_inf > limit && limit > 0.0){
			step_scale = limit / step_inf;
		}
		const int max_halvings = terminal_face ? 0 : 10;
		for(int halvings = 0; halvings <= max_halvings; ++halvings){
			const double alpha = ldexp(1.0,-halvings);
			double new_maxvio = 0.0;
			double new_merit;
			double step_norm2 = 0.0;
			double scaled_step_inf = 0.0;
			for(i = 0; i < n; ++i){
				double scaled_step = alpha * step_scale * rhs[i];
				double physical_step = scaled_step * solve->view.var_scale[i];
				x[i] = old_x[i] + physical_step;
				/* A correction to an active bound must not push a phase slack
				 * back into the interior. Use the same box as the SQP trial. */
				if(p->opt.second_order_correction)x[i] = a4sqp_core_bounded_trial(&solve->view,i,x[i]);
				step_norm2 += physical_step * physical_step;
				if(fabs(scaled_step) > scaled_step_inf){
					scaled_step_inf = fabs(scaled_step);
				}
			}
			if(!p->opt.second_order_correction)a4sqp_c_project_x_to_bounds(p,x);
			if(a4sqp_c_build_view(solve,x,A4SQP_VIEW_FULL) || solve->callback_error){
				solve->callback_error = 0;
				memcpy(x,old_x,(size_t)n * sizeof(*x));
				(void)a4sqp_c_build_view(solve,x,A4SQP_VIEW_FULL);
				continue;
			}
			a4sqp_c_refresh_stats(solve,p->stats.iterations);
			new_maxvio = p->stats.max_constraint_violation;
			new_merit = a4sqp_core_view_merit(&solve->view,solve->has_objective,solve->elastic_penalty);
			if(terminal_face){
				const double objective_limit = old_obj + 16 * DBL_EPSILON * (1.0 + fabs(old_obj));
				if(!(a4sqp_c_original_max_violation(&solve->view) <= p->opt.feas_tol
					&& solve->view.obj_value <= objective_limit
					&& (a4sqp_c_has_converged(solve) || a4sqp_c_acceptability_satisfied(solve)))){
					break;
				}
			}
			if(
				new_maxvio <= fmax(p->opt.acceptable_tol,10.0 * old_vio)
				&& p->stats.kkt_error < old_kkt
				&& (p->stats.kkt_error <= 0.5 * old_kkt || new_merit <= old_merit + p->opt.acceptable_tol)
			){
				if(terminal_face && p->opt.verbosity > 0){
					fprintf(stderr,"A4SQP terminal Newton step accepted (KKT %.6g to %.6g)\n",
						old_kkt,p->stats.kkt_error);
				}
				solve->last_alpha = alpha;
				solve->last_step_norm = sqrt(step_norm2);
				solve->last_scaled_step_inf = scaled_step_inf;
				solve->last_trust_ratio = 1.0;
				accepted = 1;
				break;
			}
		}
	}
	if(!accepted){
		memcpy(x,old_x,(size_t)n * sizeof(*x));
		(void)a4sqp_c_build_view(solve,x,A4SQP_VIEW_FULL);
		a4sqp_c_refresh_stats(solve,p->stats.iterations);
	}

cleanup:
	A4SQP_FREE(old_x);
	A4SQP_FREE(lag_grad);
	A4SQP_FREE(eq_rows);
	A4SQP_FREE(system);
	A4SQP_FREE(rhs);
	return accepted;
}

static int a4sqp_c_try_reduced_gradient_polish(
	struct A4SqpCSolve *solve,
	double *x,
	const struct A4SqpLineSearchOptions *base_line_options,
	const struct A4SqpVectorLineSearchOps *line_ops,
	void *line_ctx
){
	struct A4SqpProblemInfo *p;
	struct A4SqpCoreView core;
	struct A4SqpLineSearchOptions line_options;
	struct A4SqpLineSearchResult result;
	const double *stat_lambda;
	double *old_x = NULL;
	double *grad = NULL;
	double *proj = NULL;
	double *basis = NULL;
	double *normal = NULL;
	double old_kkt;
	double old_vio;
	double max_step = 0.0;
	int basis_count = 0;
	int n;
	int i;
	int row;
	int accepted = 0;
	if(
		solve == NULL
		|| solve->problem == NULL
		|| x == NULL
		|| base_line_options == NULL
		|| line_ops == NULL
		|| line_ops->evaluate == NULL
		|| !solve->has_objective
	){
		return 0;
	}
	p = solve->problem;
	n = p->n;
	if(
		!p->opt.restoration
		|| !p->opt.kkt_convergence
		|| !p->opt.reduced_gradient_polish
		|| n <= 0
		|| p->m <= 0
		|| p->stats.max_constraint_violation > p->opt.acceptable_tol
		|| p->stats.kkt_error <= p->opt.acceptable_tol
		|| solve->last_scaled_step_inf > fmax(sqrt(p->opt.acceptable_tol),10.0 * p->opt.step_tol)
	){
		return 0;
	}
	++p->stats.reduced_gradient_polish_attempts;
	a4sqp_view_get_core(&solve->view,&core);
	core.has_objective = solve->has_objective;
	stat_lambda = a4sqp_c_stationarity_multipliers(solve);
	old_x = A4SQP_NEW_ARRAY_OR_NULL(double,n);
	grad = A4SQP_NEW_ARRAY_CLEAR(double,n);
	proj = A4SQP_NEW_ARRAY_CLEAR(double,n);
	basis = A4SQP_NEW_ARRAY_CLEAR(double,(size_t)n * (size_t)n);
	normal = A4SQP_NEW_ARRAY_CLEAR(double,n);
	if(old_x == NULL || grad == NULL || proj == NULL || basis == NULL || normal == NULL){
		goto cleanup;
	}
	memcpy(old_x,x,(size_t)n * sizeof(*old_x));
	if(a4sqp_core_lagrangian_gradient_for_view(
		&core,
		stat_lambda,
		p->stats.kkt_lambda_sign != 0 ? (double)p->stats.kkt_lambda_sign : 1.0,
		grad
	)){
		goto cleanup;
	}
	for(i = 0; i < n; ++i){
		double value = core.scaled_var_value[i];
		double lower = core.scaled_var_lower[i];
		double upper = core.scaled_var_upper[i];
		int at_lower = !a4sqp_core_is_lower_inf(lower) && value <= lower + p->opt.acceptable_tol;
		int at_upper = !a4sqp_core_is_upper_inf(upper) && value >= upper - p->opt.acceptable_tol;
		proj[i] = grad[i];
		if((at_lower || at_upper) && basis_count < n){
			basis[(size_t)basis_count * (size_t)n + (size_t)i] = 1.0;
			++basis_count;
		}
	}
	for(row = 0; row < core.n_rel; ++row){
		enum A4SqpRowActivity activity = a4sqp_core_row_activity_for_view(
			&core,
			row,
			p->opt.acceptable_tol,
			fmax(10.0 * p->opt.acceptable_tol,1e-8)
		);
		int k;
		if(activity != A4SQP_ROW_EQUALITY && activity != A4SQP_ROW_ACTIVE){
			continue;
		}
		memset(normal,0,(size_t)n * sizeof(*normal));
		for(k = core.jac_row_start[row]; k < core.jac_row_start[row + 1]; ++k){
			int col = core.jac_col_index[k];
			if(col >= 0 && col < n){
				normal[col] = core.scaled_jac_value[k];
			}
		}
		for(i = 0; i < basis_count; ++i){
			int j;
			double dot = 0.0;
			for(j = 0; j < n; ++j){
				dot += basis[(size_t)i * (size_t)n + (size_t)j] * normal[j];
			}
			for(j = 0; j < n; ++j){
				normal[j] -= dot * basis[(size_t)i * (size_t)n + (size_t)j];
			}
		}
		{
			double norm2 = 0.0;
			int j;
			for(j = 0; j < n; ++j){
				norm2 += normal[j] * normal[j];
			}
			if(norm2 > 1e-20 && basis_count < n){
				double inv_norm = 1.0 / sqrt(norm2);
				for(j = 0; j < n; ++j){
					basis[(size_t)basis_count * (size_t)n + (size_t)j] = normal[j] * inv_norm;
				}
				++basis_count;
			}
		}
	}
	for(i = 0; i < basis_count; ++i){
		int j;
		double dot = 0.0;
		for(j = 0; j < n; ++j){
			dot += basis[(size_t)i * (size_t)n + (size_t)j] * proj[j];
		}
		for(j = 0; j < n; ++j){
			proj[j] -= dot * basis[(size_t)i * (size_t)n + (size_t)j];
		}
	}
	for(i = 0; i < n; ++i){
		double physical = fabs(proj[i] * (solve->view.var_scale != NULL ? solve->view.var_scale[i] : 1.0));
		if(physical > max_step){
			max_step = physical;
		}
	}
	if(max_step <= p->opt.acceptable_tol || !isfinite(max_step)){
		goto cleanup;
	}
	old_kkt = p->stats.kkt_error;
	old_vio = p->stats.max_constraint_violation;
	line_options = *base_line_options;
	line_options.restoration = 1;
	line_options.restoration_margin = p->opt.restoration_margin;
	for(i = 0; i < 12 && !accepted; ++i){
		double alpha = fmin(0.25,solve->trust_radius > 0.0 ? solve->trust_radius : 0.25) / max_step;
		int j;
		int iter;
		alpha /= pow(2.0,(double)i);
		memcpy(x,old_x,(size_t)n * sizeof(*x));
		for(j = 0; j < n; ++j){
			double scale = solve->view.var_scale != NULL ? solve->view.var_scale[j] : 1.0;
			x[j] -= alpha * proj[j] * scale;
		}
		a4sqp_c_project_x_to_bounds(p,x);
		if(a4sqp_c_build_view(solve,x,A4SQP_VIEW_FULL) || solve->callback_error){
			solve->callback_error = 0;
			continue;
		}
		memset(&result,0,sizeof(result));
		for(iter = 0; iter < 20; ++iter){
			if(a4sqp_core_nonlinear_restoration_step(
				&solve->view,
				&line_options,
				line_ops,
				line_ctx,
				x,
				solve->trust_radius,
				&result
			)){
				break;
			}
			a4sqp_c_refresh_stats(solve,p->stats.iterations);
			if(p->stats.max_constraint_violation <= p->opt.acceptable_tol){
				break;
			}
		}
		a4sqp_c_refresh_stats(solve,p->stats.iterations);
		if(
			p->stats.max_constraint_violation <= fmax(p->opt.acceptable_tol,old_vio)
			&& p->stats.kkt_error < old_kkt - fmax(p->opt.feas_tol,1e-12)
		){
			solve->last_alpha = alpha;
			solve->last_step_norm = result.step_norm;
			solve->last_scaled_step_inf = result.scaled_step_inf;
			solve->last_trust_ratio = result.trust_ratio;
			solve->last_ls_trials = result.trials;
			accepted = 1;
		}
	}
	if(!accepted){
		memcpy(x,old_x,(size_t)n * sizeof(*x));
		(void)a4sqp_c_build_view(solve,x,A4SQP_VIEW_FULL);
		a4sqp_c_refresh_stats(solve,p->stats.iterations);
	}else{
		++p->stats.reduced_gradient_polish_accepts;
	}

cleanup:
	A4SQP_FREE(old_x);
	A4SQP_FREE(grad);
	A4SQP_FREE(proj);
	A4SQP_FREE(basis);
	A4SQP_FREE(normal);
	return accepted;
}

static void a4sqp_c_default_line_search_for_polish(
	struct A4SqpCSolve *solve,
	struct A4SqpLineSearchOptions *line_options,
	struct A4SqpVectorLineSearchOps *line_ops,
	struct A4SqpCLineSearchCtx *line_ctx
){
	struct A4SqpProblemInfo *p = solve != NULL ? solve->problem : NULL;
	if(line_options == NULL || line_ops == NULL || line_ctx == NULL || p == NULL){
		return;
	}
	memset(line_options,0,sizeof(*line_options));
	memset(line_ops,0,sizeof(*line_ops));
	memset(line_ctx,0,sizeof(*line_ctx));
	line_ctx->solve = solve;
	line_options->max_backtrack = p->opt.max_backtrack;
	line_options->merit_tol = p->opt.merit_tol;
	line_options->feas_tol = p->opt.feas_tol;
	line_options->step_tol = p->opt.step_tol;
	line_options->armijo_coeff = p->opt.armijo_coeff;
	line_options->trust_accept = p->opt.trust_accept;
	line_options->elastic_penalty = solve->elastic_penalty;
	line_options->filter_accept = p->opt.filter_accept;
	line_options->filter_margin = p->opt.filter_margin;
	line_options->second_order_correction = p->opt.second_order_correction;
	line_options->soc_max_iter = p->opt.soc_max_iter;
	line_ops->evaluate = a4sqp_c_ls_evaluate;
	line_ops->accepted = a4sqp_c_ls_accepted;
}

static int a4sqp_c_try_terminal_reduced_gradient_polish(struct A4SqpCSolve *solve, double *x){
	struct A4SqpProblemInfo *p = solve != NULL ? solve->problem : NULL;
	struct A4SqpLineSearchOptions line_options;
	struct A4SqpVectorLineSearchOps line_ops;
	struct A4SqpCLineSearchCtx line_ctx;
	int accepted = 0;
	int i;
	if(p == NULL || p->opt.reduced_gradient_polish != 2){
		return 0;
	}
	if(a4sqp_c_has_converged(solve) || a4sqp_c_acceptability_satisfied(solve)){
		return 0;
	}
	a4sqp_c_default_line_search_for_polish(solve,&line_options,&line_ops,&line_ctx);
	for(i = 0; i < 32; ++i){
		if(!a4sqp_c_try_reduced_gradient_polish(solve,x,&line_options,&line_ops,&line_ctx)){
			break;
		}
		accepted = 1;
		a4sqp_c_refresh_stats(solve,p->stats.iterations);
		if(a4sqp_c_has_converged(solve) || a4sqp_c_acceptability_satisfied(solve)){
			return 1;
		}
	}
	/* Try one Newton step on the current face before abandoning a feasible
	 * equality-constrained iterate. Accept only a terminal KKT point. */
	if(a4sqp_c_try_stationarity_correction(solve,x,1)){
		return 1;
	}
	return accepted;
}

static int a4sqp_c_should_try_fallback_reduced_gradient_polish(struct A4SqpCSolve *solve){
	struct A4SqpProblemInfo *p = solve != NULL ? solve->problem : NULL;
	if(p == NULL || p->opt.reduced_gradient_polish != 2){
		return 0;
	}
	if(p->stats.reduced_gradient_polish_attempts >= 32){
		return 0;
	}
	if(a4sqp_c_has_converged(solve) || a4sqp_c_acceptability_satisfied(solve)){
		return 0;
	}
	return p->stats.line_search_failures > 0 || p->stats.qp_failures > 0;
}

static int a4sqp_c_try_active_bound_release(
	struct A4SqpCSolve *solve,
	double *x,
	const struct A4SqpLineSearchOptions *base_line_options,
	const struct A4SqpVectorLineSearchOps *line_ops,
	void *line_ctx
){
	struct A4SqpProblemInfo *p;
	struct A4SqpLineSearchOptions line_options;
	struct A4SqpLineSearchResult result;
	double *old_x = NULL;
	double old_kkt;
	double old_vio;
	double lower;
	double upper;
	double value;
	double grad;
	double direction = 0.0;
	double range;
	double base_step;
	int col;
	int trial;
	int accepted = 0;
	if(
		solve == NULL
		|| solve->problem == NULL
		|| x == NULL
		|| base_line_options == NULL
		|| line_ops == NULL
		|| line_ops->evaluate == NULL
		|| !solve->has_objective
	){
		return 0;
	}
	p = solve->problem;
	if(
		!p->opt.restoration
		|| !p->opt.kkt_convergence
		|| !p->opt.active_bound_release
		|| p->n <= 0
		|| p->m <= 0
		|| p->stats.max_constraint_violation > p->opt.acceptable_tol
		|| p->stats.kkt_error <= p->opt.acceptable_tol
		|| p->stats.bound_stationarity_inf <= p->opt.acceptable_tol
	){
		return 0;
	}
	col = p->stats.bound_worst_index;
	if(col < 0 || col >= p->n){
		return 0;
	}
	value = x[col];
	grad = p->stats.bound_worst_lagrangian_gradient;
	lower = a4sqp_lower_bound(p->x_l[col],p->opt.nlp_lower_bound_inf);
	upper = a4sqp_upper_bound(p->x_u[col],p->opt.nlp_upper_bound_inf);
	if(!isfinite(value) || !isfinite(grad)){
		return 0;
	}
	if(!a4sqp_core_is_lower_inf(lower) && value <= lower + p->opt.feas_tol && grad < -p->opt.acceptable_tol){
		direction = 1.0;
	}else if(!a4sqp_core_is_upper_inf(upper) && value >= upper - p->opt.feas_tol && grad > p->opt.acceptable_tol){
		direction = -1.0;
	}else{
		if(p->opt.verbosity > 0){
			fprintf(stderr,
				"A4SQP active-bound release: skipped col=%d value=%.17g lower=%.17g upper=%.17g grad=%.17g stationarity=%.17g\n",
				col,
				value,
				lower,
				upper,
				grad,
				p->stats.bound_stationarity_inf
			);
		}
		return 0;
	}
	range = (!a4sqp_core_is_lower_inf(lower) && !a4sqp_core_is_upper_inf(upper) && upper > lower)
		? upper - lower
		: 0.0;
	base_step = range > 0.0 ? 0.05 * range : 0.05;
	if(solve->trust_radius > 0.0 && solve->view.var_scale != NULL && solve->view.var_scale[col] > 0.0){
		double trust_step = 0.25 * solve->trust_radius * solve->view.var_scale[col];
		if(trust_step > 0.0 && trust_step < base_step){
			base_step = trust_step;
		}
	}
	if(!isfinite(base_step) || base_step <= 0.0){
		return 0;
	}
	if(p->opt.verbosity > 0){
		fprintf(stderr,
			"A4SQP active-bound release: col=%d value=%.17g grad=%.17g direction=%.0f kkt=%.17g vio=%.17g\n",
			col,
			value,
			grad,
			direction,
			p->stats.kkt_error,
			p->stats.max_constraint_violation
		);
	}
	old_x = A4SQP_NEW_ARRAY_OR_NULL(double,p->n);
	if(old_x == NULL){
		return 0;
	}
	memcpy(old_x,x,(size_t)p->n * sizeof(*old_x));
	old_kkt = p->stats.kkt_error;
	old_vio = p->stats.max_constraint_violation;
	line_options = *base_line_options;
	line_options.restoration = 1;
	line_options.restoration_margin = p->opt.restoration_margin;
	for(trial = 0; trial < 8 && !accepted; ++trial){
		double step = base_step / pow(2.0,(double)trial);
		double target = old_x[col] + direction * step;
		int iter;
		if(!a4sqp_core_is_lower_inf(lower) && target < lower + p->opt.bound_push){
			target = lower + p->opt.bound_push;
		}
		if(!a4sqp_core_is_upper_inf(upper) && target > upper - p->opt.bound_push){
			target = upper - p->opt.bound_push;
		}
		if(target == old_x[col] || !isfinite(target)){
			continue;
		}
		memcpy(x,old_x,(size_t)p->n * sizeof(*x));
		x[col] = target;
		if(a4sqp_c_build_view(solve,x,A4SQP_VIEW_FULL) || solve->callback_error){
			solve->callback_error = 0;
			continue;
		}
		memset(&result,0,sizeof(result));
		for(iter = 0; iter < 30; ++iter){
			if(a4sqp_core_nonlinear_restoration_step(
				&solve->view,
				&line_options,
				line_ops,
				line_ctx,
				x,
				solve->trust_radius,
				&result
			)){
				break;
			}
			a4sqp_c_refresh_stats(solve,p->stats.iterations);
			if(p->stats.max_constraint_violation <= p->opt.acceptable_tol){
				break;
			}
		}
		a4sqp_c_refresh_stats(solve,p->stats.iterations);
		if(
			result.accepted
			&& p->stats.max_constraint_violation <= fmax(p->opt.acceptable_tol,old_vio)
			&& p->stats.kkt_error < old_kkt - fmax(p->opt.feas_tol,1e-12)
		){
			solve->last_alpha = result.alpha;
			solve->last_step_norm = fabs(x[col] - old_x[col]);
			solve->last_scaled_step_inf = solve->view.var_scale != NULL && solve->view.var_scale[col] > 0.0
				? solve->last_step_norm / solve->view.var_scale[col]
				: solve->last_step_norm;
			solve->last_trust_ratio = result.trust_ratio;
			solve->last_ls_trials = result.trials;
			accepted = 1;
		}
	}
	if(!accepted){
		memcpy(x,old_x,(size_t)p->n * sizeof(*x));
		(void)a4sqp_c_build_view(solve,x,A4SQP_VIEW_FULL);
		a4sqp_c_refresh_stats(solve,p->stats.iterations);
	}
	if(p->opt.verbosity > 0){
		fprintf(stderr,
			"A4SQP active-bound release: %s kkt=%.17g vio=%.17g\n",
			accepted ? "accepted" : "rejected",
			p->stats.kkt_error,
			p->stats.max_constraint_violation
		);
	}
	A4SQP_FREE(old_x);
	return accepted;
}

/* Measure the current point independently of the stopping rule. The
 * active-bound tolerance affects the projected gradient, even at fixed x. */
static double a4sqp_c_measure_convergence(struct A4SqpCSolve *solve, double active_tol){
	struct A4SqpSolveStats *stats = &solve->problem->stats;
	double sum = a4sqp_c_view_violation(&solve->view,&stats->max_constraint_violation);
	/* Unlike the multiplier fit, this projection is independent of QP
	 * duals. The acceptable stopping test can use a different active set. */
	if(!solve->projection_valid || solve->projection_tol != active_tol){
		solve->projection_inf = a4sqp_core_projected_gradient_inf(&solve->view,solve->has_objective,active_tol);
		solve->projection_tol = active_tol;
		solve->projection_valid = solve->view_valid && !solve->callback_error && isfinite(solve->projection_inf);
	}
	stats->projected_gradient_inf = solve->projection_inf;
	a4sqp_c_update_kkt_stats(solve);
	return sum;
}

static int a4sqp_c_check_convergence(struct A4SqpCSolve *solve, int acceptable){
	const struct A4SqpCOptions *opt = &solve->problem->opt;
	const struct A4SqpSolveStats *stats = &solve->problem->stats;
	struct A4SqpConvergencePolicy policy = {
		.feas_tol = acceptable ? opt->acceptable_tol : opt->feas_tol,
		.step_tol = acceptable ? opt->acceptable_tol : opt->step_tol,
		.last_step_norm = solve->last_step_norm,
		.has_objective = solve->has_objective,
		.constrained_objective_allows_small_step = acceptable || solve->accepted_step_count > 0
	};
	/* KKT always uses the strict tolerance for bound activity. */
	int kkt = opt->kkt_convergence && solve->has_objective;
	a4sqp_c_measure_convergence(solve,kkt ? opt->feas_tol : policy.feas_tol);
	if(kkt){
		return stats->max_constraint_violation <= policy.feas_tol
			&& stats->kkt_error <= fmax(policy.feas_tol,policy.step_tol);
	}
	return a4sqp_core_convergence_satisfied(&policy,solve->view.n_rel,
		stats->max_constraint_violation,stats->projected_gradient_inf);
}

static int a4sqp_c_has_converged(struct A4SqpCSolve *solve){
	return a4sqp_c_check_convergence(solve,0);
}

/* Terminal checks can accept a single point. Only a completed major
 * iteration may advance the sequence of consecutive acceptable steps. */
static int a4sqp_c_acceptability_satisfied(struct A4SqpCSolve *solve){
	return solve && solve->problem && solve->problem->opt.acceptable_iter > 0
		&& a4sqp_c_check_convergence(solve,1);
}

static int a4sqp_c_acceptably_converged(struct A4SqpCSolve *solve){
	if(!solve || !solve->problem || solve->problem->opt.acceptable_iter <= 0)return 0;
	if(!solve->accepted_step_count || !a4sqp_c_acceptability_satisfied(solve)){
		solve->acceptable_count = 0;
		return 0;
	}
	return ++solve->acceptable_count >= solve->problem->opt.acceptable_iter;
}

struct A4SqpCCoreStepCtx {
	struct A4SqpCSolve *solve;
	double *x;
	int hessian_memory_error;
	int force_bfgs_fallback;
};

static int a4sqp_c_core_prepare_hessian(void *vctx, struct A4SqpStepHessian *step_hess){
	struct A4SqpCCoreStepCtx *ctx = (struct A4SqpCCoreStepCtx *)vctx;
	struct A4SqpCSolve *solve;
	struct A4SqpProblemInfo *p;
	if(ctx == NULL || ctx->solve == NULL || step_hess == NULL){
		return 1;
	}
	solve = ctx->solve;
	p = solve->problem;
	memset(step_hess,0,sizeof(*step_hess));
	solve->using_bfgs_fallback = 0;
	step_hess->n = p->n;
	if(!a4sqp_c_uses_exact_hessian(p)){
		if(!solve->hess.dense && a4sqp_c_hess_reset_identity(solve,1.0)){
			ctx->hessian_memory_error = 1;
			return 1;
		}
		step_hess->dense = solve->hess.dense;
		return 0;
	}
	if(a4sqp_c_hess_update_exact(solve,ctx->x,step_hess)){
		ctx->hessian_memory_error = 1;
		return 1;
	}
	if(solve->callback_error)return 1;
	if(ctx->force_bfgs_fallback){
		/* A retry resets the backup. An empty step Hessian denotes identity. */
		memset(step_hess,0,sizeof(*step_hess));
		step_hess->n = p->n;
	}else if(p->opt.hess_fallback_ratio > 0.0 && solve->hess.last_reg > 0.0
			&& solve->exact_hess_reg_ratio >= p->opt.hess_fallback_ratio){
		if(a4sqp_c_prepare_backup(solve)){
			ctx->hessian_memory_error = 1;
			return 1;
		}
		step_hess->dense = solve->bfgs_hess.dense;
	}else{
		if(!step_hess->is_sparse)step_hess->dense = solve->hess.dense;
		return 0;
	}
	solve->using_bfgs_fallback = 1;
	++solve->bfgs_fallback_count;
	return 0;
}

static int a4sqp_c_core_solve_qp(void *vctx, struct A4SqpQp *qp){
	struct A4SqpCCoreStepCtx *ctx = (struct A4SqpCCoreStepCtx *)vctx;
	struct A4SqpQpSolveOptions options;
	if(ctx == NULL || ctx->solve == NULL || ctx->solve->problem == NULL){
		return 1;
	}
	memset(&options,0,sizeof(options));
	options.tolerance = ctx->solve->problem->opt.feas_tol;
	options.output_flag = 0;
	options.time_limit = ctx->solve->problem->opt.qp_time_limit;
	options.iteration_limit = ctx->solve->problem->opt.qp_iteration_limit;
	return a4sqp_qp_solve_highs_options(qp,&options) == 0 ? 0 : 1;
}

static void a4sqp_c_core_after_qp_solve(void *vctx, const struct A4SqpQp *qp, int restoration){
	struct A4SqpCCoreStepCtx *ctx = (struct A4SqpCCoreStepCtx *)vctx;
	struct A4SqpCSolve *solve;
	struct A4SqpProblemInfo *p;
	int row;
	if(ctx == NULL || ctx->solve == NULL || qp == NULL){
		return;
	}
	solve = ctx->solve;
	p = solve->problem;
	if(!restoration){
		struct A4SqpCoreMultiplierOptions options;
		for(row = 0; row < p->m; ++row){
			solve->lambda[row] = (qp->row_dual != NULL && row < qp->num_row)
				? qp->row_dual[row]
				: 0.0;
		}
		if(solve->secant_multiplier != NULL){
			/* Freeze physical multipliers here. Trial views can have different row scales. */
			for(row = 0; row < p->m; ++row){
				solve->secant_multiplier[row] = -solve->lambda[row] * solve->view.rel_scale[row];
			}
			a4sqp_c_constraint_gradient(&solve->view,solve->secant_multiplier,solve->old_constraint_gradient);
		}
		options.feas_tol = p->opt.feas_tol;
		options.elastic_penalty = solve->elastic_penalty;
		options.row_dual_scale = solve->view.rel_scale;
		solve->stationarity_valid = 0;
		(void)a4sqp_core_multiplier_estimate_update_view(
			&solve->lambda_est,
			&solve->view,
			qp,
			&options
		);
	}
	solve->last_elastic_max = a4sqp_core_qp_elastic_max(qp);
	solve->last_linearized_violation = a4sqp_core_qp_elastic_sum(qp);
	solve->elastic_penalty_saturated = 0;
	for(row = 0; row < qp->num_row; ++row){
		double dual = (qp->row_dual != NULL) ? fabs(qp->row_dual[row]) : 0.0;
		if(dual >= 0.95 * solve->elastic_penalty){
			solve->elastic_penalty_saturated = 1;
			break;
		}
	}
}

static void a4sqp_c_refresh_stats(struct A4SqpCSolve *solve, int iterations){
	if(solve == NULL || solve->problem == NULL){
		return;
	}
	solve->problem->stats.iterations = iterations;
	solve->problem->stats.objective = solve->view.obj_value;
	solve->problem->stats.merit_after = solve->last_merit_after;
	solve->problem->stats.model_merit_after = solve->last_model_merit_after;
	solve->problem->stats.predicted_reduction = solve->last_predicted_reduction;
	solve->problem->stats.alpha = solve->last_alpha;
	solve->problem->stats.trust_ratio = solve->last_trust_ratio;
	solve->problem->stats.linearized_violation = solve->last_linearized_violation;
	solve->problem->stats.final_step_norm = solve->last_step_norm;
	solve->problem->stats.final_trust_radius = solve->trust_radius;
	solve->problem->stats.final_elastic_max = solve->last_elastic_max;
	solve->problem->stats.reduced_gradient_polish_mode = solve->problem->opt.reduced_gradient_polish;
	solve->problem->stats.max_constraint_violation_sum =
		a4sqp_c_measure_convergence(solve,solve->problem->opt.feas_tol);
}

static void a4sqp_c_accumulate_core_step_stats(
	struct A4SqpProblemInfo *p,
	const struct A4SqpCoreStepStats *step_stats
){
	if(p == NULL || step_stats == NULL){
		return;
	}
	p->stats.qp_solves += step_stats->qp_solves;
	p->stats.qp_failures += step_stats->qp_failures;
	p->stats.line_search_failures += step_stats->line_search_failures;
	p->stats.algorithm_mode = step_stats->phase == A4SQP_CORE_PHASE_RESTORATION
		? A4SqpRestorationPhaseMode
		: A4SqpRegularMode;
	p->stats.mode_switches += step_stats->phase_changed;
	p->stats.regular_iterations += step_stats->regular_iterations;
	p->stats.restoration_iterations += step_stats->restoration_iterations;
	p->stats.restoration_entries += step_stats->restoration_entries;
	p->stats.restoration_exits += step_stats->restoration_exits;
	p->stats.restoration_handoffs += step_stats->restoration_handoffs;
}

/* An equality cannot be satisfied in one trust step if even the greatest
 * available movement towards its target falls short. This rowwise test is
 * sufficient to justify the LP; coupled rows can impose tighter limits. */
static int a4sqp_c_balance_outside_trust_box(const struct A4SqpView *v, const struct A4SqpCOptions *opt){
	if(!v || !opt)return 0;
	struct A4SqpTrustOptions trust;
	a4sqp_c_trust_options(opt,&trust);
	double max_radius = a4sqp_trust_clamp_value(&trust,trust.radius_max);
	int outside = 0;
	for(int row = 0; row < v->n_rel; ++row){
		if(v->rel_kind[row] != A4SQP_REL_KIND_EQUALITY || v->rel_lower[row] != v->rel_upper[row]) return 0;
		double error = v->scaled_rel_lower[row] - v->scaled_rel_residual[row];
		if(outside || fabs(error) <= opt->feas_tol) continue;
		double available = 0.0;
		for(int k = v->jac_row_start[row]; k < v->jac_row_start[row+1]; ++k){
			int col = v->jac_col_index[k];
			double coeff = v->scaled_jac_value[k];
			if(col < 0 || col >= v->n_var || !isfinite(coeff)) return 0;
			double room = (error > 0) == (coeff > 0)
				? v->scaled_var_upper[col] - v->scaled_var_value[col]
				: v->scaled_var_value[col] - v->scaled_var_lower[col];
			available += fabs(coeff) * fmin(max_radius,fmax(0.0,room));
		}
		if(fabs(error) > available + opt->feas_tol) outside = 1;
	}
	return outside;
}

/* On the AUTO restart, keep the original start until the proposed point
 * passes the full callbacks and all original balances in physical units. */
static int a4sqp_c_try_feasible_restart(struct A4SqpCSolve *solve, double *x){
	struct A4SqpProblemInfo *p = solve->problem;
	struct A4SqpView *v = &solve->view;
	const int n = v->n_var;
	if(n <= 0 || n != p->n || !p->opt.restoration || p->nele_jac <= 0
		|| a4sqp_c_original_max_violation(v) <= p->opt.feas_tol
		|| !a4sqp_c_balance_outside_trust_box(v,&p->opt)){
		return 0;
	}
	double *candidate = A4SQP_NEW_ARRAY_CLEAR(double,(size_t)n + 1);
	int error = 0;
	struct A4SqpQpSolveOptions options = {0};
	options.time_limit = p->opt.qp_time_limit;
	options.iteration_limit = p->opt.qp_iteration_limit;
	if(candidate && a4sqp_qp_minimum_feasible_step(v,&options,candidate)){
		double radius = candidate[n];
		for(int i = 0; i < n; ++i){
			candidate[i] = x[i] + candidate[i] * v->var_scale[i];
			if(!isfinite(candidate[i])) goto cleanup;
		}
		a4sqp_c_project_x_to_bounds(p,candidate);
		int feasible = !a4sqp_c_build_view(solve,candidate,A4SQP_VIEW_VIOLATION)
			&& !solve->callback_error && a4sqp_c_original_max_violation(v) <= p->opt.feas_tol;
		/* The derivative callbacks can fail even at a feasible point. */
		if(feasible && !a4sqp_c_build_view(solve,candidate,A4SQP_VIEW_COMPLETE) && !solve->callback_error){
			memcpy(x,candidate,(size_t)n * sizeof(*x));
			if(p->opt.verbosity > 0){
				fprintf(stderr,"A4SQP AUTO restart accepted a feasible point at scaled distance %.6g\n",radius);
			}
		}else{
			solve->callback_error = 0;
			error = a4sqp_c_build_view(solve,x,A4SQP_VIEW_FULL);
		}
	}
cleanup:
	A4SQP_FREE(candidate);
	return error;
}

/* At a phase boundary both factors of u*v = 0 can be within the bound
 * tolerance. Even the multiplier-gap products can then be small. A tiny
 * nonzero Jacobian can still hide a descent direction at (0,0).
 *
 * For a product of distances to bounds, each partial derivative times
 * its own signed distance equals the residual. Use this cheap necessary
 * condition to screen rows before asking the model about the corner. */
static int a4sqp_c_product_bounds(const struct A4SqpView *v, int row, double lambda,
		double tol, double bound[2]){
	int first = v->jac_row_start[row];
	if(v->rel_lower[row] != v->rel_upper[row] || v->jac_row_start[row+1] - first != 2
		|| v->jac_col_index[first] == v->jac_col_index[first+1])return 0;
	/* A genuine optimum can itself be close to the corner. Only probe
	 * if the multiplier affects the stationarity test. */
	double norm = fmax(fabs(v->scaled_jac_value[first]),fabs(v->scaled_jac_value[first+1]));
	if(!isfinite(lambda) || fabs(lambda) * norm <= tol)return 0;
	double residual = v->rel_residual[row] - v->rel_lower[row];
	for(int j = 0; j < 2; ++j){
		int col = v->jac_col_index[first+j];
		double x = v->var_value[col], lo = v->var_lower[col], hi = v->var_upper[col];
		bound[j] = fabs(x - lo) < fabs(x - hi) ? lo : hi;
		double d = x - bound[j];
		if(a4sqp_core_is_lower_inf(bound[j]) || a4sqp_core_is_upper_inf(bound[j])
			|| fabs(d) > tol * v->var_scale[col]
			|| fabs(v->jac_value[first+j] * d - residual) > 64 * DBL_EPSILON * fabs(residual))return 0;
	}
	return 1;
}

static int a4sqp_c_check_product_corner(struct A4SqpCSolve *solve, double *x){
	struct A4SqpProblemInfo *p = solve->problem;
	struct A4SqpView *v = &solve->view;
	const double tol = p->opt.feas_tol;
	const double obj_limit = v->obj_value + fmax(tol,16 * DBL_EPSILON * fabs(v->obj_value));
	const double *lambda = solve->lambda_est.ready && solve->lambda_est.n == v->n_rel
		? solve->lambda_est.lambda : solve->lambda;
	int changed = 0;
	if(!solve->has_objective || !p->opt.kkt_convergence || !lambda || p->stats.max_constraint_violation > tol
		|| p->stats.kkt_error > fmax(fmax(tol,p->opt.step_tol),p->opt.acceptable_tol))return 0;
	for(int row = 0; row < v->n_rel; ++row){
		double bound[2];
		if(!a4sqp_c_product_bounds(v,row,lambda[row],tol,bound))continue;
		int first = v->jac_row_start[row];
		int a = v->jac_col_index[first], b = v->jac_col_index[first+1];
		if(x[a] == bound[0] && x[b] == bound[1])continue;

		/* Verify the original equations and the loss of the row gradient.
		 * Recompute stationarity at the new point before allowing a stop. */
		double old_a = x[a], old_b = x[b], worst;
		x[a] = bound[0];
		x[b] = bound[1];
		int on_corner = !a4sqp_c_build_view(solve,x,A4SQP_VIEW_VIOLATION) && !solve->callback_error
			&& v->obj_value <= obj_limit && v->rel_residual[row] == v->rel_lower[row];
		if(on_corner && !a4sqp_c_build_view(solve,x,A4SQP_VIEW_COMPLETE) && !solve->callback_error){
			int k = v->jac_row_start[row];
			while(k < v->jac_row_start[row+1] && v->jac_value[k] == 0.0)++k;
			a4sqp_c_view_violation(v,&worst);
			if(k == v->jac_row_start[row+1] && worst <= tol){
				solve->lambda[row] = 0.0;
				changed = 1;
				continue;
			}
		}
		x[a] = old_a;
		x[b] = old_b;
		solve->callback_error = 0;
		if(a4sqp_c_build_view(solve,x,A4SQP_VIEW_FULL) || solve->callback_error)return -1;
	}
	return changed;
}

/* At an infeasible stationary point the objective supplies no first-order
 * direction. Let the existing nonlinear restoration step try feasibility. */
static double a4sqp_c_stationary_start_violation(const struct A4SqpCSolve *solve){
	const struct A4SqpView *v = &solve->view;
	const struct A4SqpCOptions *opt = &solve->problem->opt;
	if(!opt->restoration || !solve->has_objective || v->jac_nnz == 0){
		return 0;
	}
	for(int i = 0; i < v->n_var; ++i){
		if(fabs(v->scaled_obj_gradient[i]) > opt->feas_tol) return 0;
	}
	double violation = 0.0;
	a4sqp_c_view_violation(v,&violation);
	return violation > 10.0 * opt->feas_tol ? violation : 0.0;
}

enum A4SqpAttemptMode {
	A4SQP_ORDINARY_ATTEMPT,
	A4SQP_FIXED_SCALE_BFGS,
	A4SQP_SCALING_RETRY,
	A4SQP_CURVATURE_CONTINUATION
};

static enum A4SqpApplicationReturnStatus a4sqp_c_solve_impl(
	struct A4SqpCSolve *solve, double *x, enum A4SqpAttemptMode mode
){
	struct A4SqpProblemInfo *p = solve->problem;
	struct A4SqpTrustOptions trust_opt;
	int max_iter = p->opt.max_iter;
	int polish_when_feasible = mode == A4SQP_CURVATURE_CONTINUATION
		&& p->opt.reduced_gradient_polish == 2 && p->opt.acceptable_iter > 0;
	int iter;
	if(mode == A4SQP_CURVATURE_CONTINUATION && max_iter > 16){
		max_iter = 16;
	}
	a4sqp_c_project_x_to_bounds(p,x);
	if(a4sqp_c_build_view(solve,x,A4SQP_VIEW_FULL)){
		return A4SqpInsufficientMemory;
	}
	if(solve->callback_error){
		return A4SqpInvalidNumberDetected;
	}
	if(solve->initial_scales){
		memcpy(solve->initial_scales,solve->view.var_scale,(size_t)p->n*sizeof(double));
		memcpy(solve->initial_scales+p->n,solve->view.rel_scale,(size_t)p->m*sizeof(double));
	}
	if(mode == A4SQP_SCALING_RETRY){
		if(a4sqp_c_try_feasible_restart(solve,x)) return A4SqpInsufficientMemory;
		if(solve->callback_error) return A4SqpInvalidNumberDetected;
	}
	double initial_violation = a4sqp_c_original_max_violation(&solve->view);
	solve->elastic_penalty = p->opt.elastic_penalty;
	if(p->m > 0){
		if(solve->has_objective && a4sqp_c_streq(p->opt.hessian,"BFGS_LAGRANGIAN")){
			solve->secant_multiplier = A4SQP_NEW_ARRAY_CLEAR(double,p->m);
			solve->old_constraint_gradient = A4SQP_NEW_ARRAY_CLEAR(double,p->n);
			solve->new_constraint_gradient = A4SQP_NEW_ARRAY_CLEAR(double,p->n);
			if(!solve->secant_multiplier || !solve->old_constraint_gradient || !solve->new_constraint_gradient){
				return A4SqpInsufficientMemory;
			}
		}
		solve->lambda = A4SQP_NEW_ARRAY_CLEAR(double,p->m);
		if(solve->lambda == NULL){
			return A4SqpInsufficientMemory;
		}
	}
	a4sqp_c_trust_options(&p->opt,&trust_opt);
	solve->trust_radius = a4sqp_trust_initial_radius(&trust_opt);
	a4sqp_core_restoration_state_init(&solve->restoration_state);
	double residual_reference = HUGE_VAL, primal_reference = HUGE_VAL;
	int last_progress = 0;
	for(iter = 0; iter < max_iter; ++iter){
		struct A4SqpCCoreStepCtx step_ctx;
		struct A4SqpCoreStepOptions step_options;
		struct A4SqpCoreStepOps step_ops;
		struct A4SqpCoreStepStats step_stats;
		struct A4SqpCLineSearchCtx line_ctx;
		struct A4SqpVectorLineSearchOps line_ops;
		struct A4SqpLineSearchOptions line_options;
		struct A4SqpLineSearchResult line_result;
		enum A4SqpCoreStepStatus step_status;
		double maxvio = 0.0;
		if(a4sqp_c_has_converged(solve)){
			int changed = iter == 0 ? a4sqp_c_check_product_corner(solve,x) : 0;
			if(changed < 0)return A4SqpInvalidNumberDetected;
			if(!changed || a4sqp_c_has_converged(solve)){
				p->stats.iterations = iter;
				return A4SqpSolveSucceeded;
			}
		}
		memset(&step_ctx,0,sizeof(step_ctx));
		memset(&step_options,0,sizeof(step_options));
		memset(&step_ops,0,sizeof(step_ops));
		memset(&line_ctx,0,sizeof(line_ctx));
		memset(&line_ops,0,sizeof(line_ops));
		memset(&line_options,0,sizeof(line_options));
		memset(&line_result,0,sizeof(line_result));
		solve->step_evaluation_errors = 0;
		step_ctx.solve = solve;
		step_ctx.x = x;
		line_ctx.solve = solve;
		step_options.trust_qp_retries = p->opt.trust_qp_retries;
		step_options.trust_unconstrained = p->opt.trust_unconstrained;
		a4sqp_c_trust_options(&p->opt,&step_options.trust);
		step_options.trust_tiny_alpha = p->opt.trust_tiny_alpha;
		step_options.trust_tiny_radius_factor = p->opt.trust_tiny_radius_factor;
		step_options.elastic_penalty = solve->elastic_penalty;
		step_options.feas_tol = p->opt.feas_tol;
		step_options.refine_complementarity = a4sqp_c_refine_complementarity(p);
		int stalled_at_feasible_point = p->opt.kkt_convergence && p->m > 0
			&& solve->accepted_step_count && solve->last_step_norm == 0.0
			&& p->stats.max_constraint_violation <= p->opt.feas_tol
			&& p->stats.dual_infeasibility_inf > fmax(p->opt.feas_tol,p->opt.step_tol);
		/* Snapping a small residual to zero can freeze a nearly singular
		 * product row. Keep the actual gaps on the next corrected step. */
		if(p->opt.second_order_correction && stalled_at_feasible_point){
			step_options.refine_complementarity = 1;
		}
		step_options.restoration.enable = p->opt.restoration;
		step_options.restoration.trigger_iter = p->opt.restoration_trigger_iter;
		step_options.restoration.max_iter = p->opt.restoration_max_iter;
		step_options.restoration.improve = p->opt.restoration_improve;
		step_options.restoration.margin = p->opt.restoration_margin;
		step_options.restoration.handoff_reduction = p->opt.restoration_handoff_reduction;
		step_options.restoration.reentry_factor = p->opt.restoration_reentry_factor;
		step_options.restoration_state = &solve->restoration_state;
		line_options.max_backtrack = p->opt.max_backtrack;
		line_options.merit_tol = p->opt.merit_tol;
		line_options.feas_tol = p->opt.feas_tol;
		line_options.step_tol = p->opt.step_tol;
		line_options.armijo_coeff = p->opt.armijo_coeff;
		line_options.trust_accept = p->opt.trust_accept;
		line_options.elastic_penalty = solve->elastic_penalty;
		line_options.filter_accept = p->opt.filter_accept;
		line_options.filter_margin = p->opt.filter_margin;
		line_options.second_order_correction = p->opt.second_order_correction;
		line_options.soc_max_iter = p->opt.soc_max_iter;
		line_ops.evaluate = a4sqp_c_ls_evaluate;
		line_ops.accepted = a4sqp_c_ls_accepted;
		step_ops.prepare_hessian = a4sqp_c_core_prepare_hessian;
		step_ops.solve_qp = a4sqp_c_core_solve_qp;
		step_ops.after_qp_solve = a4sqp_c_core_after_qp_solve;
		double start_violation = iter == 0 ? a4sqp_c_stationary_start_violation(solve) : 0.0;
		if(start_violation > 0.0){
			line_options.restoration_margin = p->opt.restoration_margin;
			int restoration_status = a4sqp_core_nonlinear_restoration_step(
				&solve->view,&line_options,&line_ops,&line_ctx,x,solve->trust_radius,&line_result);
			solve->restored_stationary_start = restoration_status == 0;
			if(restoration_status < 0){
				/* The callback failed to rebuild the original view. */
				if(a4sqp_c_build_view(solve,x,A4SQP_VIEW_FULL)) return A4SqpInsufficientMemory;
				if(solve->callback_error) return A4SqpInvalidNumberDetected;
			}
		}
		if(iter == 0 && solve->restored_stationary_start){
			memset(&step_stats,0,sizeof(step_stats));
			step_stats.phase = A4SQP_CORE_PHASE_RESTORATION;
			step_stats.restoration_iterations = 1;
			step_stats.restoration_entries = 1;
			step_stats.phase_changed = 1;
			step_status = A4SQP_CORE_STEP_ACCEPTED;
			a4sqp_core_restoration_force_entry(&solve->restoration_state,start_violation);
		}else{
			step_status = a4sqp_core_solve_step(
				&solve->view,
				&solve->qp,
				&solve->trust_radius,
				&step_options,
				&step_ops,
				&step_ctx,
				&line_options,
				&line_ops,
				x,
				solve->has_objective,
				&line_result,
				&step_stats
			);
		}
		if(solve->backup_error)return A4SqpInsufficientMemory;
		if(line_result.accepted || step_status == A4SQP_CORE_STEP_LINE_SEARCH_ERROR){
			a4sqp_c_record_line_search_result(solve,&line_result);
		}
		a4sqp_c_accumulate_core_step_stats(p,&step_stats);
		if(step_status != A4SQP_CORE_STEP_ACCEPTED){
			if(
				step_status == A4SQP_CORE_STEP_LINE_SEARCH_ERROR && solve->view_valid
				&& a4sqp_c_uses_exact_hessian(p)
			){
				a4sqp_dense_hessian_destroy(&solve->bfgs_hess);
				a4sqp_c_clear_updates(solve);
				memset(&step_stats,0,sizeof(step_stats));
				memset(&line_result,0,sizeof(line_result));
				solve->step_evaluation_errors = 0;
				step_ctx.force_bfgs_fallback = 1;
				step_ctx.hessian_memory_error = 0;
				step_status = a4sqp_core_solve_step(
					&solve->view,
					&solve->qp,
					&solve->trust_radius,
					&step_options,
					&step_ops,
					&step_ctx,
					&line_options,
					&line_ops,
					x,
					solve->has_objective,
					&line_result,
					&step_stats
				);
				if(solve->backup_error)return A4SqpInsufficientMemory;
				if(line_result.accepted || step_status == A4SQP_CORE_STEP_LINE_SEARCH_ERROR){
					a4sqp_c_record_line_search_result(solve,&line_result);
				}
				a4sqp_c_accumulate_core_step_stats(p,&step_stats);
			}
		}
		if(!solve->view_valid){
			return solve->view.obj_calc_errors || solve->view.calc_errors
				|| solve->view.obj_derivative_errors || solve->view.derivative_errors
				? A4SqpInvalidNumberDetected : A4SqpInsufficientMemory;
		}
		if(step_status != A4SQP_CORE_STEP_ACCEPTED){
			solve->terminal_step = step_status;
			if(step_status == A4SQP_CORE_STEP_QP_ERROR){
				solve->terminal_highs_model_status = solve->qp.highs_model_status;
			}
			if(step_status == A4SQP_CORE_STEP_HESSIAN_ERROR && solve->callback_error){
				return A4SqpInvalidNumberDetected;
			}
			if(step_status == A4SQP_CORE_STEP_HESSIAN_ERROR && step_ctx.hessian_memory_error){
				return A4SqpInsufficientMemory;
			}
			a4sqp_c_refresh_stats(solve,iter + 1);
			if(a4sqp_c_has_converged(solve)){
				return A4SqpSolveSucceeded;
			}
			if(a4sqp_c_acceptability_satisfied(solve)){
				return A4SqpSolvedToAcceptableLevel;
			}
			if(a4sqp_c_try_terminal_reduced_gradient_polish(solve,x)){
				a4sqp_c_refresh_stats(solve,iter + 1);
				if(a4sqp_c_has_converged(solve)){
					return A4SqpSolveSucceeded;
				}
				if(a4sqp_c_acceptability_satisfied(solve)){
					return A4SqpSolvedToAcceptableLevel;
				}
			}
			/* Changing Jacobian row weights can mask a worsening residual.
			 * Check for progress in the original units before the AUTO retry. */
			solve->retry_without_row_scaling = step_status == A4SQP_CORE_STEP_LINE_SEARCH_ERROR
				&& p->stats.qp_failures == 0
				&& p->stats.max_constraint_violation > p->opt.feas_tol
				&& initial_violation > p->opt.feas_tol
				&& a4sqp_c_original_max_violation(&solve->view) >= initial_violation;
			return A4SqpErrorInStepComputation;
		}
		++solve->accepted_step_count;
		a4sqp_c_refresh_stats(solve,iter + 1);
		if(a4sqp_c_try_stationarity_correction(solve,x,0)){
			a4sqp_c_refresh_stats(solve,iter + 1);
		}
		if(p->opt.reduced_gradient_polish == 1 && a4sqp_c_try_reduced_gradient_polish(solve,x,&line_options,&line_ops,&line_ctx)){
			a4sqp_c_refresh_stats(solve,iter + 1);
		}
		if(a4sqp_c_should_try_fallback_reduced_gradient_polish(solve) && a4sqp_c_try_reduced_gradient_polish(solve,x,&line_options,&line_ops,&line_ctx)){
			a4sqp_c_refresh_stats(solve,iter + 1);
		}
		if(a4sqp_c_try_active_bound_release(solve,x,&line_options,&line_ops,&line_ctx)){
			a4sqp_c_refresh_stats(solve,iter + 1);
		}
		int changed = a4sqp_c_check_product_corner(solve,x);
		if(changed < 0)return A4SqpInvalidNumberDetected;
		if(changed)a4sqp_c_refresh_stats(solve,iter + 1);
		maxvio = p->stats.max_constraint_violation;
		if(
			solve->elastic_penalty_saturated
			&& maxvio > p->opt.feas_tol
			&& solve->elastic_penalty < p->opt.elastic_penalty_max
		){
			double next_penalty = solve->elastic_penalty * p->opt.elastic_penalty_growth;
			if(next_penalty > p->opt.elastic_penalty_max || !isfinite(next_penalty)){
				next_penalty = p->opt.elastic_penalty_max;
			}
			if(next_penalty > solve->elastic_penalty){
				solve->elastic_penalty = next_penalty;
			}
		}
		if(p->intermediate_cb != NULL){
			if(!p->intermediate_cb(
				solve->restoration_state.active ? A4SqpRestorationPhaseMode : A4SqpRegularMode,
				p->stats.iterations,
				solve->view.obj_value,
				p->stats.max_constraint_violation,
				p->stats.dual_infeasibility_inf,
				p->stats.complementarity_inf,
				solve->last_step_norm,
				p->stats.regularization_size,
				0.0,
				solve->last_alpha,
				solve->last_ls_trials,
				solve->user_data
			)){
				return A4SqpUserRequestedStop;
			}
		}
		if(a4sqp_c_has_converged(solve)){
			return A4SqpSolveSucceeded;
		}
		if(a4sqp_c_acceptably_converged(solve)){
			return A4SqpSolvedToAcceptableLevel;
		}
		/* A feasible zero step gives the convergence and complementarity
		 * checks a chance to finish. If the next search also leaves us at
		 * the same point, shrink the radius before rebuilding the QP. */
		if(stalled_at_feasible_point && step_stats.line_search_failures
			&& solve->last_step_norm == 0.0 && !solve->restoration_state.active){
			(void)a4sqp_trust_shrink_radius(&solve->trust_radius,&step_options.trust);
		}
		if(polish_when_feasible && a4sqp_c_original_max_violation(&solve->view) <= p->opt.acceptable_tol){
			polish_when_feasible = 0;
			if(a4sqp_c_try_terminal_reduced_gradient_polish(solve,x)){
				a4sqp_c_refresh_stats(solve,iter + 1);
				if(a4sqp_c_has_converged(solve)) return A4SqpSolveSucceeded;
				if(a4sqp_c_acceptability_satisfied(solve)) return A4SqpSolvedToAcceptableLevel;
			}
		}
		if(solve->monitor_exact_progress && iter+1 < max_iter){
			double primal = p->stats.max_constraint_violation;
			double residual = fmax(p->stats.kkt_error,primal);
			if(isfinite(primal) && primal > p->opt.acceptable_tol && primal <= 0.9*primal_reference){
				primal_reference = primal;
				last_progress = iter+1;
			}
			if(!isfinite(residual) || residual <= 10*p->opt.acceptable_tol || residual <= 0.9*residual_reference){
				residual_reference = residual;
				last_progress = iter+1;
			}
			if(iter+1-last_progress >= 24){
				solve->stalled_exact_attempt = 1;
				max_iter = iter+1;
			}
		}
	}
	if(a4sqp_c_try_terminal_reduced_gradient_polish(solve,x)){
		a4sqp_c_refresh_stats(solve,max_iter);
		if(a4sqp_c_has_converged(solve)){
			return A4SqpSolveSucceeded;
		}
		if(a4sqp_c_acceptability_satisfied(solve)){
			return A4SqpSolvedToAcceptableLevel;
		}
	}
	return A4SqpMaximumIterationsExceeded;
}

static void a4sqp_c_solve_state_init(
	struct A4SqpCSolve *solve,
	struct A4SqpProblemInfo *problem,
	A4SqpUserDataPtr user_data,
	const double *scale_start
){
	memset(solve,0,sizeof(*solve));
	solve->problem = problem;
	solve->scale_start = scale_start;
	solve->user_data = user_data;
	solve->has_objective = problem != NULL && problem->eval_f != NULL;
	a4sqp_dense_hessian_init(&solve->hess);
	a4sqp_dense_hessian_init(&solve->bfgs_hess);
	a4sqp_view_init(&solve->view);
	a4sqp_qp_init(&solve->qp);
	a4sqp_core_multiplier_estimate_init(&solve->lambda_est);
}

static void a4sqp_c_solve_state_destroy(struct A4SqpCSolve *solve){
	if(solve == NULL){
		return;
	}
	A4SQP_FREE(solve->row_hessian_cache);
	a4sqp_sparse_hessian_destroy(&solve->sparse);
	a4sqp_c_clear_updates(solve);
	a4sqp_dense_hessian_destroy(&solve->hess);
	a4sqp_dense_hessian_destroy(&solve->bfgs_hess);
	A4SQP_FREE(solve->secant_multiplier);
	A4SQP_FREE(solve->old_constraint_gradient);
	A4SQP_FREE(solve->new_constraint_gradient);
	A4SQP_FREE(solve->lambda);
	solve->lambda = NULL;
	a4sqp_core_multiplier_estimate_destroy(&solve->lambda_est);
	a4sqp_qp_destroy(&solve->qp);
	A4SQP_FREE(solve->jac_rows);
	A4SQP_FREE(solve->jac_cols);
	A4SQP_FREE(solve->jac_values);
	A4SQP_FREE(solve->jac_next);
	a4sqp_view_destroy(&solve->view);
}

static int a4sqp_c_should_restart_with_bfgs(
	const struct A4SqpProblemInfo *p,
	enum A4SqpApplicationReturnStatus status
){
	if(p == NULL || !a4sqp_c_uses_exact_hessian(p) || p->opt.hess_fallback_ratio <= 0.0){
		return 0;
	}
	if(status == A4SqpErrorInStepComputation){
		return 1;
	}
	if(status != A4SqpMaximumIterationsExceeded){
		return 0;
	}
	return p->stats.kkt_error > p->opt.acceptable_tol
		|| p->stats.max_constraint_violation > p->opt.acceptable_tol;
}

/* Try starting-value nominals on a mixed-scale AUTO retry. Use two decades
 * of spread as a heuristic and honor explicit variable and row scales. */
static int a4sqp_c_set_retry_nominals(struct A4SqpCSolve *solve, int n, const double *start){
	struct A4SqpProblemInfo *p = solve->problem;
	double smallest = HUGE_VAL, largest = 0.0;
	if(n != p->n || p->m <= 0 || p->x_scale || p->g_scale || !a4sqp_c_streq(p->opt.variable_scale_priority,"AUTO"))return 0;
	for(int i = 0; i < n; ++i){
		if(!isfinite(start[i])) return 0;
		double nominal = fmax(1.0,fabs(start[i]));
		smallest = fmin(smallest,nominal);
		largest = fmax(largest,nominal);
	}
	if(largest / smallest < 100.0) return 0;
	solve->scale_start = start;
	return 1;
}

static int a4sqp_c_should_retry_auto_scaling(
	const struct A4SqpCSolve *solve,
	const char *original_scaleopt,
	enum A4SqpApplicationReturnStatus status
){
	const struct A4SqpProblemInfo *p = solve->problem;
	if(!a4sqp_c_streq(original_scaleopt,"AUTO")){
		return 0;
	}
	if(p->x_scale != NULL || p->g_scale != NULL){
		return 0;
	}
	return status == A4SqpMaximumIterationsExceeded || status == A4SqpErrorInStepComputation;
}

static const char *a4sqp_c_termination_reason(const struct A4SqpCSolve *solve,
		enum A4SqpApplicationReturnStatus status){
	switch(status){
	case A4SqpSolveSucceeded: return "converged";
	case A4SqpSolvedToAcceptableLevel: return "acceptable";
	case A4SqpUserRequestedStop: return "user_stop";
	case A4SqpMaximumIterationsExceeded: return solve->stalled_exact_attempt ? "stalled_exact_model" : "iteration_limit";
	case A4SqpInsufficientMemory: return "insufficient_memory";
	case A4SqpInvalidNumberDetected:
		if(solve->view.obj_calc_errors) return "objective_value";
		if(solve->view.obj_derivative_errors) return "objective_gradient";
		if(solve->view.calc_errors) return "constraint_values";
		if(solve->view.derivative_errors) return "constraint_jacobian";
		if(solve->terminal_step == A4SQP_CORE_STEP_HESSIAN_ERROR) return "hessian_evaluation";
		return "evaluation";
	case A4SqpErrorInStepComputation:
		switch(solve->terminal_step){
		case A4SQP_CORE_STEP_HESSIAN_ERROR: return "hessian_preparation";
		case A4SQP_CORE_STEP_QP_BUILD_ERROR: return "qp_construction";
		case A4SQP_CORE_STEP_QP_ERROR: return "qp_solve";
		case A4SQP_CORE_STEP_LINE_SEARCH_ERROR: return "line_search";
		default: return "step_computation";
		}
	default: return "unknown";
	}
}

static int a4sqp_c_have_attempt_slots(const struct A4SqpProblemInfo *p, size_t needed){
	const size_t capacity = sizeof(p->attempts)/sizeof(p->attempts[0]);
	return needed <= capacity && (size_t)p->attempt_count <= capacity - needed;
}

static enum A4SqpApplicationReturnStatus a4sqp_c_run_attempt(
		struct A4SqpCSolve *solve, double *x, enum A4SqpAttemptMode mode){
	struct A4SqpProblemInfo *p = solve->problem;
	if(!a4sqp_c_have_attempt_slots(p,1)){
		p->returned = NULL;
		return A4SqpInternalError;
	}
	enum A4SqpApplicationReturnStatus status = a4sqp_c_solve_impl(solve,x,mode);
	struct A4SqpTermination *t = &p->attempts[p->attempt_count++];
	p->returned = t;
	memset(t,0,sizeof(*t));
	t->status = status;
	t->attempt = p->attempt_count;
	t->iterations = p->stats.iterations;
	t->reason = a4sqp_c_termination_reason(solve,status);
	strcpy(t->hessian,p->fit_workspace ? "GAUSS_NEWTON" : p->opt.hessian);
	strcpy(t->row_scaling,p->g_scale ? "SUPPLIED" : p->opt.scaleopt);
	if(status == A4SqpErrorInStepComputation){
		t->step_evaluation_errors = solve->step_evaluation_errors;
		t->highs_model_status = solve->terminal_highs_model_status;
		t->qp_limit_option = a4sqp_qp_limit_option(t->highs_model_status);
		if((a4sqp_c_streq(t->qp_limit_option,"qp_iteration_limit") && p->opt.qp_iteration_limit == 0)
			|| (a4sqp_c_streq(t->qp_limit_option,"qp_time_limit") && p->opt.qp_time_limit == 0)){
			t->qp_limit_option = NULL;
		}
	}
	t->feasibility_tolerance = p->opt.feas_tol;
	t->step_tolerance = p->opt.step_tol;
	t->optimality_tolerance = (p->opt.kkt_convergence || p->m)
		? fmax(p->opt.step_tol,p->opt.feas_tol) : p->opt.feas_tol;
	t->acceptable_tolerance = p->opt.acceptable_iter > 0 ? p->opt.acceptable_tol : 0;
	t->metrics_valid = solve->view_valid && status != A4SqpInvalidNumberDetected
		&& status != A4SqpInsufficientMemory;
	if(t->metrics_valid){
		t->violation = p->stats.max_constraint_violation;
		t->projected_gradient = p->stats.projected_gradient_inf;
		t->stationarity = p->stats.dual_infeasibility_inf;
		t->complementarity = p->stats.complementarity_inf;
		t->step_norm = solve->last_step_norm;
		if(!solve->has_objective){
			t->criterion = "feasibility_and_step";
		}else if(p->opt.kkt_convergence){
			t->criterion = "kkt";
		}else if(p->m == 0){
			t->criterion = "projected_gradient";
		}else if(status == A4SqpSolveSucceeded || status == A4SqpSolvedToAcceptableLevel){
			double tol = status == A4SqpSolvedToAcceptableLevel ? t->acceptable_tolerance : t->optimality_tolerance;
			t->criterion = t->projected_gradient <= tol ? "projected_gradient" : "small_step";
		}else{
			t->criterion = "projected_gradient_or_small_step";
		}
	}
	return status;
}

A4SqpBool GetA4SqpTermination(A4SqpProblem p, A4SqpInt attempt, struct A4SqpTermination *record){
	if(!p || !record || attempt < 0 || attempt > p->attempt_count)return A4SQP_FALSE;
	const struct A4SqpTermination *t = attempt ? &p->attempts[attempt-1] : p->returned;
	if(!t)return A4SQP_FALSE;
	*record = *t;
	return A4SQP_TRUE;
}

static void a4sqp_c_store_result(struct A4SqpCSolve *solve, double *g, double *obj_val, double *mult_g){
	struct A4SqpProblemInfo *p = solve->problem;
	if(g != NULL && solve->view_valid && p->m > 0){
		for(int i = 0; i < p->m; ++i){
			g[i] = solve->view.rel_residual[i];
		}
	}
	if(obj_val != NULL){
		*obj_val = solve->has_objective ? solve->view.obj_value : 0.0;
	}
	if(mult_g != NULL){
		for(int i = 0; i < p->m; ++i){
			mult_g[i] = (solve->qp.row_dual != NULL && i < solve->qp.num_row) ? solve->qp.row_dual[i] : 0.0;
		}
	}
	if(solve->view_valid){
		p->stats.objective = solve->has_objective ? solve->view.obj_value : 0.0;
		p->stats.merit_after = solve->last_merit_after;
		p->stats.model_merit_after = solve->last_model_merit_after;
		p->stats.predicted_reduction = solve->last_predicted_reduction;
		p->stats.alpha = solve->last_alpha;
		p->stats.trust_ratio = solve->last_trust_ratio;
		p->stats.linearized_violation = solve->last_linearized_violation;
		p->stats.final_step_norm = solve->last_step_norm;
		p->stats.final_trust_radius = solve->trust_radius;
		p->stats.final_elastic_max = solve->last_elastic_max;
		p->stats.regularization_size = solve->hess.last_reg;
		p->stats.max_constraint_violation_sum = a4sqp_c_measure_convergence(solve,p->opt.feas_tol);
	}
}

/* The small dense QR repair is intentionally bounded independently of the SQP
 * workspace. z contains only variables with zero initial objective partial. */
enum { A4SQP_REPAIR_VARS = 256, A4SQP_REPAIR_ROWS = 4096, A4SQP_REPAIR_ITER = 6 };
struct A4SqpRepair {
	struct A4SqpProblemInfo *p;
	void *user;
	double *point, *rows, *dense, *values;
	int *irow, *jcol;
	const double *scale_start;
	double nominal[A4SQP_REPAIR_VARS];
	int nnz, q, reduced[A4SQP_REPAIR_VARS], cached, structure;
	int f_calls, gradient_calls, g_calls, jac_calls;
	double violation;
};

static int a4sqp_repair_residuals(void *data, const double *z, double *r){
	struct A4SqpRepair *fit = data;
	struct A4SqpProblemInfo *p = fit->p;
	for(int j = 0; j < p->n; ++j){
		if(fit->reduced[j] >= 0)fit->point[j] = z[fit->reduced[j]] * fit->nominal[j];
	}
	fit->cached = 0;
	++fit->g_calls;
	if(!p->eval_g(p->n,fit->point,A4SQP_TRUE,p->m,fit->rows,fit->user))return 1;
	fit->violation = 0;
	for(int i = 0; i < p->m; ++i){
		double c = fit->rows[i];
		double gap = 0;
		if(!isfinite(c))return 1;
		if(p->g_l[i] > p->opt.nlp_lower_bound_inf && c < p->g_l[i])gap = c - p->g_l[i];
		if(p->g_u[i] < p->opt.nlp_upper_bound_inf && c > p->g_u[i])gap = c - p->g_u[i];
		r[i] = gap * (p->g_scale ? p->g_scale[i] : 1.0);
		if(!isfinite(r[i]))return 1;
		fit->violation = fmax(fit->violation,fabs(r[i]));
	}
	return 0;
}

static int a4sqp_repair_jacobian(struct A4SqpRepair *fit){
	struct A4SqpProblemInfo *p = fit->p;
	const int nnz = fit->nnz;
	if(!fit->structure){
		if(!a4sqp_c_eval_jacobian(p,fit->point,A4SQP_FALSE,nnz,
			fit->irow,fit->jcol,NULL,fit->user))return 1;
		fit->structure = 1;
	}
	++fit->jac_calls;
	if(!a4sqp_c_eval_jacobian(p,fit->point,A4SQP_FALSE,nnz,
		fit->irow,fit->jcol,fit->values,fit->user))return 1;
	memset(fit->dense,0,(size_t)p->m*fit->q*sizeof(double));
	for(int k = 0; k < nnz; ++k){
		if(fit->values[k] == 0)continue;
		int row = fit->irow[k] - p->index_style;
		int col = fit->jcol[k] - p->index_style;
		int j = fit->reduced[col];
		if(j >= 0)fit->dense[(size_t)row*fit->q+j] += fit->values[k]*fit->nominal[col]*(p->g_scale ? p->g_scale[row] : 1.0);
	}
	fit->cached = 1;
	return 0;
}

static int a4sqp_repair_row(void *data, int row, int cap, int *cols, double *values, int *nnz){
	struct A4SqpRepair *fit = data;
	struct A4SqpProblemInfo *p = fit->p;
	*nnz = 0;
	if(p->g_l[row] != p->g_u[row]
		&& (p->g_l[row] <= p->opt.nlp_lower_bound_inf || fit->rows[row] >= p->g_l[row])
		&& (p->g_u[row] >= p->opt.nlp_upper_bound_inf || fit->rows[row] <= p->g_u[row]))return 0;
	if(!fit->cached && a4sqp_repair_jacobian(fit))return 1;
	if(cap < fit->q)return 1;
	for(int j = 0; j < fit->q; ++j){
		double a = fit->dense[(size_t)row*fit->q+j];
		if(a != 0){
			cols[*nnz] = j;
			values[(*nnz)++] = a;
		}
	}
	return 0;
}

static const char *a4sqp_repair_start(struct A4SqpRepair *fit){
	struct A4SqpProblemInfo *p = fit->p;
	double z[A4SQP_REPAIR_VARS], lower[A4SQP_REPAIR_VARS], upper[A4SQP_REPAIR_VARS];
	double gradient[A4SQP_REPAIR_VARS], f0, f1;
	++fit->f_calls;
	if(!p->eval_f(p->n,fit->point,A4SQP_TRUE,&f0,fit->user) || !isfinite(f0))return "objective evaluation failed";
	++fit->gradient_calls;
	if(!p->eval_grad_f(p->n,fit->point,A4SQP_FALSE,gradient,fit->user))return "objective gradient evaluation failed";
	int movable = 0;
	for(int j = 0; j < p->n; ++j){
		fit->reduced[j] = -1;
		if(!isfinite(gradient[j]))return "objective gradient evaluation failed";
		if(p->x_l[j] >= p->x_u[j])continue;
		++movable;
		if(gradient[j] != 0)continue;
		fit->reduced[j] = fit->q;
		double scale = p->x_scale ? p->x_scale[j] : 1;
		fit->nominal[j] = fit->scale_start ? a4sqp_start_nominal(fit->scale_start[j],scale) : scale;
		lower[fit->q] = a4sqp_lower_bound(p->x_l[j],p->opt.nlp_lower_bound_inf);
		upper[fit->q] = a4sqp_upper_bound(p->x_u[j],p->opt.nlp_upper_bound_inf);
		if(!a4sqp_core_is_lower_inf(lower[fit->q]))lower[fit->q] /= fit->nominal[j];
		if(!a4sqp_core_is_upper_inf(upper[fit->q]))upper[fit->q] /= fit->nominal[j];
		z[fit->q++] = fit->point[j]/fit->nominal[j];
	}
	if(!fit->q || fit->q == movable)return "no eligible subset of variables";
	double *r = A4SQP_NEW_ARRAY(double,p->m);
	fit->rows = A4SQP_NEW_ARRAY(double,p->m);
	const char *reason = "workspace unavailable";
	if(!r || !fit->rows)goto done;
	if(a4sqp_repair_residuals(fit,z,r)){reason = "constraint evaluation failed"; goto done;}
	double initial = fit->violation;
	if(initial <= p->opt.feas_tol){reason = "start already feasible"; goto done;}
	if((size_t)p->m > SIZE_MAX / sizeof(*fit->dense) / (size_t)fit->q)goto done;
	fit->dense = A4SQP_NEW_ARRAY(double,(size_t)p->m*fit->q);
	fit->nnz = p->nele_jac;
	fit->irow = A4SQP_NEW_ARRAY_CLEAR(int,fit->nnz);
	fit->jcol = A4SQP_NEW_ARRAY_CLEAR(int,fit->nnz);
	fit->values = A4SQP_NEW_ARRAY_CLEAR(double,fit->nnz);
	if(!fit->dense || !fit->irow || !fit->jcol || !fit->values)goto done;
	struct A4SqpLsqProblem lsq = {.n_var=fit->q,.n_res=p->m,.x_lower=lower,.x_upper=upper,
		.userdata=fit,.eval_residuals=a4sqp_repair_residuals,.eval_jacobian_row=a4sqp_repair_row};
	struct A4SqpLsqOptions opt = {.mode=A4SQP_LSQ_MODE_LM,.linear_solver=A4SQP_LSQ_LINEAR_DENSE_QR,
		.max_iter=A4SQP_REPAIR_ITER,.max_backtrack=5,.grad_tol=1e-10,.step_tol=1e-12};
	struct A4SqpLsqStats stats = {0};
	enum A4SqpLsqStatus result = a4sqp_lsq_solve(&lsq,&opt,z,&stats);
	reason = "least-squares repair failed";
	if(result != A4SQP_LSQ_SOLVED && result != A4SQP_LSQ_MAX_ITER)goto done;
	if(a4sqp_repair_residuals(fit,z,r))goto done;
	reason = "constraint violation did not halve";
	if(fit->violation >= 0.5*initial)goto done;
	reason = "objective evaluation failed";
	++fit->f_calls;
	if(!p->eval_f(p->n,fit->point,A4SQP_FALSE,&f1,fit->user) || !isfinite(f1))goto done;
	/* Objective scaling can reverse the sense of optimization. */
	double delta = p->obj_scaling < 0 ? f0-f1 : f1-f0;
	reason = delta <= 16*DBL_EPSILON*(1+fabs(f0)) ? NULL : "objective increased";
done:
	A4SQP_FREE(r);
	A4SQP_FREE(fit->rows);
	A4SQP_FREE(fit->dense);
	A4SQP_FREE(fit->irow);
	A4SQP_FREE(fit->jcol);
	A4SQP_FREE(fit->values);
	return reason;
}

/* Keep at most one failed endpoint. The budget covers the saved view and
 * comparison buffers, excluding the LP backend's temporary workspace. */
enum { A4SQP_ENDPOINT_BYTES = 64 * 1024 };

struct A4SqpEndpoint {
	struct A4SqpView view;
	struct A4SqpSolveStats stats;
	double *scales, *fit, *mult;
	double maximum, sum;
	struct A4SqpTermination *termination;
};

/* Caller-owned outputs and the original start survive individual SQP states.
 * Rejected trials remain in the chronological attempt history. */
struct A4SqpRun {
	struct A4SqpEndpoint saved;
	struct A4SqpProblemInfo *p;
	A4SqpUserDataPtr user;
	double *x, *g, *obj, *mult_g;
	double *initial;
	int initial_n;
	char original_hessian[32], original_scaleopt[32];
	int exact_restart_allowed;
	int partial_recovery;
	const double *scale_start;
	enum A4SqpApplicationReturnStatus status;
};

/* Supplied scales and fixed-scale retries have their own selection policy.
 * For automatic scaling freeze the starting scales before any SQP steps. */
static void a4sqp_c_prepare_endpoint(struct A4SqpRun *run, struct A4SqpCSolve *solve){
	struct A4SqpProblemInfo *p = run->p;
	struct A4SqpEndpoint *saved = &run->saved;
	if(!solve->has_objective || !p->opt.kkt_convergence || p->fit_workspace
		|| p->n <= 0 || p->m <= 0 || p->nele_jac <= 0 || p->x_scale || p->g_scale
		|| !a4sqp_c_streq(run->original_scaleopt,"AUTO")
		|| !a4sqp_c_streq(p->opt.variable_scale_priority,"AUTO"))return;
	uint64_t scales = (uint64_t)p->n + p->m;
	uint64_t count = scales + p->m + 1 + (run->mult_g ? p->m : 0);
	uint64_t bytes = a4sqp_view_callback_bytes(p->n,p->m,p->nele_jac);
	if(sizeof(*saved) + bytes + count*sizeof(double) > A4SQP_ENDPOINT_BYTES)return;
	saved->scales = A4SQP_NEW_ARRAY(double,count);
	if(!saved->scales)return;
	saved->fit = saved->scales + scales;
	if(run->mult_g)saved->mult = saved->fit + p->m + 1;
	solve->initial_scales = saved->scales;
}

/* Compare primal errors cheaply, before touching the derivative arrays.
 * Scale the differences to avoid cancellation near an active bound. */
static int a4sqp_c_endpoint_violation(const struct A4SqpRun *run, const struct A4SqpCSolve *solve,
		double *maximum, double *sum){
	const struct A4SqpProblemInfo *p = run->p;
	const struct A4SqpView *v = &solve->view;
	const double *scale = run->saved.scales;
	if(!scale || (run->status != A4SqpMaximumIterationsExceeded && run->status != A4SqpErrorInStepComputation)
		|| solve->callback_error || !solve->view_valid || !p->returned
		|| !p->returned->metrics_valid || !isfinite(v->obj_value)
		|| memcmp(v->var_value,run->x,(size_t)p->n*sizeof(double)))return 0;
	*maximum = *sum = 0.0;
	for(int j = 0; j < p->n; ++j){
		double x = v->var_value[j];
		if(!(scale[j] > 0.0) || !isfinite(scale[j]))return 0;
		*maximum = fmax(*maximum,fmax(v->var_lower[j]-x,x-v->var_upper[j])/scale[j]);
	}
	for(int i = 0; i < p->m; ++i){
		double x = v->rel_residual[i], row = scale[p->n+i];
		if(!(row > 0.0) || !isfinite(row))return 0;
		double gap = fmax(0.0,fmax(v->rel_lower[i]-x,x-v->rel_upper[i]))*row;
		*maximum = fmax(*maximum,gap);
		*sum += gap;
	}
	return isfinite(*maximum) && isfinite(*sum);
}

static void a4sqp_c_save_endpoint(struct A4SqpRun *run, struct A4SqpCSolve *solve){
	struct A4SqpEndpoint *saved = &run->saved;
	double maximum, sum;
	if(!a4sqp_c_endpoint_violation(run,solve,&maximum,&sum)){
		saved->termination = NULL;
		return;
	}
	double f = solve->view.obj_value;
	if(saved->termination && saved->view.obj_value <= f && saved->maximum <= maximum
		&& (saved->view.obj_value < f || saved->maximum < maximum))return;
	a4sqp_c_store_result(solve,NULL,NULL,saved->mult);
	saved->stats = run->p->stats;
	saved->termination = run->p->returned;
	saved->maximum = maximum;
	saved->sum = sum;
	/* Transfer ownership before destroying this attempt's dense workspace. */
	a4sqp_view_destroy(&saved->view);
	saved->view = solve->view;
	a4sqp_view_init(&solve->view);
}

/* Both attempts have finished and their outputs have been exported. Reuse
 * the scaled arrays for comparison only, leaving the actual KKT tests alone. */
static int a4sqp_c_fit_endpoint(struct A4SqpRun *run, struct A4SqpView *v,
		double *dual, double *comp){
	struct A4SqpProblemInfo *p = run->p;
	double *fit = run->saved.fit;
	struct A4SqpQpSolveOptions options = {0};
	options.time_limit = p->opt.qp_time_limit;
	options.iteration_limit = p->opt.qp_iteration_limit;
	a4sqp_view_apply_fixed_scaling(v,run->saved.scales,run->saved.scales+p->n);
	if(!a4sqp_qp_fit_stationarity(v,p->opt.feas_tol,&options,fit))return 0;
	for(int i = 0; i <= p->m; ++i)if(!isfinite(fit[i]))return 0;
	struct A4SqpCoreView core;
	a4sqp_view_get_core(v,&core);
	*dual = fit[p->m];
	*comp = a4sqp_core_row_complementarity_inf(&core,fit,p->opt.feas_tol);
	return isfinite(*comp);
}

static int a4sqp_c_prefer_saved(struct A4SqpRun *run, struct A4SqpCSolve *solve){
	struct A4SqpEndpoint *saved = &run->saved;
	double maximum, sum, old_dual, old_comp, dual, comp;
	if(!saved->termination || !a4sqp_c_endpoint_violation(run,solve,&maximum,&sum))return 0;
	double f = solve->view.obj_value;
	if(saved->view.obj_value > f || saved->maximum > maximum
		|| (saved->view.obj_value == f && saved->maximum == maximum))return 0;
	/* Once feasible, roundoff in the sum should not veto better stationarity. */
	if(saved->maximum > run->p->opt.feas_tol && saved->sum > sum)return 0;
	if(!a4sqp_c_fit_endpoint(run,&saved->view,&old_dual,&old_comp)
		|| !a4sqp_c_fit_endpoint(run,&solve->view,&dual,&comp))return 0;
	return old_dual <= dual && old_comp <= comp
		&& (saved->maximum < maximum || old_dual < dual || old_comp < comp);
}

static int a4sqp_c_restart(struct A4SqpRun *run, struct A4SqpCSolve *solve){
	if(!run->initial || run->initial_n != run->p->n || !a4sqp_c_have_attempt_slots(run->p,1))return 0;
	a4sqp_c_save_endpoint(run,solve);
	a4sqp_c_solve_state_destroy(solve);
	memcpy(run->x,run->initial,(size_t)run->initial_n*sizeof(*run->x));
	memset(&run->p->stats,0,sizeof(run->p->stats));
	a4sqp_c_solve_state_init(solve,run->p,run->user,run->scale_start);
	return 1;
}

/* Compare only failures in the same coordinates. Do not trade feasibility
 * against stationarity or complementarity, or hide an error or a stop. */
static int a4sqp_c_dominated_retry(const struct A4SqpTermination *first,
		const struct A4SqpTermination *retry){
	if(!first->metrics_valid || !retry->metrics_valid
		|| (retry->status != A4SqpMaximumIterationsExceeded && retry->status != A4SqpErrorInStepComputation))return 0;
	return first->violation <= retry->violation && first->stationarity <= retry->stationarity
		&& first->complementarity <= retry->complementarity
		&& (first->violation < retry->violation || first->stationarity < retry->stationarity
			|| first->complementarity < retry->complementarity);
}

/* A discarded trial can be the last evaluation in the solve. Restore the
 * callback point just as an ordinary new major iteration would. */
static int a4sqp_c_restore_callback(struct A4SqpRun *run){
	struct A4SqpProblemInfo *p = run->p;
	double objective;
	if(p->eval_f(p->n,run->x,A4SQP_TRUE,&objective,run->user) && isfinite(objective))return 1;
	run->status = A4SqpInvalidNumberDetected;
	if(p->returned){
		p->returned->status = run->status;
		p->returned->reason = "objective_value";
		p->returned->metrics_valid = 0;
	}
	return 0;
}

static void a4sqp_c_restore_endpoint(struct A4SqpRun *run){
	struct A4SqpEndpoint *saved = &run->saved;
	struct A4SqpProblemInfo *p = run->p;
	double check;
	/* Re-establish the callback point before replacing any caller outputs. */
	if(!p->eval_f(p->n,saved->view.var_value,A4SQP_TRUE,&check,run->user)
		|| p->obj_scaling*check != saved->view.obj_value){
		a4sqp_c_restore_callback(run);
		return;
	}
	if(p->opt.verbosity > 0){
		fprintf(stderr,"A4SQP: returning the better point from attempt %d after attempt %d stopped (%s).\n",
			saved->termination->attempt,p->returned->attempt,p->returned->reason);
	}
	memcpy(run->x,saved->view.var_value,(size_t)p->n*sizeof(double));
	if(run->g)memcpy(run->g,saved->view.rel_residual,(size_t)p->m*sizeof(double));
	if(run->obj)*run->obj = saved->view.obj_value;
	if(run->mult_g)memcpy(run->mult_g,saved->mult,(size_t)p->m*sizeof(double));
	p->returned = saved->termination;
	p->stats = saved->stats;
	run->status = p->returned->status;
}

static int a4sqp_c_trial(struct A4SqpRun *run, double *point, const double *scale_start,
		const struct A4SqpCOptions *options, enum A4SqpAttemptMode mode, int *iterations){
	struct A4SqpProblemInfo *p = run->p;
	struct A4SqpCSolve trial;
	struct A4SqpCOptions saved = p->opt;
	struct A4SqpSolveStats incumbent = p->stats;
	struct A4SqpTermination *previous = p->returned;
	p->opt = *options;
	memset(&p->stats,0,sizeof(p->stats));
	a4sqp_c_solve_state_init(&trial,p,run->user,scale_start);
	enum A4SqpApplicationReturnStatus res = a4sqp_c_run_attempt(&trial,point,mode);
	if(iterations)*iterations = p->stats.iterations;
	int keep = res == A4SqpSolveSucceeded || res == A4SqpSolvedToAcceptableLevel || res == A4SqpUserRequestedStop;
	if(mode == A4SQP_FIXED_SCALE_BFGS && previous && p->returned){
		keep = !a4sqp_c_dominated_retry(previous,p->returned);
	}
	if(keep){
		memcpy(run->x,point,(size_t)p->n*sizeof(*point));
		run->status = res;
		a4sqp_c_store_result(&trial,run->g,run->obj,run->mult_g);
	}else{
		/* Keep the rejected trial in the chronological history. */
		p->stats = incumbent;
		p->returned = previous;
	}
	a4sqp_c_solve_state_destroy(&trial);
	p->opt = saved;
	return keep;
}

static int a4sqp_c_try_repaired_solve(struct A4SqpRun *run, struct A4SqpCSolve *solve, int spent){
	struct A4SqpProblemInfo *p = run->p;
	/* FIRST needs a spare slot for ordinary SQP if repair is rejected. */
	if(!run->initial || !a4sqp_c_have_attempt_slots(p,spent ? 1 : 2))return 0;
	int budget = p->opt.max_iter - spent - A4SQP_REPAIR_ITER;
	if(!solve->has_objective || p->n < 2 || p->n > A4SQP_REPAIR_VARS || !p->m || p->m > A4SQP_REPAIR_ROWS
		|| !p->nele_jac || p->nele_jac > A4SQP_REPAIR_ROWS*A4SQP_REPAIR_VARS || budget < 1)return 0;
	double point[A4SQP_REPAIR_VARS];
	memcpy(point,run->initial,(size_t)p->n*sizeof(*point));
	a4sqp_c_project_x_to_bounds(p,point);
	struct A4SqpRepair fit = {.p=p,.user=solve->user_data,.point=point,.scale_start=solve->scale_start};
	const char *reason = a4sqp_repair_start(&fit);
	int used = 0, iterations = 0;
	if(!reason){
		struct A4SqpCOptions options = p->opt;
		options.max_iter = budget < 50 ? budget : 50;
		strcpy(options.hessian,"BFGS_LAGRANGIAN");
		options.second_order_correction = 1;
		options.kkt_convergence = 1;
		used = a4sqp_c_trial(run,point,solve->scale_start,&options,A4SQP_ORDINARY_ATTEMPT,&iterations);
		if(used){
			reason = run->status == A4SqpUserRequestedStop ? "stopped by caller" : "converged";
		}else{
			reason = "SQP from the repaired point did not converge";
		}
	}
	if(!used && spent && fit.g_calls > 1){
		++fit.f_calls;
		if(!a4sqp_c_restore_callback(run)){
			a4sqp_c_store_result(solve,run->g,run->obj,run->mult_g);
			reason = "objective evaluation failed when restoring the original point";
			used = 1;
		}
	}
	const char *hint = "";
	if(!used){
		hint = spent ? " Set feasibility_start=OFF to skip this check on repeat solves."
			: " Ordinary SQP follows. Use feasibility_start=FALLBACK to defer this work or feasibility_start=OFF to skip it.";
	}
	snprintf(p->repair_message,sizeof(p->repair_message),
		"Feasibility start (%s) %s. Repair calls: objective %d, gradient %d, constraints %d, "
		"Jacobian structure %d, Jacobian values %d. SQP iterations from the repaired start: %d.%s",
		p->opt.feasibility_start,reason,fit.f_calls,fit.gradient_calls,fit.g_calls,fit.structure,
		fit.jac_calls,iterations,hint);
	return used;
}

const char *GetA4SqpFeasibilityStartMessage(A4SqpProblem p){
	return p && p->repair_message[0] ? p->repair_message : NULL;
}

static int a4sqp_c_should_repair_start(const struct A4SqpRun *run, const struct A4SqpCSolve *solve){
	const struct A4SqpProblemInfo *p = run->p;
	return a4sqp_c_streq(p->opt.feasibility_start,"FALLBACK") && p->opt.restoration && p->opt.kkt_convergence
		&& run->status == A4SqpErrorInStepComputation && solve->terminal_step == A4SQP_CORE_STEP_LINE_SEARCH_ERROR
		&& solve->view_valid && !solve->callback_error && !solve->accepted_step_count && p->stats.iterations == 1
		&& (!run->exact_restart_allowed || p->opt.hess_fallback_ratio > 0)
		&& p->stats.max_constraint_violation > fmax(p->opt.feas_tol,p->opt.acceptable_tol);
}

static void a4sqp_c_retry_scaling(struct A4SqpRun *run, struct A4SqpCSolve *solve){
	struct A4SqpProblemInfo *p = run->p;
	if(!a4sqp_c_should_retry_auto_scaling(solve,run->original_scaleopt,run->status))return;
	const char *retry_rows = solve->retry_without_row_scaling ? "NONE" : "ROW_2NORM";
	if(!a4sqp_c_restart(run,solve))return;
	strcpy(p->opt.hessian,run->original_hessian);
	int scaled_retry = a4sqp_c_streq(run->original_hessian,"BFGS_LAGRANGIAN")
		&& a4sqp_c_set_retry_nominals(solve,run->initial_n,run->initial);
	strcpy(p->opt.scaleopt,scaled_retry ? "ROW_2NORM_T5" : retry_rows);
	if(run->partial_recovery){
		solve->monitor_exact_progress = p->opt.kkt_convergence;
		solve->probe_calls_left = p->opt.constraint_probe_limit;
	}
	run->status = a4sqp_c_run_attempt(solve,run->x,A4SQP_SCALING_RETRY);
	if(run->partial_recovery && p->opt.verbosity > 0 && solve->probe_calls_left < p->opt.constraint_probe_limit){
		fprintf(stderr,"A4SQP: used %d extra constraint Jacobian calls on the exact-objective retry "
			"(constraint_probe_limit=0 disables probes).\n",p->opt.constraint_probe_limit-solve->probe_calls_left);
	}
}

/* For a final, fixed-scale BFGS retry the caller's output buffers can hold
 * the incumbent while we recycle the initial point as the trial vector.
 * Free the dense SQP state before starting another one. */
static void a4sqp_c_fixed_scale_retry(struct A4SqpRun *run){
	struct A4SqpProblemInfo *p = run->p;
	struct A4SqpCOptions options = p->opt;
	strcpy(options.hessian,"BFGS");
	double *point = run->initial;
	if(run->scale_start){
		/* START still reads the initial values throughout the retry. */
		point = A4SQP_NEW_ARRAY_OR_NULL(double,p->n);
		if(!point)return;
		memcpy(point,run->initial,(size_t)p->n*sizeof(*point));
	}
	if(!a4sqp_c_trial(run,point,run->scale_start,&options,A4SQP_FIXED_SCALE_BFGS,NULL)){
		a4sqp_c_restore_callback(run);
	}
	if(run->scale_start)A4SQP_FREE(point);
}

/* Return true to defer the final retry until the incumbent has been stored. */
static int a4sqp_c_retry_bfgs(struct A4SqpRun *run, struct A4SqpCSolve *solve){
	struct A4SqpProblemInfo *p = run->p;
	if(!a4sqp_c_should_restart_with_bfgs(p,run->status)
		&& !(solve->stalled_exact_attempt && run->status == A4SqpMaximumIterationsExceeded))return 0;
	if(!run->initial || !a4sqp_c_have_attempt_slots(p,1))return 0;
	/* Recomputed row norms or inferred nominals need not be comparable.
	 * Exact-objective recovery also has its own continuation policy. */
	if(solve->has_objective && p->opt.kkt_convergence
		&& a4sqp_c_streq(run->original_hessian,"EXACT_LAGRANGIAN")
		&& (!p->m || p->g_scale || a4sqp_c_streq(run->original_scaleopt,"NONE")))return 1;

	/* When restoration supplied the initial direction and objective
	 * curvature alone stalled, include constraint-gradient secants. */
	int use_constraint_secants = solve->restored_stationary_start
		&& a4sqp_c_streq(run->original_hessian,"EXACT_OBJ");
	if(!a4sqp_c_restart(run,solve))return 0;
	int lag_retry = p->m > 0 && !p->x_scale && !p->g_scale
		&& a4sqp_c_streq(run->original_scaleopt,"AUTO")
		&& (a4sqp_c_streq(run->original_hessian,"EXACT_LAGRANGIAN") || run->partial_recovery);
	strcpy(p->opt.hessian,(lag_retry || use_constraint_secants) ? "BFGS_LAGRANGIAN" : "BFGS");
	if(lag_retry && a4sqp_c_set_retry_nominals(solve,run->initial_n,run->initial)){
		strcpy(p->opt.scaleopt,"ROW_2NORM_T5");
	}
	run->status = a4sqp_c_run_attempt(solve,run->x,A4SQP_ORDINARY_ATTEMPT);
	/* Try thresholded rows with the original nominals only when this is
	 * a distinct Lagrangian BFGS model. */
	if(run->partial_recovery && a4sqp_c_should_retry_auto_scaling(solve,run->original_scaleopt,run->status)
		&& (!a4sqp_c_streq(p->opt.scaleopt,"ROW_2NORM_T5") || solve->scale_start != run->scale_start)
		&& a4sqp_c_restart(run,solve)){
		strcpy(p->opt.scaleopt,"ROW_2NORM_T5");
		run->status = a4sqp_c_run_attempt(solve,run->x,A4SQP_ORDINARY_ATTEMPT);
	}
	return 0;
}

enum A4SqpApplicationReturnStatus A4SqpSolve(
	A4SqpProblem problem,
	A4SqpNumber *x,
	A4SqpNumber *g,
	A4SqpNumber *obj_val,
	A4SqpNumber *mult_g,
	A4SqpNumber *mult_x_L,
	A4SqpNumber *mult_x_U,
	A4SqpUserDataPtr user_data
){
	struct A4SqpProblemInfo *p = (struct A4SqpProblemInfo *)problem;
	struct A4SqpCSolve solve;
	struct A4SqpRun run = {.p=p,.user=user_data,.x=x,.g=g,.obj=obj_val,.mult_g=mult_g};
	int continue_with_secants = 0, fixed_scale_retry = 0;
	int i;
	if(p){
		p->attempt_count = 0;
		p->returned = NULL;
		p->repair_message[0] = '\0';
	}
	if(p == NULL || (p->n > 0 && x == NULL)){
		return A4SqpInvalidProblemDefinition;
	}
	strcpy(run.original_hessian,p->opt.hessian);
	strcpy(run.original_scaleopt,p->opt.scaleopt);
	run.exact_restart_allowed = a4sqp_c_uses_exact_hessian(p);
	if(p->n > 0){
		run.initial_n = p->n;
		run.initial = A4SQP_NEW_ARRAY(A4SqpNumber,run.initial_n);
		if(run.initial == NULL){
			return A4SqpInsufficientMemory;
		}
		memcpy(run.initial,x,(size_t)run.initial_n * sizeof(*run.initial));
	}
	run.scale_start = a4sqp_c_streq(p->opt.variable_scale_priority,"START")
		&& !a4sqp_c_streq(run.original_scaleopt,"NONE") ? run.initial : NULL;
	memset(&p->stats,0,sizeof(p->stats));
	if(a4sqp_c_streq(run.original_scaleopt,"AUTO")){
		strcpy(p->opt.scaleopt,"ROW_2NORM_T5");
	}
	a4sqp_c_solve_state_init(&solve,p,user_data,run.scale_start);
	run.partial_recovery = p->m > 0 && solve.has_objective && !p->x_scale && !p->g_scale
		&& a4sqp_c_streq(run.original_hessian,"EXACT_OBJ") && a4sqp_c_streq(run.original_scaleopt,"AUTO")
		&& run.exact_restart_allowed && p->opt.hess_fallback_ratio > 0;
	solve.monitor_exact_progress = run.partial_recovery && p->opt.kkt_convergence;
	if(a4sqp_c_streq(p->opt.feasibility_start,"FIRST") &&
		a4sqp_c_try_repaired_solve(&run,&solve,0))goto finished;
	a4sqp_c_prepare_endpoint(&run,&solve);
	run.status = a4sqp_c_run_attempt(&solve,x,A4SQP_ORDINARY_ATTEMPT);
	if(a4sqp_c_should_repair_start(&run,&solve) && a4sqp_c_try_repaired_solve(&run,&solve,1))goto finished;
	a4sqp_c_retry_scaling(&run,&solve);
	if(run.exact_restart_allowed)fixed_scale_retry = a4sqp_c_retry_bfgs(&run,&solve);
	strcpy(p->opt.hessian,run.original_hessian);
	/* The ordinary attempts have finished. Continue from their endpoint only
	 * when constrained exact-objective SQP exhausted its iteration allowance. */
	continue_with_secants = run.status == A4SqpMaximumIterationsExceeded
		&& p->x_scale && p->g_scale && a4sqp_c_streq(run.original_scaleopt,"AUTO")
		&& a4sqp_c_streq(run.original_hessian,"EXACT_OBJ") && a4sqp_c_should_restart_with_bfgs(p,run.status);
	a4sqp_c_store_result(&solve,g,obj_val,mult_g);
	if(a4sqp_c_prefer_saved(&run,&solve))a4sqp_c_restore_endpoint(&run);
finished:
	a4sqp_view_destroy(&run.saved.view);
	A4SQP_FREE(run.saved.scales);
	a4sqp_c_solve_state_destroy(&solve);
	if(fixed_scale_retry){
		a4sqp_c_fixed_scale_retry(&run);
	}else if(continue_with_secants && run.initial && a4sqp_c_have_attempt_slots(p,1)){
		/* The initial point is no longer needed. Reuse its buffer and release
		 * the previous dense state before trying the continuation. */
		memcpy(run.initial,x,(size_t)p->n*sizeof(*x));
		struct A4SqpCOptions options = p->opt;
		strcpy(options.hessian,"BFGS_LAGRANGIAN");
		a4sqp_c_trial(&run,run.initial,NULL,&options,A4SQP_CURVATURE_CONTINUATION,NULL);
	}
	strcpy(p->opt.scaleopt,run.original_scaleopt);
	if(mult_x_L != NULL){
		for(i = 0; i < p->n; ++i){
			mult_x_L[i] = 0.0;
		}
	}
	if(mult_x_U != NULL){
		for(i = 0; i < p->n; ++i){
			mult_x_U[i] = 0.0;
		}
	}
	A4SQP_FREE(run.initial);
	return run.status;
}

A4SqpBool GetA4SqpSolveStatistics(A4SqpProblem problem, struct A4SqpSolveStats *stats){
	struct A4SqpProblemInfo *p = (struct A4SqpProblemInfo *)problem;
	if(p == NULL || stats == NULL){
		return A4SQP_FALSE;
	}
	*stats = p->stats;
	return A4SQP_TRUE;
}

/* Only the curvature callback uses this workspace. All original NLP
 * callbacks, including progress and cancellation, receive the adapter data. */
struct A4SqpFitWorkspace {
	struct A4SqpFit *fit;
	void *user;
	int base;
	double *jac;
};

static A4SqpBool a4sqp_fit_curvature(
	A4SqpIndex n, double *x, A4SqpBool new_x, double factor,
	A4SqpIndex m, double *lambda, A4SqpBool new_lambda, A4SqpIndex nnz,
	A4SqpIndex *row, A4SqpIndex *col, double *values, void *userdata
){
	struct A4SqpFitWorkspace *w = userdata;
	struct A4SqpFit *fit = w->fit;
	(void)new_x; (void)m; (void)lambda; (void)new_lambda;
	if(nnz < 0 || nnz != a4sqp_hessian_lower_triangle_nnz(n))return A4SQP_FALSE;
	if(!values){
		if(a4sqp_hessian_lower_triangle_structure(n,row,col))return A4SQP_FALSE;
		for(int k=0; k<nnz; ++k){
			row[k] += w->base;
			col[k] += w->base;
		}
		return A4SQP_TRUE;
	}
	if(factor == 0.0){
		for(int k=0; k<nnz; ++k)values[k] = 0.0;
		return A4SQP_TRUE;
	}
	if(fit->calls >= A4SQP_RECOVERY_LIMIT)return A4SQP_FALSE;
	++fit->calls;
	if(fit->jacobian(w->user,x,w->jac))return A4SQP_FALSE;
	for(int k=0; k<nnz; ++k){
		int i = row[k]-w->base, j = col[k]-w->base;
		double sum = 0.0;
		for(int r=0; r<fit->residuals; ++r){
			const double *jac = w->jac + (size_t)r*n;
			sum += fit->weights[r] * jac[i] * jac[j];
		}
		values[k] = factor * sum;
		if(!isfinite(values[k]))return A4SQP_FALSE;
	}
	return A4SQP_TRUE;
}

static int a4sqp_fit_supported(A4SqpProblem p){
	return p && p->eval_f && p->obj_scaling > 0 && p->m > 0 && p->m <= A4SQP_RECOVERY_MAX_DIM
		&& p->n > 0 && p->n <= A4SQP_RECOVERY_MAX_DIM
		&& a4sqp_c_streq(p->opt.variable_scale_priority,"AUTO")
		&& a4sqp_c_streq(p->opt.scaleopt,"AUTO");
}

int a4sqp_fit_eligible(A4SqpProblem p, const char *mode){
	return a4sqp_c_streq(mode,"AUTO") && a4sqp_fit_supported(p);
}

static int a4sqp_fit_within_bounds(int n, const double *v, const double *lo, const double *hi, double tol){
	for(int i = 0; i < n; ++i){
		if(!isfinite(v[i]) || v[i] < lo[i]-tol || v[i] > hi[i]+tol)return 0;
	}
	return 1;
}

static int a4sqp_fit_accept(A4SqpProblem p, void *user, double *x, double *f,
	enum A4SqpApplicationReturnStatus result, double incumbent
){
	double rows[A4SQP_RECOVERY_MAX_DIM];
	double tol = result == A4SqpSolvedToAcceptableLevel
		? fmax(p->opt.feas_tol,p->opt.acceptable_tol) : p->opt.feas_tol;
	if((result != A4SqpSolveSucceeded && result != A4SqpSolvedToAcceptableLevel)
		|| !isfinite(p->stats.kkt_error) || p->stats.kkt_error > tol
		|| !a4sqp_fit_within_bounds(p->n,x,p->x_l,p->x_u,tol)
		|| !p->eval_g(p->n,x,1,p->m,rows,user)
		|| !a4sqp_fit_within_bounds(p->m,rows,p->g_l,p->g_u,tol)
		|| !p->eval_f(p->n,x,1,f,user))return 0;
	*f *= p->obj_scaling;
	return isfinite(*f) && *f <= incumbent;
}

A4SqpProblem a4sqp_fit_retry(A4SqpProblem p, struct A4SqpFit *fit,
	void *user, const double *start, const double *inferred, double *x, double *objective,
	enum A4SqpApplicationReturnStatus *status
){
	if(!a4sqp_fit_supported(p) || !fit || !start || !x || !objective || !status
		|| (*status != A4SqpMaximumIterationsExceeded && *status != A4SqpErrorInStepComputation)
		|| !fit->weights || !fit->jacobian || fit->residuals <= 0
		|| fit->residuals > A4SQP_RECOVERY_MAX_RESIDUALS || (!p->x_scale && !inferred))return NULL;
	for(int i=0; i<fit->residuals; ++i){
		if(!isfinite(fit->weights[i]) || fit->weights[i] <= 0)return NULL;
	}
	A4SqpProblem retry = CreateA4SqpProblem(p->n,p->x_l,p->x_u,p->m,p->g_l,p->g_u,
		p->nele_jac,a4sqp_hessian_lower_triangle_nnz(p->n),p->index_style,
		p->eval_f,p->eval_g,p->eval_grad_f,p->eval_jac_g,&a4sqp_fit_curvature);
	if(!retry)return NULL;
	retry->opt = p->opt;
	retry->intermediate_cb = p->intermediate_cb;
	double scales[A4SQP_RECOVERY_MAX_DIM];
	memcpy(scales,p->x_scale ? p->x_scale : inferred,(size_t)p->n*sizeof(double));
	/* One Gauss-Newton attempt only. Nested feasibility repairs or BFGS
	 * restarts would each have their own major iteration allowance. */
	if(!SetA4SqpProblemScaling(retry,p->obj_scaling,scales,p->g_scale)
		|| !AddA4SqpStrOption(retry,"hessian","EXACT_OBJ")
		|| !AddA4SqpStrOption(retry,"feasibility_start","OFF")){
		FreeA4SqpProblem(retry);
		return NULL;
	}
	retry->opt.hess_fallback_ratio = 0;
	if(retry->opt.max_iter > A4SQP_RECOVERY_LIMIT)retry->opt.max_iter = A4SQP_RECOVERY_LIMIT;
	struct A4SqpFitWorkspace work = {fit,user,p->index_style,NULL};
	work.jac = A4SQP_NEW_ARRAY(double,(size_t)p->n*fit->residuals);
	if(!work.jac){
		FreeA4SqpProblem(retry);
		return NULL;
	}
	double point[A4SQP_RECOVERY_MAX_DIM], f = 0;
	memcpy(point,start,(size_t)p->n*sizeof(double));
	fit->calls = 0;
	retry->fit_workspace = &work;
	enum A4SqpApplicationReturnStatus result = A4SqpSolve(retry,point,NULL,NULL,NULL,NULL,NULL,user);
	retry->fit_workspace = NULL;
	retry->eval_h = p->eval_h;
	retry->nele_hess = p->nele_hess;
	retry->opt = p->opt;
	A4SQP_FREE(work.jac);
	if(!a4sqp_fit_accept(retry,user,point,&f,result,*objective)){
		if(result == A4SqpUserRequestedStop)*status = result;
		FreeA4SqpProblem(retry);
		return NULL;
	}
	memcpy(x,point,(size_t)p->n*sizeof(double));
	*objective = f;
	*status = result;
	return retry;
}
