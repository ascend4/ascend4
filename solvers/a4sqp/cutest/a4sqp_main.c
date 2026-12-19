/*
 * CUTEst driver for the IPOPT-like A4SQP C API.
 *
 * This file is intended to be built by CUTEst's package mechanism. It does not
 * participate in normal ASCEND builds.
 */

#include <errno.h>
#include <math.h>
#include <limits.h>
#include <stdint.h>
#include "solvers/a4sqp/cutest/a4sqp_cutest_discover.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GENCMA

#ifdef __cplusplus
extern "C" {
#endif

#include "cutest.h"
#include "cutest_routines.h"
#include "solvers/a4sqp/a4sqp_adapter.h"
#include "solvers/a4sqp/a4sqp_fit.h"
#include "solvers/a4sqp/a4sqp_hessian.h"
#include "solvers/a4sqp/a4sqp_scale.h"

void a4sqp_cutest_lsq_dim(int n, int *nres, int *max_row_nnz, int *status);
void a4sqp_cutest_lsq_weights(int nres, double *weights, int *status);
void a4sqp_cutest_lsq_residuals(int n, const double *x, int nres, double *residuals, int *status);
void a4sqp_cutest_lsq_jacobian_dense(
	int n,
	const double *x,
	int nres,
	int leading_dim,
	double *jacobian,
	int *status
);
void a4sqp_cutest_lsq_jacobian_row(
	int n,
	const double *x,
	int row,
	int capacity,
	int *columns,
	double *values,
	int *nnz,
	int *status
);

struct A4SqpCutestContext {
	integer n;
	integer m;
	integer nele_jac;
	integer nele_hess;
	logical constrained;
	logical noobj;
	rp_ *c_work;
	rp_ *g_work;
	rp_ *hess_work;
	rp_ *hess_x_work;
	rp_ *lambda_work;
	integer *hess_row;
	integer *hess_col;
	int lsq_nres;
	int recovery_jacobian_calls;
	int32 *lsq_affine_cols;
	int32 lsq_n_affine;
	rp_ *lower, *upper;
	struct A4SqpLsqSettings settings;
	double uniform_x_scale;
	double *lsq_x_scale;
	rp_ checked_objective;
	int discovery_mib;
	struct A4SqpDiscovery discovery;
	rp_ pre_reset_calls[4], pre_reset_times[4];
	int lsq_max_row_nnz;
	int lsq_probe_status;
	int lsq_status;
	struct A4SqpLsqResult lsq;
	double *lsq_jac_dense;
	double *lsq_jac_x;
	int lsq_jac_valid;
	int lsq_use_dense_jac_cache;
};

static void a4sqp_cutest_json_string(const char *s){
	const unsigned char *p = (const unsigned char *)(s != NULL ? s : "");
	putchar('"');
	while(*p != '\0'){
		if(*p == '"' || *p == '\\'){
			putchar('\\');
			putchar((int)*p);
		}else if(*p >= 32 && *p < 127){
			putchar((int)*p);
		}else{
			printf("\\u%04x",(unsigned int)*p);
		}
		++p;
	}
	putchar('"');
}

static void a4sqp_cutest_json_number(double value){
	if(isfinite(value)){
		printf("%.17g",value);
	}else{
		printf("null");
	}
}

/* Histories are chronological. A direct least-squares return has no SQP attempts. */
static void a4sqp_cutest_print_termination(A4SqpProblem p, int used_lsq,
		enum A4SqpApplicationReturnStatus status){
	struct A4SqpTermination t;
	const char *reason = NULL;
	int returned_attempt = 0;
	const char *repair = GetA4SqpFeasibilityStartMessage(p);
	if(repair)fprintf(stderr,"A4SQP-CUTEst info: %s\n",repair);
	if(GetA4SqpTermination(p,0,&t)){
		reason = t.reason;
		returned_attempt = t.attempt;
	}else if(used_lsq){
		reason = status == A4SqpMaximumIterationsExceeded ? "lsq_iteration_limit" : "lsq_convergence";
	}
	printf("\"termination_reason\":");
	if(reason) a4sqp_cutest_json_string(reason);
	else printf("null");
	printf(",\"returned_attempt\":%d,\"sqp_attempts\":[",returned_attempt);
	for(int i=1; GetA4SqpTermination(p,i,&t); ++i){
		if(i > 1) putchar(',');
		printf("{\"status\":%d,\"reason\":\"%s\",\"hessian\":\"%s\",\"row_scaling\":\"%s\",\"iterations\":%d",
			(int)t.status,t.reason,t.hessian,t.row_scaling,t.iterations);
		if(t.highs_model_status) printf(",\"highs_model_status\":%d",t.highs_model_status);
		if(t.qp_limit_option) printf(",\"qp_limit_option\":\"%s\"",t.qp_limit_option);
		if(t.step_evaluation_errors) printf(",\"step_evaluation_errors\":%d",t.step_evaluation_errors);
		if(t.metrics_valid){
			printf(",\"criterion\":\"%s\",\"feas_tol\":%.17g,\"opt_tol\":%.17g,\"step_tol\":%.17g,\"acceptable_tol\":%.17g",
				t.criterion,t.feasibility_tolerance,t.optimality_tolerance,t.step_tolerance,t.acceptable_tolerance);
			printf(",\"violation\":");
			a4sqp_cutest_json_number(t.violation);
			printf(",\"stationarity\":");
			a4sqp_cutest_json_number(t.stationarity);
			printf(",\"complementarity\":");
			a4sqp_cutest_json_number(t.complementarity);
			printf(",\"projected_gradient\":");
			a4sqp_cutest_json_number(t.projected_gradient);
			printf(",\"step_norm\":");
			a4sqp_cutest_json_number(t.step_norm);
		}
		putchar('}');
	}
	printf("],");
}

static double a4sqp_cutest_inf_norm(integer n, const rp_ *v){
	double result = 0.0;
	integer i;
	if(v == NULL){
		return NAN;
	}
	for(i = 0; i < n; ++i){
		double a = fabs((double)v[i]);
		if(a > result){
			result = a;
		}
	}
	return result;
}

static double a4sqp_cutest_bound_projected_grad_inf(
	integer n,
	const rp_ *x,
	const rp_ *x_l,
	const rp_ *x_u,
	const rp_ *grad
){
	double result = 0.0;
	integer i;
	const double active_tol = 1e-8;
	if(x == NULL || grad == NULL){
		return NAN;
	}
	for(i = 0; i < n; ++i){
		double g = (double)grad[i];
		if(!isfinite(g)){
			return INFINITY;
		}
		double lower = x_l != NULL ? (double)x_l[i] : -INFINITY;
		double upper = x_u != NULL ? (double)x_u[i] : INFINITY;
		int at_lower = isfinite(lower) && (double)x[i] <= lower + active_tol;
		int at_upper = isfinite(upper) && (double)x[i] >= upper - active_tol;
		if((at_lower && g > 0.0) || (at_upper && g < 0.0)){
			g = 0.0;
		}
		if(fabs(g) > result){
			result = fabs(g);
		}
	}
	return result;
}

static int a4sqp_cutest_final_objective_gradient(
	struct A4SqpCutestContext *ctx,
	const rp_ *x,
	rp_ *obj,
	rp_ *grad_out
){
	integer status = 0;
	logical grad = TRUE_;
	rp_ f = 0.0;
	if(ctx == NULL || x == NULL || obj == NULL || grad_out == NULL){
		return 1;
	}
	if(ctx->noobj){
		memset(grad_out,0,(size_t)ctx->n * sizeof(*grad_out));
		*obj = 0.0;
		return 0;
	}
	if(ctx->constrained){
		CUTEST_cofg(&status,&ctx->n,x,&f,grad_out,&grad);
	}else{
		CUTEST_uofg(&status,&ctx->n,x,&f,grad_out,&grad);
	}
	if(status != 0){
		return 1;
	}
	*obj = f;
	return 0;
}

static void a4sqp_cutest_print_x_if_requested(const char *env_name, integer n, const rp_ *x){
	integer i;
	const char *dump = getenv(env_name);
	if(dump == NULL || *dump == '\0' || strcmp(dump,"0") == 0){
		return;
	}
	printf(",\"final_x\":[");
	for(i = 0; i < n; ++i){
		if(i > 0){
			printf(",");
		}
		a4sqp_cutest_json_number((double)x[i]);
	}
	printf("]");
}

static double a4sqp_cutest_env_double(const char *name, double fallback){
	const char *value = getenv(name);
	char *end = NULL;
	double parsed;
	if(value == NULL || *value == '\0'){
		return fallback;
	}
	parsed = strtod(value,&end);
	if(end == value || !isfinite(parsed)){
		return fallback;
	}
	return parsed;
}

static int a4sqp_cutest_option_env_name(const char *keyword, char *buffer, size_t capacity){
	static const char prefix[] = "A4SQP_";
	size_t i;
	size_t pos = 0;
	if(keyword == NULL || buffer == NULL || capacity == 0){
		return 1;
	}
	for(i = 0; prefix[i] != '\0'; ++i){
		if(pos + 1 >= capacity){
			return 1;
		}
		buffer[pos++] = prefix[i];
	}
	for(i = 0; keyword[i] != '\0'; ++i){
		char ch = keyword[i];
		if(pos + 1 >= capacity){
			return 1;
		}
		if(ch >= 'a' && ch <= 'z'){
			ch = (char)(ch - 'a' + 'A');
		}
		buffer[pos++] = ch;
	}
	buffer[pos] = '\0';
	return 0;
}

static const char *a4sqp_cutest_env_for_option(const struct A4SqpOptionInfo *info, char *buffer, size_t capacity){
	const char *value;
	if(info == NULL || a4sqp_cutest_option_env_name(info->keyword,buffer,capacity)){
		return NULL;
	}
	value = getenv(buffer);
	if(value != NULL && *value != '\0'){
		return value;
	}
	/* Compatibility aliases used by older A4SQP CUTEst scripts. */
	if(strcmp(info->keyword,"feas_tol") == 0 || strcmp(info->keyword,"step_tol") == 0){
		value = getenv("A4SQP_TOL");
		if(value != NULL && *value != '\0'){
			return value;
		}
	}
	if(strcmp(info->keyword,"verbosity") == 0){
		value = getenv("A4SQP_PRINT_LEVEL");
		if(value != NULL && *value != '\0'){
			return value;
		}
	}
	return NULL;
}

static int a4sqp_cutest_parse_env_int(const char *value, int fallback){
	char *end = NULL;
	long parsed;
	if(value == NULL || *value == '\0'){
		return fallback;
	}
	parsed = strtol(value,&end,10);
	if(end == value){
		return fallback;
	}
	return (int)parsed;
}

static double a4sqp_cutest_parse_env_double(const char *value, double fallback){
	char *end = NULL;
	double parsed;
	if(value == NULL || *value == '\0'){
		return fallback;
	}
	parsed = strtod(value,&end);
	if(end == value || !isfinite(parsed)){
		return fallback;
	}
	return parsed;
}

static struct A4SqpOptionValue a4sqp_cutest_read_option(
	void *data, int index, const struct A4SqpOptionInfo *info
){
	(void)data;
	(void)index;
	char name[128];
	const char *env = a4sqp_cutest_env_for_option(info,name,sizeof(name));
	struct A4SqpOptionValue value = {0};
	switch(info->type){
	case A4SqpOptionInteger:
	case A4SqpOptionBool:
		value.number = a4sqp_cutest_parse_env_int(env,(int)info->default_number);
		break;
	case A4SqpOptionNumber:
		value.number = a4sqp_cutest_parse_env_double(env,info->default_number);
		break;
	case A4SqpOptionString:
		value.text = env ? env : info->default_string;
		/* Compatibility with older direct driver invocations. */
		if(!strcmp(info->keyword,"try_lsq") && !strcmp(value.text,"0"))value.text = "OFF";
		if(!strcmp(info->keyword,"lsq_fallback_start")
			&& (!strcmp(value.text,"1") || !strcmp(value.text,"improved")))value.text = "IMPROVED";
		break;
	}
	return value;
}

static int a4sqp_cutest_lsq_eval_objective_hessian(void *userdata, const real64 *x, real64 *hessian){
	struct A4SqpCutestContext *ctx = (struct A4SqpCutestContext *)userdata;
	integer status;
	if(ctx == NULL || ctx->constrained || x == NULL || hessian == NULL){
		return 1;
	}
	/* The dense CUTEst matrix is symmetric, so both layouts coincide. */
	CUTEST_udh(&status,&ctx->n,x,&ctx->n,hessian);
	return status;
}

static int a4sqp_cutest_lsq_eval_residuals(void *userdata, const real64 *x, real64 *residuals){
	struct A4SqpCutestContext *ctx = (struct A4SqpCutestContext *)userdata;
	int status = 0;
	if(ctx == NULL || x == NULL || residuals == NULL || ctx->lsq_nres <= 0){
		return 1;
	}
	ctx->lsq_jac_valid = 0;
	memcpy(ctx->hess_x_work,x,(size_t)ctx->n * sizeof(*x));
	a4sqp_cutest_lsq_residuals((int)ctx->n,(const double *)x,ctx->lsq_nres,(double *)residuals,&status);
	return status == 0 ? 0 : 1;
}

static int a4sqp_cutest_lsq_jac_cache_matches(const struct A4SqpCutestContext *ctx, const double *x){
	int i;
	if(ctx == NULL || x == NULL || !ctx->lsq_jac_valid || ctx->lsq_jac_x == NULL){
		return 0;
	}
	for(i = 0; i < ctx->n; ++i){
		if(ctx->lsq_jac_x[i] != x[i]){
			return 0;
		}
	}
	return 1;
}

static int a4sqp_cutest_lsq_ensure_jac_cache(struct A4SqpCutestContext *ctx){
	int status = 0;
	const double *x;
	if(
		ctx == NULL
		|| ctx->hess_x_work == NULL
		|| ctx->lsq_jac_dense == NULL
		|| ctx->lsq_jac_x == NULL
		|| ctx->lsq_nres <= 0
		|| ctx->n <= 0
	){
		return 1;
	}
	x = (const double *)ctx->hess_x_work;
	if(a4sqp_cutest_lsq_jac_cache_matches(ctx,x)){
		return 0;
	}
	a4sqp_cutest_lsq_jacobian_dense(
		(int)ctx->n,
		x,
		ctx->lsq_nres,
		(int)ctx->n,
		ctx->lsq_jac_dense,
		&status
	);
	if(status != 0){
		ctx->lsq_jac_valid = 0;
		return 1;
	}
	memcpy(ctx->lsq_jac_x,x,(size_t)ctx->n * sizeof(*ctx->lsq_jac_x));
	ctx->lsq_jac_valid = 1;
	return 0;
}

static int a4sqp_cutest_lsq_eval_jacobian_row(
	void *userdata,
	int32 row,
	int32 capacity,
	int32 *columns,
	real64 *values,
	int32 *nnz
){
	struct A4SqpCutestContext *ctx = (struct A4SqpCutestContext *)userdata;
	int status = 0;
	int nnz_local = 0;
	int col;
	double *jac_row;
	if(ctx == NULL || row < 0 || row >= ctx->lsq_nres || capacity < ctx->lsq_max_row_nnz
		|| columns == NULL || values == NULL || nnz == NULL
	){
		return 1;
	}
	if(!ctx->lsq_use_dense_jac_cache){
		a4sqp_cutest_lsq_jacobian_row(
			(int)ctx->n,
			(const double *)ctx->hess_x_work,
			(int)row,
			(int)capacity,
			(int *)columns,
			(double *)values,
			&nnz_local,
			&status
		);
		if(status != 0){
			return 1;
		}
		*nnz = (int32)nnz_local;
		return 0;
	}
	if(a4sqp_cutest_lsq_ensure_jac_cache(ctx)){
		return 1;
	}
	*nnz = 0;
	jac_row = ctx->lsq_jac_dense + (size_t)row * (size_t)ctx->n;
	for(col = 0; col < ctx->n; ++col){
		double value = jac_row[col];
		if(value != 0.0){
			if(*nnz >= capacity){
				return 1;
			}
			columns[*nnz] = (int32)col;
			values[*nnz] = (real64)value;
			++(*nnz);
		}
	}
	return 0;
}

/* CUTEst exposes variable names but no general joint-affinity certificate.
 * The caller declares a block known to be affine in the residuals. */
static int a4sqp_cutest_affine_columns(
	struct A4SqpCutestContext *ctx, const char *list, const rp_ *lower, const rp_ *upper
){
	integer status = 0;
	char (*names)[FSTRING_LEN + 1] = calloc(ctx->n,sizeof(*names));
	int32 *columns = calloc(ctx->n,sizeof(*columns));
	int32 count = 0;
	if(names == NULL || columns == NULL){
		goto fail;
	}
	CUTEST_varnames(&status,&ctx->n,&names[0][0]);
	if(status != 0){
		goto fail;
	}
	for(integer col = 0; col < ctx->n; ++col){
		int len = FSTRING_LEN;
		while(len > 0 && names[col][len - 1] == ' '){
			--len;
		}
		names[col][len] = '\0';
	}
	for(;;){
		size_t len = strcspn(list,",");
		integer col = 0;
		if(len == 0 || len > FSTRING_LEN){
			fprintf(stderr,"A4SQP-CUTEst: expected an affine variable name of 1 to %d characters\n",FSTRING_LEN);
			goto fail;
		}
		while(col < ctx->n && (names[col][len] != '\0' || memcmp(list,names[col],len) != 0)){
			++col;
		}
		if(col == ctx->n || a4sqp_lsq_bounded(lower,upper,col)){
			fprintf(stderr,"A4SQP-CUTEst: expected an unbounded variable, got '%.*s'\n",(int)len,list);
			goto fail;
		}
		for(int32 j = 0; j < count; ++j){
			if(columns[j] == col){
				fprintf(stderr,"A4SQP-CUTEst: repeated affine variable '%s'\n",names[col]);
				goto fail;
			}
		}
		columns[count++] = col;
		if(list[len] == '\0'){
			break;
		}
		list += len + 1;
	}
	if(count >= ctx->n || count > ctx->lsq_nres){
		fprintf(stderr,"A4SQP-CUTEst: projection needs an overdetermined or square affine block and a nonlinear variable\n");
		goto fail;
	}
	free(names);
	ctx->lsq_affine_cols = columns;
	ctx->lsq_n_affine = count;
	return 0;
fail:
	free(names);
	free(columns);
	return 1;
}

static int a4sqp_cutest_lsq_affine_model(
	void *userdata, const real64 *x, int32 n_linear, real64 *offset, real64 *matrix
){
	struct A4SqpCutestContext *ctx = userdata;
	int status = 0;
	memcpy(ctx->hess_x_work,x,(size_t)ctx->n * sizeof(*x));
	for(int32 j = 0; j < n_linear; ++j){
		ctx->hess_x_work[ctx->lsq_affine_cols[j]] = 0.0;
	}
	a4sqp_cutest_lsq_residuals(ctx->n,ctx->hess_x_work,ctx->lsq_nres,offset,&status);
	if(status || a4sqp_cutest_lsq_ensure_jac_cache(ctx)){
		return 1;
	}
	for(int row = 0; row < ctx->lsq_nres; ++row){
		for(int32 j = 0; j < n_linear; ++j){
			matrix[(size_t)row * n_linear + j] =
				ctx->lsq_jac_dense[(size_t)row * ctx->n + ctx->lsq_affine_cols[j]];
		}
	}
	return 0;
}

static void a4sqp_cutest_direct_hint(struct A4SqpCutestContext *ctx, int budget){
	integer status = 0;
	char (*names)[FSTRING_LEN+1] = calloc(ctx->n,sizeof(*names));
	if(!names)return;
	CUTEST_varnames(&status,&ctx->n,&names[0][0]);
	if(!status){
		fprintf(stderr,"A4SQP-CUTEst info: To bypass LM and discovery for this verified block, "
			"use --try-lsq CONTINUATION --lsq-max-iter %d --lsq-affine-vars ",budget);
		for(int i=0; i<ctx->lsq_n_affine; ++i){
			char *name = names[ctx->lsq_affine_cols[i]];
			int len = FSTRING_LEN;
			while(len && name[len-1]==' ')--len;
			fprintf(stderr,"%s%.*s",i ? "," : "",len,name);
		}
		fputc('\n',stderr);
	}
	free(names);
}

static double a4sqp_cutest_lsq_gradient(void *data, const double *x){
	struct A4SqpCutestContext *ctx = data;
	if(a4sqp_cutest_final_objective_gradient(ctx,x,&ctx->checked_objective,ctx->hess_x_work))
		return INFINITY;
	return a4sqp_lsq_gradient_inf(ctx->n,x,ctx->lower,ctx->upper,ctx->hess_x_work,ctx->lsq_x_scale);
}

static int a4sqp_cutest_discovery_mib(void){
	const char *setting = getenv("A4SQP_LSQ_DISCOVERY_MIB");
	if(!setting)return 512;
	char *end;
	errno = 0;
	long mib = strtol(setting,&end,10);
	return errno || end==setting || *end || mib<0 || mib>INT_MAX ? 0 : (int)mib;
}

static const integer funit = 42;
static const integer iout = 6;
static const integer io_buffer = 11;

/* USETUP rewinds the still-open decoded input. It writes the starting point
 * to scratch, so both the LM iterate and the published start remain available. */
static int a4sqp_cutest_reset_workspace(struct A4SqpCutestContext *ctx,
	rp_ *scratch, rp_ *lower, rp_ *upper){
	integer status, n = ctx->n, nnz = 0;
	CUTEST_ureport(&status,ctx->pre_reset_calls,ctx->pre_reset_times);
	if(!status)CUTEST_uterminate(&status);
	if(!status)CUTEST_usetup(&status,&funit,&iout,&io_buffer,&n,scratch,lower,upper);
	if(!status)CUTEST_udimsh(&status,&nnz);
	if(status || n!=ctx->n || nnz!=ctx->nele_hess){
		fprintf(stderr,"A4SQP-CUTEst: failed to restore the unconstrained workspace after "
			"element-Hessian discovery (status %d, n %d, Hessian entries %d).\n",status,n,nnz);
		return 1;
	}
	/* USETUP also rewrites the bounds from OUTSDIF.d. */
	a4sqp_lsq_bounds(&ctx->settings,n,lower,upper,lower,upper);
	ctx->lsq_jac_valid = 0;
	return 0;
}

static int a4sqp_cutest_lsq_discover(void *data, const real64 *start, int used, int remaining,
	struct A4SqpLsqProjection *projection
){
	struct A4SqpCutestContext *ctx = data;
	int mib = ctx->discovery_mib;
	fprintf(stderr,"A4SQP-CUTEst info: LM stopped after %d iterations. Checking for "
		"jointly affine residual variables (workspace budget %d MiB). Use --try-lsq LM to skip discovery.\n",
		used,mib);
	ctx->lsq_affine_cols = calloc(ctx->n,sizeof(*ctx->lsq_affine_cols));
	ctx->discovery.reason = "could not allocate affine columns";
	if(ctx->lsq_affine_cols)ctx->lsq_n_affine = a4sqp_cutest_discover(ctx->n,ctx->lsq_nres,
		start,mib,ctx->lsq_affine_cols,&ctx->discovery);
	/* UEH can leave element storage that UDH/USH cannot reuse. Restore
	 * the workspace even on a rejected block or a reported CUTEst error. */
	if(ctx->discovery.hessian_calls
		&& a4sqp_cutest_reset_workspace(ctx,ctx->hess_x_work,ctx->lower,ctx->upper))return -1;
	if(!ctx->lsq_n_affine){
		fprintf(stderr,"A4SQP-CUTEst info: Skipping continuation (%s",ctx->discovery.reason);
		if(ctx->discovery.estimated_bytes)
			fprintf(stderr,", estimated workspace %.1f MiB",ctx->discovery.estimated_bytes/1048576.0);
		fprintf(stderr,"). Keeping the ordinary LM handoff.\n");
		return 0;
	}
	projection->n_linear = ctx->lsq_n_affine;
	projection->linear_cols = ctx->lsq_affine_cols;
	projection->eval_affine_model = a4sqp_cutest_lsq_affine_model;
	fprintf(stderr,"A4SQP-CUTEst info: Validated %d jointly affine variables "
		"(estimated discovery workspace %.1f MiB). Trying continuation from the original "
		"start with %d iterations available.\n",ctx->lsq_n_affine,
		ctx->discovery.estimated_bytes/1048576.0,remaining);
	return 1;
}

enum { A4SQP_CUTEST_RESET_FAILED = 2 };

static double *a4sqp_cutest_fit_weights(int count){
	double *weights = calloc(count,sizeof(*weights));
	if(!weights)return NULL;
	int status = 0;
	a4sqp_cutest_lsq_weights(count,weights,&status);
	if(!status)return weights;
	free(weights);
	return NULL;
}

static int a4sqp_cutest_try_lsq(
	struct A4SqpCutestContext *ctx,
	rp_ *x,
	rp_ *x_l,
	rp_ *x_u,
	const char *classification,
	struct A4SqpSolveStats *stats,
	enum A4SqpApplicationReturnStatus *solve_status
){
	const struct A4SqpLsqSettings *settings = &ctx->settings;
	const char *affine_names = getenv("A4SQP_LSQ_AFFINE_VARS");
	struct A4SqpLsqProjection projection = {0};
	int probe_status = 0;
	if(ctx->constrained || ctx->noobj || !strcmp(settings->mode_name,"OFF"))return -1;
	if(a4sqp_lsq_requires_projection(settings->options.mode) && (!affine_names || !*affine_names)){
		fprintf(stderr,"A4SQP-CUTEst: Projected Newton modes require --lsq-affine-vars. Falling back to SQP.\n");
		return -1;
	}
	if(classification == NULL || classification[0] != 'S'){
		ctx->lsq_probe_status = -2;
		return -1;
	}
	if(a4sqp_lsq_requires_unbounded(settings) && a4sqp_lsq_first_bound(ctx->n,x_l,x_u) >= 0){
		fprintf(stderr,"A4SQP-CUTEst: %s requires an unbounded fit. Using SQP. "
			"Set --try-lsq AUTO for bounded LM.\n",settings->mode_name);
		return -1;
	}
	fprintf(stderr,"A4SQP-CUTEst: Checking objective groups for a least-squares formulation. "
		"Use --try-lsq OFF (A4SQP_TRY_LSQ=OFF) to skip this check and the LSQ pre-solve.\n");
	a4sqp_cutest_lsq_dim((int)ctx->n,&ctx->lsq_nres,&ctx->lsq_max_row_nnz,&probe_status);
	ctx->lsq_probe_status = probe_status;
	if(probe_status != 0 || ctx->lsq_nres <= 0){
		return -1;
	}
	if(affine_names != NULL && *affine_names != '\0'){
		if(a4sqp_cutest_affine_columns(ctx,affine_names,x_l,x_u)){
			return 1;
		}
		projection.n_linear = ctx->lsq_n_affine;
		projection.linear_cols = ctx->lsq_affine_cols;
		projection.eval_affine_model = a4sqp_cutest_lsq_affine_model;
	}
	ctx->lower = x_l;
	ctx->upper = x_u;
	ctx->discovery_mib = settings->automatic ? a4sqp_cutest_discovery_mib() : 0;
	ctx->lsq_use_dense_jac_cache = projection.n_linear > 0
		|| settings->options.linear_solver == A4SQP_LSQ_LINEAR_DENSE_QR;
	if(ctx->lsq_use_dense_jac_cache){
		if((size_t)ctx->n <= SIZE_MAX/sizeof(*ctx->lsq_jac_dense)){
			ctx->lsq_jac_dense = calloc(ctx->lsq_nres,(size_t)ctx->n*sizeof(*ctx->lsq_jac_dense));
		}
		ctx->lsq_jac_x = calloc(ctx->n,sizeof(*ctx->lsq_jac_x));
	}
	if(ctx->lsq_use_dense_jac_cache && (!ctx->lsq_jac_dense || !ctx->lsq_jac_x)){
		fprintf(stderr,"A4SQP-CUTEst info: LSQ workspace allocation failed. Continuing with SQP from the original start.\n");
		return -1;
	}
	/* The C problem is only created on handoff. Use the same supplied or
	 * start-derived nominal values while trying the fit. */
	double supplied = ctx->uniform_x_scale;
	if(supplied > 0 || settings->scale_from_start){
		double nominal = supplied > 0 ? a4sqp_c_safe_scale(supplied) : 1.0;
		ctx->lsq_x_scale = A4SQP_NEW_ARRAY(double,ctx->n);
		if(!ctx->lsq_x_scale)return -1;
		for(int i = 0; i < ctx->n; ++i)
			ctx->lsq_x_scale[i] = settings->scale_from_start ? a4sqp_start_nominal(x[i],nominal) : nominal;
	}
	double *weights = a4sqp_cutest_fit_weights(ctx->lsq_nres);
	if(!weights)return -1;

	struct A4SqpLsqProblem problem = {
		.n_var = ctx->n, .n_res = ctx->lsq_nres, .weights = weights,
		.x_scale = ctx->lsq_x_scale,
		.x_lower = x_l, .x_upper = x_u, .userdata = ctx,
		.eval_residuals = a4sqp_cutest_lsq_eval_residuals,
		.eval_jacobian_row = a4sqp_cutest_lsq_eval_jacobian_row,
		.eval_objective_hessian = a4sqp_cutest_lsq_eval_objective_hessian,
		.projection = projection.n_linear ? &projection : NULL
	};
	struct A4SqpLsqResult *result = &ctx->lsq;
	enum A4SqpLsqOutcome outcome = a4sqp_lsq_presolve(&problem,settings,x,
		ctx->discovery_mib ? a4sqp_cutest_lsq_discover : NULL,a4sqp_cutest_lsq_gradient,result);
	free(weights);
	if(outcome == A4SQP_LSQ_DISCOVERY_ERROR)return A4SQP_CUTEST_RESET_FAILED;

	ctx->lsq_status = (int)result->status;
	const struct A4SqpLsqStats lsq_stats = result->stats;
	if(result->continuation_attempted){
		if(result->continuation_status == A4SQP_LSQ_SOLVED){
			a4sqp_cutest_direct_hint(ctx,result->plan.budget);
		}else{
			fprintf(stderr,"A4SQP-CUTEst info: Continuation stopped with status %d after %d iterations.\n",
				(int)result->continuation_status,lsq_stats.iterations-result->lm_iterations);
		}
	}
	if(outcome == A4SQP_LSQ_HANDOFF){
		memcpy(ctx->hess_x_work,x,(size_t)ctx->n * sizeof(*x));
		fprintf(stderr,
			"A4SQP-CUTEst: least-squares attempt using %s/%s did not converge "
			"(status=%d, iter=%d, obj=%.17g, grad=%.17g, step=%.17g, lambda=%.17g). "
			"Falling back to SQP from the %s point.\n",
			settings->mode_name,settings->options.linear_solver == A4SQP_LSQ_LINEAR_NORMAL ? "NORMAL" : "DENSE_QR",
			ctx->lsq_status,lsq_stats.iterations,lsq_stats.objective,lsq_stats.grad_inf,
			lsq_stats.step_norm,lsq_stats.lambda,result->handoff_improved ? "improved" : "original");
		return -1;
	}
	memset(stats,0,sizeof(*stats));
	stats->iterations = lsq_stats.iterations;
	stats->projected_gradient_inf = lsq_stats.grad_inf;
	stats->kkt_error = lsq_stats.grad_inf;
	stats->dual_infeasibility_inf = lsq_stats.grad_inf;
	stats->final_step_norm = lsq_stats.step_norm;
	stats->regularization_size = lsq_stats.lambda;
	*solve_status = outcome == A4SQP_LSQ_LIMIT ? A4SqpMaximumIterationsExceeded
		: outcome == A4SQP_LSQ_ACCEPTABLE ? A4SqpSolvedToAcceptableLevel : A4SqpSolveSucceeded;
	return 0;
}

static A4SqpBool a4sqp_cutest_eval_f(
	A4SqpIndex n,
	A4SqpNumber *x,
	A4SqpBool new_x,
	A4SqpNumber *obj_value,
	A4SqpUserDataPtr user_data
){
	struct A4SqpCutestContext *ctx = (struct A4SqpCutestContext *)user_data;
	integer status = 0;
	logical grad = FALSE_;
	rp_ f = 0.0;
	(void)n;
	(void)new_x;
	if(ctx == NULL || obj_value == NULL){
		return A4SQP_FALSE;
	}
	if(ctx->noobj){
		*obj_value = 0.0;
		return A4SQP_TRUE;
	}
	if(ctx->constrained){
		CUTEST_cofg(&status,&ctx->n,(const rp_ *)x,&f,ctx->g_work,&grad);
	}else{
		CUTEST_uofg(&status,&ctx->n,(const rp_ *)x,&f,ctx->g_work,&grad);
	}
	if(status != 0){
		return A4SQP_FALSE;
	}
	*obj_value = f;
	return A4SQP_TRUE;
}

static A4SqpBool a4sqp_cutest_eval_grad_f(
	A4SqpIndex n,
	A4SqpNumber *x,
	A4SqpBool new_x,
	A4SqpNumber *grad_f,
	A4SqpUserDataPtr user_data
){
	struct A4SqpCutestContext *ctx = (struct A4SqpCutestContext *)user_data;
	integer status = 0;
	logical grad = TRUE_;
	rp_ f = 0.0;
	(void)n;
	(void)new_x;
	if(ctx == NULL || grad_f == NULL){
		return A4SQP_FALSE;
	}
	if(ctx->noobj){
		memset(grad_f,0,(size_t)ctx->n * sizeof(*grad_f));
		return A4SQP_TRUE;
	}
	if(ctx->constrained){
		CUTEST_cofg(&status,&ctx->n,(const rp_ *)x,&f,(rp_ *)grad_f,&grad);
	}else{
		CUTEST_uofg(&status,&ctx->n,(const rp_ *)x,&f,(rp_ *)grad_f,&grad);
	}
	return status == 0 ? A4SQP_TRUE : A4SQP_FALSE;
}

static A4SqpBool a4sqp_cutest_eval_g(
	A4SqpIndex n,
	A4SqpNumber *x,
	A4SqpBool new_x,
	A4SqpIndex m,
	A4SqpNumber *g,
	A4SqpUserDataPtr user_data
){
	struct A4SqpCutestContext *ctx = (struct A4SqpCutestContext *)user_data;
	integer status = 0;
	logical jtrans = FALSE_;
	logical grad = FALSE_;
	integer one = 1;
	rp_ scratch = 0.0;
	(void)n;
	(void)new_x;
	(void)m;
	if(ctx == NULL || g == NULL){
		return A4SQP_FALSE;
	}
	if(ctx->m <= 0){
		return A4SQP_TRUE;
	}
	CUTEST_ccfg(&status,&ctx->n,&ctx->m,(const rp_ *)x,(rp_ *)g,&jtrans,&one,&one,&scratch,&grad);
	return status == 0 ? A4SQP_TRUE : A4SQP_FALSE;
}

static A4SqpBool a4sqp_cutest_eval_jac_g(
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
	struct A4SqpCutestContext *ctx = (struct A4SqpCutestContext *)user_data;
	integer status = 0;
	logical grad = TRUE_;
	integer nnzj = 0;
	(void)n;
	(void)new_x;
	(void)m;
	if(ctx == NULL || ctx->m <= 0 || nele_jac < ctx->nele_jac){
		return A4SQP_FALSE;
	}
	if(values == NULL){
		rp_ *jac = NULL;
		MALLOC(jac,ctx->nele_jac > 0 ? ctx->nele_jac : 1,rp_);
		if(jac == NULL){
			return A4SQP_FALSE;
		}
		CUTEST_ccfsg(
			&status,
			&ctx->n,
			&ctx->m,
			(const rp_ *)x,
			ctx->c_work,
			&nnzj,
			&ctx->nele_jac,
			jac,
			(integer *)jCol,
			(integer *)iRow,
			&grad
		);
		FREE(jac);
	}else{
		CUTEST_ccfsg(
			&status,
			&ctx->n,
			&ctx->m,
			(const rp_ *)x,
			ctx->c_work,
			&nnzj,
			&ctx->nele_jac,
			(rp_ *)values,
			(integer *)jCol,
			(integer *)iRow,
			&grad
		);
	}
	if(status != 0 || nnzj != ctx->nele_jac){
		return A4SQP_FALSE;
	}
	return A4SQP_TRUE;
}

static A4SqpBool a4sqp_cutest_eval_h(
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
	struct A4SqpCutestContext *ctx = (struct A4SqpCutestContext *)user_data;
	integer status = 0;
	integer nnzh = 0;
	rp_ *x_use;
	(void)n;
	(void)new_x;
	(void)m;
	(void)new_lambda;
	if(ctx == NULL || nele_hess < ctx->nele_hess){
		return A4SQP_FALSE;
	}
	x_use = x != NULL ? (rp_ *)x : ctx->hess_x_work;
	if(!ctx->constrained){
		CUTEST_ush(
			&status,
			&ctx->n,
			x_use,
			&nnzh,
			&ctx->nele_hess,
			values == NULL ? ctx->hess_work : (rp_ *)values,
			ctx->hess_row,
			ctx->hess_col
		);
		if(status != 0){
			return A4SQP_FALSE;
		}
		if(values == NULL){
			for(integer k = 0; k < ctx->nele_hess; ++k){
				iRow[k] = (A4SqpIndex)ctx->hess_row[k];
				jCol[k] = (A4SqpIndex)ctx->hess_col[k];
			}
		}else if(obj_factor != 1.0){
			for(integer k = 0; k < ctx->nele_hess; ++k){
				values[k] *= obj_factor;
			}
		}
		return A4SQP_TRUE;
	}
	if(values == NULL){
		for(integer i = 0; i < ctx->m; ++i){
			ctx->lambda_work[i] = 0.0;
		}
		CUTEST_csh(
			&status,
			&ctx->n,
			&ctx->m,
			x_use,
			ctx->lambda_work,
			&nnzh,
			&ctx->nele_hess,
			ctx->hess_work,
			ctx->hess_row,
			ctx->hess_col
		);
		if(status != 0){
			return A4SQP_FALSE;
		}
		for(integer k = 0; k < ctx->nele_hess; ++k){
			iRow[k] = (A4SqpIndex)ctx->hess_row[k];
			jCol[k] = (A4SqpIndex)ctx->hess_col[k];
		}
		return A4SQP_TRUE;
	}
	if(obj_factor == 0.0){
		for(integer i = 0; i < ctx->m; ++i){
			ctx->lambda_work[i] = lambda != NULL ? (rp_)lambda[i] : 0.0;
		}
		CUTEST_cshc(
			&status,
			&ctx->n,
			&ctx->m,
			x_use,
			ctx->lambda_work,
			&nnzh,
			&ctx->nele_hess,
			(rp_ *)values,
			ctx->hess_row,
			ctx->hess_col
		);
	}else{
		for(integer i = 0; i < ctx->m; ++i){
			ctx->lambda_work[i] = lambda != NULL ? (rp_)(lambda[i] / obj_factor) : 0.0;
		}
		CUTEST_csh(
			&status,
			&ctx->n,
			&ctx->m,
			x_use,
			ctx->lambda_work,
			&nnzh,
			&ctx->nele_hess,
			(rp_ *)values,
			ctx->hess_row,
			ctx->hess_col
		);
		if(status == 0 && obj_factor != 1.0){
			for(integer k = 0; k < ctx->nele_hess; ++k){
				values[k] *= obj_factor;
			}
		}
	}
	return status == 0 ? A4SQP_TRUE : A4SQP_FALSE;
}

/* In a two-variable balance, estimate a zero-start variable's nominal from
 * the other term. Require two decades of separation from the unit nominal. */
static int a4sqp_cutest_balance_nominals(struct A4SqpCutestContext *ctx,
	const rp_ *start, const rp_ *lower, const rp_ *upper, const logical *equality, double *scale
){
	double grad[A4SQP_RECOVERY_MAX_DIM];
	int inferred = 0;
	for(int i = 0; i < ctx->n; ++i){
		scale[i] = fmax(1.0,fabs(start[i]));
	}
	for(integer row = 1; row <= ctx->m; ++row){
		if(!equality[row-1]) continue;
		logical want_grad = TRUE_;
		integer status = 0;
		double value;
		CUTEST_ccifg(&status,&ctx->n,&row,start,&value,grad,&want_grad);
		if(status) return 0;
		int pair[2], terms = 0;
		for(int i = 0; i < ctx->n && terms <= 2; ++i){
			if(grad[i] != 0.0){
				if(terms < 2) pair[terms] = i;
				++terms;
			}
		}
		if(terms != 2) continue;
		for(int k = 0; k < 2; ++k){
			int i = pair[k], j = pair[1-k];
			if(fabs(start[i]) > 1e-12) continue;
			double estimate = fabs(grad[j] / grad[i] * start[j]);
			if(!a4sqp_core_is_lower_inf(lower[i]) && !a4sqp_core_is_upper_inf(upper[i])){
				estimate = fmin(estimate,upper[i] - lower[i]);
			}
			if(isfinite(estimate) && estimate >= 100.0 && estimate > scale[i]){
				scale[i] = estimate;
				inferred = 1;
			}
		}
	}
	return inferred;
}

static int a4sqp_cutest_fit_jacobian(void *user, const double *x, double *values){
	struct A4SqpCutestContext *ctx = user;
	int status = 0;
	a4sqp_cutest_lsq_jacobian_dense(ctx->n,x,ctx->lsq_nres,ctx->n,values,&status);
	return status;
}

static A4SqpProblem a4sqp_cutest_recover_fit(struct A4SqpCutestContext *ctx, A4SqpProblem problem,
	const rp_ *start, const rp_ *xl, const rp_ *xu, const logical *equality, rp_ *x,
	rp_ *objective, enum A4SqpApplicationReturnStatus *status
){
	int count = 0, width = 0, err = 0;
	double scale[A4SQP_RECOVERY_MAX_DIM];
	a4sqp_cutest_lsq_dim(ctx->n,&count,&width,&err);
	if(err || count <= 0 || count > A4SQP_RECOVERY_MAX_RESIDUALS)return NULL;
	if(!a4sqp_cutest_balance_nominals(ctx,start,xl,xu,equality,scale))return NULL;
	ctx->lsq_nres = count;
	double *weights = a4sqp_cutest_fit_weights(count);
	if(!weights)return NULL;
	fprintf(stderr,"A4SQP-CUTEst: Trying constrained Gauss-Newton after SQP failure. "
		"Use --try-lsq OFF to skip the check and retry.\n");
	struct A4SqpFit fit = {count,weights,&a4sqp_cutest_fit_jacobian,0};
	A4SqpProblem retry = a4sqp_fit_retry(problem,&fit,ctx,start,scale,x,objective,status);
	free(weights);
	ctx->recovery_jacobian_calls = fit.calls;
	return retry;
}

int MAINENTRY(void){
	char *fname = "OUTSDIF.d";
	integer status = 0;
	integer ierr = 0;
	integer e_order = 1;
	integer l_order = 0;
	integer v_order = 0;
	integer nnzj_raw = 0;
	integer nonlin_obj = 0;
	integer nonlin_con = 0;
	integer neq = 0;
	integer nlinear = 0;
	rp_ *x = NULL;
	rp_ *x_l = NULL;
	rp_ *x_u = NULL;
	rp_ *lambda = NULL;
	rp_ *g_l = NULL;
	rp_ *g_u = NULL;
	logical *equatn = NULL;
	logical *linear = NULL;
	rp_ obj = 0.0;
	rp_ *g = NULL;
	rp_ calls[7] = {0.0,0.0,0.0,0.0,0.0,0.0,0.0};
	rp_ cpu[4] = {0.0,0.0,0.0,0.0};
	char *pname = NULL;
	char *classification = NULL;
	struct A4SqpCutestContext ctx;
	A4SqpProblem problem = NULL;
	struct A4SqpSolveStats stats;
	enum A4SqpApplicationReturnStatus solve_status;
	rp_ final_obj_check = 0.0;
	double final_objective_gradient_inf = NAN;
	double final_objective_projected_gradient_inf = NAN;
	int finite_lower = 0;
	int finite_upper = 0;
	int used_lsq = 0;
	int screen_fit = 0;
	rp_ start[A4SQP_RECOVERY_MAX_DIM];
	A4SqpProblem incumbent = NULL;
	enum A4SqpApplicationReturnStatus ordinary_status = A4SqpSolveSucceeded;
	int i;

	memset(&ctx,0,sizeof(ctx));
	const char *rejected = a4sqp_lsq_settings(a4sqp_cutest_read_option,NULL,&ctx.settings);
	if(rejected){
		char name[128];
		const char *value = a4sqp_cutest_option_env_name(rejected,name,sizeof(name)) ? NULL : getenv(name);
		fprintf(stderr,"A4SQP-CUTEst: invalid value '%s' for %s in this build.\n",value ? value : "",rejected);
		return 3;
	}
	/* A4SQP_X_SCALE stands in for ASCEND model nominals. NONE disables
	 * both supplied and start-derived nominals throughout the solve. */
	if(ctx.settings.scaling_enabled)
		ctx.uniform_x_scale = a4sqp_cutest_env_double("A4SQP_X_SCALE",0);
	ctx.lsq_probe_status = -1;
	ctx.lsq_status = -1;
	FORTRAN_open(&funit,fname,&ierr);
	if(ierr != 0){
		fprintf(stderr,"A4SQP-CUTEst: failed to open OUTSDIF.d\n");
		return 1;
	}
	CUTEST_cdimen(&status,&funit,&ctx.n,&ctx.m);
	if(status != 0){
		fprintf(stderr,"A4SQP-CUTEst: CUTEST_cdimen status=%d\n",(int)status);
		return (int)status;
	}
	ctx.constrained = ctx.m > 0 ? TRUE_ : FALSE_;
	CUTEST_cnoobj(&status,&funit,&ctx.noobj);
	if(status != 0){
		ctx.noobj = FALSE_;
	}
	MALLOC(classification,FCSTRING_LEN + 1,char);
	MALLOC(pname,FSTRING_LEN + 1,char);
	MALLOC(x,ctx.n,rp_);
	MALLOC(x_l,ctx.n,rp_);
	MALLOC(x_u,ctx.n,rp_);
	MALLOC(ctx.g_work,ctx.n,rp_);
	if(classification == NULL || pname == NULL || x == NULL || x_l == NULL || x_u == NULL || ctx.g_work == NULL){
		fprintf(stderr,"A4SQP-CUTEst: allocation failure\n");
		return 2;
	}
	CUTEST_classification(&status,&funit,classification);
	if(status != 0){
		strcpy(classification,"unknown");
	}else{
		classification[FCSTRING_LEN] = '\0';
	}
	if(ctx.constrained){
		MALLOC(lambda,ctx.m,rp_);
		MALLOC(g_l,ctx.m,rp_);
		MALLOC(g_u,ctx.m,rp_);
		MALLOC(g,ctx.m,rp_);
		MALLOC(ctx.c_work,ctx.m,rp_);
		MALLOC(ctx.lambda_work,ctx.m,rp_);
		MALLOC(equatn,ctx.m,logical);
		MALLOC(linear,ctx.m,logical);
		if(lambda == NULL || g_l == NULL || g_u == NULL || g == NULL || ctx.c_work == NULL
			|| ctx.lambda_work == NULL || equatn == NULL || linear == NULL
		){
			fprintf(stderr,"A4SQP-CUTEst: constrained allocation failure\n");
			return 2;
		}
		CUTEST_csetup(
			&status,
			&funit,
			&iout,
			&io_buffer,
			&ctx.n,
			&ctx.m,
			x,
			x_l,
			x_u,
			lambda,
			g_l,
			g_u,
			equatn,
			linear,
			&e_order,
			&l_order,
			&v_order
		);
		CUTEST_cdimsj(&status,&nnzj_raw);
		ctx.nele_jac = nnzj_raw - ctx.n;
		if(ctx.nele_jac < 0){
			ctx.nele_jac = 0;
		}
		CUTEST_cdimsh(&status,&ctx.nele_hess);
		CUTEST_cstats(&status,&nonlin_obj,&nonlin_con,&neq,&nlinear);
		MALLOC(ctx.hess_work,ctx.nele_hess > 0 ? ctx.nele_hess : 1,rp_);
		MALLOC(ctx.hess_row,ctx.nele_hess > 0 ? ctx.nele_hess : 1,integer);
		MALLOC(ctx.hess_col,ctx.nele_hess > 0 ? ctx.nele_hess : 1,integer);
		MALLOC(ctx.hess_x_work,ctx.n > 0 ? ctx.n : 1,rp_);
		if(ctx.hess_work == NULL || ctx.hess_row == NULL || ctx.hess_col == NULL || ctx.hess_x_work == NULL){
			fprintf(stderr,"A4SQP-CUTEst: Hessian allocation failure\n");
			return 2;
		}
		for(i = 0; i < ctx.n; ++i){
			ctx.hess_x_work[i] = 0.0;
		}
	}else{
		CUTEST_usetup(&status,&funit,&iout,&io_buffer,&ctx.n,x,x_l,x_u);
		ctx.nele_jac = 0;
		CUTEST_udimsh(&status,&ctx.nele_hess);
		MALLOC(ctx.hess_work,ctx.nele_hess > 0 ? ctx.nele_hess : 1,rp_);
		MALLOC(ctx.hess_row,ctx.nele_hess > 0 ? ctx.nele_hess : 1,integer);
		MALLOC(ctx.hess_col,ctx.nele_hess > 0 ? ctx.nele_hess : 1,integer);
		MALLOC(ctx.hess_x_work,ctx.n > 0 ? ctx.n : 1,rp_);
		if(ctx.hess_work == NULL || ctx.hess_row == NULL || ctx.hess_col == NULL || ctx.hess_x_work == NULL){
			fprintf(stderr,"A4SQP-CUTEst: unconstrained Hessian allocation failure\n");
			return 2;
		}
		for(i = 0; i < ctx.n; ++i){
			ctx.hess_x_work[i] = 0.0;
		}
	}
	if(status != 0){
		fprintf(stderr,"A4SQP-CUTEst: setup status=%d\n",(int)status);
		return (int)status;
	}
	CUTEST_pname(&status,&funit,pname);
	if(status != 0){
		strcpy(pname,"unknown");
	}
	pname[FSTRING_LEN] = '\0';
	a4sqp_lsq_bounds(&ctx.settings,ctx.n,x_l,x_u,x_l,x_u);
	for(i = 0; i < ctx.n; ++i){
		if(!a4sqp_core_is_lower_inf(x_l[i])){
			++finite_lower;
		}
		if(!a4sqp_core_is_upper_inf(x_u[i])){
			++finite_upper;
		}
	}
	{
		int lsq_attempt = a4sqp_cutest_try_lsq(&ctx,x,x_l,x_u,classification,&stats,&solve_status);
		/* Release the dense LSQ workspace before allocating any SQP storage. */
		FREE(ctx.lsq_affine_cols);
		FREE(ctx.lsq_jac_dense);
		FREE(ctx.lsq_jac_x);
		FREE(ctx.lsq_x_scale);
		if(lsq_attempt == 0){
			used_lsq = 1;
			goto report;
		}
		if(lsq_attempt == A4SQP_CUTEST_RESET_FAILED){
			/* No further CUTEst evaluations are safe. The saved LM endpoint and
			 * its objective are still valid if the caller wants to recover them. */
			printf("{\"solver\":\"A4SQP\",\"problem\":");
			a4sqp_cutest_json_string(pname);
			printf(",\"driver_error\":\"cutest_workspace_reset_failed\",\"status\":null,"
				"\"discovery_workspace_reset\":0,\"lsq_iterations\":%d,\"lsq_objective\":",
				ctx.lsq.stats.iterations);
			a4sqp_cutest_json_number(ctx.lsq.stats.objective);
			a4sqp_cutest_print_x_if_requested("A4SQP_DUMP_X",ctx.n,x);
			puts("}");
			return 3;
		}
		if(lsq_attempt > 0){
			fprintf(stderr,"A4SQP-CUTEst: least-squares setup failed\n");
			return 3;
		}
	}
	problem = CreateA4SqpProblem(
		(A4SqpIndex)ctx.n,
		(double *)x_l,
		(double *)x_u,
		(A4SqpIndex)ctx.m,
		(double *)g_l,
		(double *)g_u,
		(A4SqpIndex)ctx.nele_jac,
		(A4SqpIndex)ctx.nele_hess,
		1,
		ctx.noobj ? NULL : a4sqp_cutest_eval_f,
		ctx.constrained ? a4sqp_cutest_eval_g : NULL,
		ctx.noobj ? NULL : a4sqp_cutest_eval_grad_f,
		ctx.constrained ? a4sqp_cutest_eval_jac_g : NULL,
		ctx.noobj ? NULL : a4sqp_cutest_eval_h
	);
	if(problem == NULL){
		fprintf(stderr,"A4SQP-CUTEst: CreateA4SqpProblem failed\n");
		return 3;
	}
	if(ctx.uniform_x_scale > 0.0){
		double *x_scale = A4SQP_NEW_ARRAY(double,ctx.n);
		if(!x_scale){
			fprintf(stderr,"A4SQP-CUTEst: x scaling allocation failure\n");
			FreeA4SqpProblem(problem);
			return 3;
		}
		for(i = 0; i < ctx.n; ++i)x_scale[i] = ctx.uniform_x_scale;
		A4SqpBool ok = SetA4SqpProblemScaling(problem,1.0,x_scale,NULL);
		A4SQP_FREE(x_scale);
		if(!ok){
			fprintf(stderr,"A4SQP-CUTEst: SetA4SqpProblemScaling failed\n");
			FreeA4SqpProblem(problem);
			return 3;
		}
	}
	rejected = a4sqp_apply_options(problem,a4sqp_cutest_read_option,NULL,ctx.lsq.remaining);
	if(rejected){
		fprintf(stderr,"A4SQP-CUTEst: invalid A4SQP option '%s'\n",rejected);
		FreeA4SqpProblem(problem);
		return 3;
	}
	screen_fit = nlinear == ctx.m && ctx.uniform_x_scale <= 0
		&& a4sqp_fit_eligible(problem,ctx.settings.mode_name);
	if(screen_fit) memcpy(start,x,(size_t)ctx.n*sizeof(*x));
	solve_status = A4SqpSolve(
		problem,
		(double *)x,
		(double *)g,
		(double *)&obj,
		(double *)lambda,
		NULL,
		NULL,
		&ctx
	);
	GetA4SqpSolveStatistics(problem,&stats);
	ordinary_status = solve_status;
	screen_fit = screen_fit && (solve_status == A4SqpMaximumIterationsExceeded || solve_status == A4SqpErrorInStepComputation);
	if(screen_fit){
		A4SqpProblem retry = a4sqp_cutest_recover_fit(&ctx,problem,start,x_l,x_u,equatn,x,&obj,&solve_status);
		if(retry){
			incumbent = problem;
			problem = retry;
			GetA4SqpSolveStatistics(problem,&stats);
		}
	}
report:
	{
		/* A verified LSQ solution already has the full gradient in scratch.
		 * For every other endpoint request the original value and gradient once. */
		int checked = used_lsq && ctx.lsq.gradient_checked;
		if(checked)final_obj_check = ctx.checked_objective;
		if(used_lsq)obj = ctx.lsq.stats.objective;
		if(checked || !a4sqp_cutest_final_objective_gradient(&ctx,x,&final_obj_check,ctx.hess_x_work)){
			if(used_lsq)obj = final_obj_check;
			final_objective_gradient_inf = a4sqp_cutest_inf_norm(ctx.n,ctx.hess_x_work);
			final_objective_projected_gradient_inf =
				a4sqp_cutest_bound_projected_grad_inf(ctx.n,x,x_l,x_u,ctx.hess_x_work);
		}
	}
	if(ctx.constrained){
		CUTEST_creport(&status,calls,cpu);
		CUTEST_cterminate(&status);
	}else{
		CUTEST_ureport(&status,calls,cpu);
		for(int j=0; j<4; ++j){
			calls[j] += ctx.pre_reset_calls[j];
			cpu[j] += ctx.pre_reset_times[j];
		}
		CUTEST_uterminate(&status);
	}
	printf("{");
	printf("\"solver\":\"A4SQP\",");
	printf("\"problem\":");
	a4sqp_cutest_json_string(pname);
	printf(",");
	printf("\"classification\":");
	a4sqp_cutest_json_string(classification);
	printf(",");
	printf("\"n\":%d,\"m\":%d,\"equalities\":%d,\"linear_constraints\":%d,",
		(int)ctx.n,
		(int)ctx.m,
		(int)neq,
		(int)nlinear
	);
	printf("\"finite_var_lower\":%d,\"finite_var_upper\":%d,",finite_lower,finite_upper);
	printf("\"jac_nnz\":%d,\"hess_nnz\":%d,",(int)ctx.nele_jac,(int)ctx.nele_hess);
	if(incumbent){
		printf("\"ordinary_sqp\":{");
		a4sqp_cutest_print_termination(incumbent,0,ordinary_status);
		printf("\"followed_by_recovery\":true},");
	}
	printf("\"constrained_lsq_screened\":%d,\"constrained_lsq_jacobians\":%d,\"constrained_lsq_accepted\":%d,",screen_fit,ctx.recovery_jacobian_calls,incumbent != NULL);
	a4sqp_cutest_print_termination(problem,used_lsq,solve_status);
	printf("\"used_lsq\":%d,\"lsq_residuals\":%d,\"lsq_probe_status\":%d,",
		used_lsq,
		ctx.lsq_nres,
		ctx.lsq_probe_status
	);
	printf("\"lsq_affine_variables\":%d,\"lsq_affine_fallback\":%d,",ctx.lsq_n_affine,ctx.lsq.affine_fallback);
	if(ctx.discovery.reason){
		printf("\"lsq_discovery\":");
		a4sqp_cutest_json_string(ctx.discovery.reason);
		printf(",\"discovery_estimated_bytes\":%llu,\"discovery_workspace_reset\":%d,"
			"\"discovery_element_hessians\":%d,\"discovery_residuals\":%d,\"discovery_jacobians\":%d,"
			"\"auto_lm_iterations\":%d,\"auto_cont_iterations\":%d,",
			ctx.discovery.estimated_bytes,ctx.discovery.hessian_calls>0,ctx.discovery.hessian_calls,
			ctx.discovery.residual_calls,ctx.discovery.jacobian_calls,
			ctx.lsq.lm_iterations,ctx.lsq.stats.iterations-ctx.lsq.lm_iterations);
	}
	printf("\"lsq_status\":%d,\"lsq_handoff_improved\":%d,",ctx.lsq_status,ctx.lsq.handoff_improved);
	printf("\"lsq_iterations\":%d,\"lsq_objective\":",ctx.lsq.stats.iterations);
	a4sqp_cutest_json_number((double)ctx.lsq.stats.objective);
	printf(",\"lsq_grad_inf\":");
	a4sqp_cutest_json_number((double)ctx.lsq.stats.grad_inf);
	printf(",\"lsq_step_norm\":");
	a4sqp_cutest_json_number((double)ctx.lsq.stats.step_norm);
	printf(",\"lsq_lambda\":");
	a4sqp_cutest_json_number((double)ctx.lsq.stats.lambda);
	printf(",");
	printf("\"status\":%d,\"objective\":",(int)solve_status);
	a4sqp_cutest_json_number((double)obj);
	printf(",");
	printf("\"final_objective_check\":");
	a4sqp_cutest_json_number((double)final_obj_check);
	printf(",\"objective_gradient_inf\":");
	a4sqp_cutest_json_number(final_objective_gradient_inf);
	printf(",\"objective_projected_gradient_inf\":");
	a4sqp_cutest_json_number(final_objective_projected_gradient_inf);
	printf(",");
	printf("\"max_constraint_violation\":");
	a4sqp_cutest_json_number(stats.max_constraint_violation);
	printf(",");
	printf("\"projected_gradient_inf\":");
	a4sqp_cutest_json_number(stats.projected_gradient_inf);
	printf(",");
	printf("\"kkt_error\":");
	a4sqp_cutest_json_number(stats.kkt_error);
	printf(",");
	printf("\"dual_infeasibility_inf\":");
	a4sqp_cutest_json_number(stats.dual_infeasibility_inf);
	printf(",");
	printf("\"complementarity_inf\":");
	a4sqp_cutest_json_number(stats.complementarity_inf);
	printf(",");
	printf("\"kkt_lambda_sign\":%d,",(int)stats.kkt_lambda_sign);
	printf("\"bound_lower_active\":%d,\"bound_upper_active\":%d,\"bound_fixed_active\":%d,\"bound_worst_index\":%d,",
		(int)stats.bound_lower_active,
		(int)stats.bound_upper_active,
		(int)stats.bound_fixed_active,
		(int)stats.bound_worst_index
	);
	printf("\"bound_stationarity_inf\":");
	a4sqp_cutest_json_number(stats.bound_stationarity_inf);
	printf(",");
	printf("\"bound_worst_lagrangian_gradient\":");
	a4sqp_cutest_json_number(stats.bound_worst_lagrangian_gradient);
	printf(",");
	printf("\"iterations\":%d,\"qp_solves\":%d,\"qp_failures\":%d,\"line_search_failures\":%d,",
		stats.iterations,
		stats.qp_solves,
		stats.qp_failures,
		stats.line_search_failures
	);
	printf(
		"\"algorithm_mode\":%d,\"mode_switches\":%d,\"regular_iterations\":%d,\"restoration_iterations\":%d,\"restoration_entries\":%d,\"restoration_exits\":%d,\"restoration_handoffs\":%d,",
		(int)stats.algorithm_mode,
		(int)stats.mode_switches,
		(int)stats.regular_iterations,
		(int)stats.restoration_iterations,
		(int)stats.restoration_entries,
		(int)stats.restoration_exits,
		(int)stats.restoration_handoffs
	);
	printf("\"final_step_norm\":");
	a4sqp_cutest_json_number(stats.final_step_norm);
	printf(",\"final_trust_radius\":");
	a4sqp_cutest_json_number(stats.final_trust_radius);
	printf(",\"final_elastic_max\":");
	a4sqp_cutest_json_number(stats.final_elastic_max);
	printf(",\"regularization_size\":");
	a4sqp_cutest_json_number(stats.regularization_size);
	printf(
		",\"reduced_gradient_polish_mode\":%d,\"reduced_gradient_polish_attempts\":%d,\"reduced_gradient_polish_accepts\":%d,",
		(int)stats.reduced_gradient_polish_mode,
		(int)stats.reduced_gradient_polish_attempts,
		(int)stats.reduced_gradient_polish_accepts
	);
	printf("\"cutest_calls_obj\":%.17g,\"cutest_calls_objgrad\":%.17g,\"cutest_calls_con\":%.17g,\"cutest_calls_congrad\":%.17g,",
		(double)calls[0],
		(double)calls[1],
		(double)calls[4],
		(double)calls[5]
	);
	printf("\"cutest_setup_time\":%.17g,\"cutest_solve_time\":%.17g", (double)cpu[0], (double)cpu[1]);
	a4sqp_cutest_print_x_if_requested("A4SQP_DUMP_X",ctx.n,x);
	printf("}\n");
	if(incumbent) FreeA4SqpProblem(incumbent);
	if(problem != NULL){
		FreeA4SqpProblem(problem);
	}
	FREE(x);
	FREE(x_l);
	FREE(x_u);
	FREE(lambda);
	FREE(g_l);
	FREE(g_u);
	FREE(g);
	FREE(equatn);
	FREE(linear);
	FREE(ctx.c_work);
	FREE(ctx.g_work);
	FREE(ctx.hess_work);
	FREE(ctx.hess_x_work);
	FREE(ctx.lambda_work);
	FREE(ctx.hess_row);
	FREE(ctx.hess_col);
	FREE(pname);
	FREE(classification);
	return (int)solve_status;
}

#ifdef __cplusplus
}
#endif
