/*
 * Offline CUTEst experiment. Link the ordinary double-precision driver with
 * -Wl,--wrap=cutest_cint_csetup_ and this file. The wrapper tries a bounded
 * feasibility phase from the published start before handing control to SQP.
 * Define A4SQP_EXPERIMENT_GATED to expose just the repair to a study driver.
 */
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cutest.h"
#include "solvers/a4sqp/a4sqp_lsq.h"

struct FeasibilityFit {
	int n, m, q;
	const double *lower, *upper;
	int *columns;
	double *point, *constraints, *jacobian;
	double max_violation;
	int residual_calls, jacobian_calls, jacobian_valid;
};

static int feasibility_residuals(void *data, const double *z, double *residuals){
	struct FeasibilityFit *fit = data;
	for(int j = 0; j < fit->q; ++j)fit->point[fit->columns[j]] = z[j];
	int status;
	CUTEST_ccf(&status,&fit->n,&fit->m,fit->point,fit->constraints);
	++fit->residual_calls;
	fit->jacobian_valid = 0;
	if(status)return 1;
	fit->max_violation = 0;
	for(int i = 0; i < fit->m; ++i){
		double c = fit->constraints[i];
		if(!isfinite(c))return 1;
		residuals[i] = c - fmin(fit->upper[i],fmax(fit->lower[i],c));
		fit->max_violation = fmax(fit->max_violation,fabs(residuals[i]));
	}
	return 0;
}

static int feasibility_row(void *data, int row, int capacity, int *cols, double *values, int *nnz){
	struct FeasibilityFit *fit = data;
	if(!fit->jacobian_valid){
		int status;
		const logical yes = TRUE_;
		CUTEST_ccfg(&status,&fit->n,&fit->m,fit->point,fit->constraints,
			&yes,&fit->n,&fit->m,fit->jacobian,&yes);
		++fit->jacobian_calls;
		if(status)return 1;
		fit->jacobian_valid = 1;
	}
	*nnz = 0;
	double c = fit->constraints[row];
	/* A satisfied inequality, including its boundary, contributes a zero row. */
	if(fit->lower[row] != fit->upper[row] && c >= fit->lower[row] && c <= fit->upper[row])return 0;
	for(int j = 0; j < fit->q; ++j){
		double a = fit->jacobian[(size_t)row*fit->n + fit->columns[j]];
		if(a == 0)continue;
		if(*nnz >= capacity)return 1;
		cols[*nnz] = j;
		values[(*nnz)++] = a;
	}
	return 0;
}

int a4sqp_experiment_feas_start(int n, int m, double *x, const double *xl,
		const double *xu, const double *cl, const double *cu){
	/* This prototype uses a dense constraint Jacobian and dense QR. */
	if(n <= 0 || n > 256 || m <= 0 || m > 4096)return 0;
	int accepted = 0;
	struct FeasibilityFit fit = {.n=n,.m=m,.lower=cl,.upper=cu};
	double z[n], lo[n], hi[n], gradient[n], trial[n], f0, f1;
	int columns[n], status;
	const logical yes = TRUE_, no = FALSE_;
	CUTEST_cofg(&status,&n,x,&f0,gradient,&yes);
	if(status || !isfinite(f0))return 0;
	for(int j = 0; j < n; ++j){
		if(!isfinite(gradient[j]))return 0;
		if(gradient[j] == 0 && xl[j] < xu[j]){
			columns[fit.q] = j;
			lo[fit.q] = xl[j];
			hi[fit.q] = xu[j];
			z[fit.q++] = x[j];
		}
	}
	if(!fit.q || fit.q == n)return 0;
	memcpy(trial,x,sizeof(trial));
	fit.columns = columns;
	fit.point = trial;
	fit.constraints = malloc((size_t)m*sizeof(double));
	double residuals[m];
	if(!fit.constraints)return 0;
	if(feasibility_residuals(&fit,z,residuals) || fit.max_violation <= 1e-5)goto cleanup;
	double initial_violation = fit.max_violation;
	fit.jacobian = malloc((size_t)m*n*sizeof(double));
	if(!fit.jacobian)goto cleanup;

	struct A4SqpLsqProblem problem = {.n_var=fit.q,.n_res=m,.x_lower=lo,.x_upper=hi,
		.userdata=&fit,.eval_residuals=feasibility_residuals,.eval_jacobian_row=feasibility_row};
	struct A4SqpLsqOptions options = {.mode=A4SQP_LSQ_MODE_LM,
		.linear_solver=A4SQP_LSQ_LINEAR_DENSE_QR,.damping_update=A4SQP_LSQ_DAMPING_NIELSEN,
		.max_iter=6,.max_backtrack=5,.grad_tol=1e-10,.step_tol=1e-12};
	struct A4SqpLsqStats stats = {0};
	enum A4SqpLsqStatus result = a4sqp_lsq_solve(&problem,&options,z,&stats);
	if((result == A4SQP_LSQ_SOLVED || result == A4SQP_LSQ_MAX_ITER)
			&& !feasibility_residuals(&fit,z,residuals) && fit.max_violation < 0.5*initial_violation){
		CUTEST_cofg(&status,&n,trial,&f1,gradient,&no);
		if(!status && isfinite(f1) && f1 <= f0+16*DBL_EPSILON*(1+fabs(f0))){
			memcpy(x,trial,sizeof(trial));
			accepted = 1;
		}
	}
	fprintf(stderr,"Feasibility start: accepted=%d free=%d iterations=%d constraint_values=%d "
		"constraint_jacobians=%d violation=%.9g -> %.9g\n",accepted,fit.q,stats.iterations,
		fit.residual_calls,fit.jacobian_calls,initial_violation,fit.max_violation);
cleanup:
	free(fit.jacobian);
	free(fit.constraints);
	return accepted;
}

#ifndef A4SQP_EXPERIMENT_GATED
extern void __real_cutest_cint_csetup_(integer *, const integer *, const integer *, const integer *,
	integer *, integer *, rp_ *, rp_ *, rp_ *, rp_ *, rp_ *, rp_ *, logical *, logical *,
	const integer *, const integer *, const integer *);

void __wrap_cutest_cint_csetup_(integer *status, const integer *unit, const integer *output,
	const integer *buffer, integer *n, integer *m, rp_ *x, rp_ *xl, rp_ *xu, rp_ *v,
	rp_ *cl, rp_ *cu, logical *eq, logical *linear, const integer *eo, const integer *lo,
	const integer *vo){
	__real_cutest_cint_csetup_(status,unit,output,buffer,n,m,x,xl,xu,v,cl,cu,eq,linear,eo,lo,vo);
	if(!*status)a4sqp_experiment_feas_start(*n,*m,x,xl,xu,cl,cu);
}
#endif
