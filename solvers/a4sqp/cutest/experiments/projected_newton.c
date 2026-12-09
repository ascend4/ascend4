/*
 * CUTEst experiment for small, unbounded, separable least-squares problems.
 * Link the ordinary driver with --wrap=a4sqp_lsq_solve and liblapack.
 * The driver supplies the jointly affine block and checks the original KKT.
 * A4SQP_VP_EXPERIMENT selects none, weights or all. A4SQP_VP_SCHEDULE
 * selects the fine or coarse continuation schedule independently of the
 * penalty. A4SQP_VP_SCHUR=svd uses the augmented residual Jacobian for
 * the area curvature solve. Set A4SQP_VP_TRACE to record points on stderr.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cutest.h"
#include "solvers/a4sqp/a4sqp_lsq.h"

extern void dgelsy_(const int *,const int *,const int *,double *,const int *,double *,const int *,int *,
	const double *,int *,double *,const int *,int *);
extern void dsyev_(const char *,const char *,const int *,double *,const int *,double *,double *,const int *,int *);
extern void dgesvd_(const char *,const char *,const int *,const int *,double *,const int *,double *,
	double *,const int *,double *,const int *,double *,const int *,int *);
extern void a4sqp_cutest_lsq_jacobian_dense(int,const double *,int,int,double *,int *);
extern enum A4SqpLsqStatus __real_a4sqp_lsq_solve(const struct A4SqpLsqProblem *,
	const struct A4SqpLsqOptions *,double *,struct A4SqpLsqStats *);

struct ProjectedFit {
	const struct A4SqpLsqProblem *problem;
	const int n, m, n_linear, n_free;
	const int *free_cols;
	const double *units, *penalty;
	double tolerance;
	double *offset, *basis, *augmented, *rhs, *jacobian, *work;
	int lwork;
	int trace;
	int use_area_svd;
};

/* LAPACK arrays are column-major. DGELSY uses pivoted QR and supports
 * dependent columns, including at the unregularized final stage. */
static int least_squares(int rows, int cols, int nrhs, double *matrix, double *rhs,
	double cutoff, struct ProjectedFit *p){
	int pivot[cols], rank, info;
	memset(pivot,0,sizeof(pivot));
	dgelsy_(&rows,&cols,&nrhs,matrix,&rows,rhs,&rows,pivot,&cutoff,&rank,p->work,&p->lwork,&info);
	return info;
}

static double inf_norm(int n, const double *v){
	double norm = 0;
	for(int i = 0; i < n; ++i){
		if(!isfinite(v[i]))return INFINITY;
		norm = fmax(norm,fabs(v[i]));
	}
	return norm;
}

/* CUTEst takes its input dimensions by address. Pass a local copy so the
 * dimensions used for C workspaces never cross the Fortran interface. */
static int objective_at(int n, const double *x, double *objective){
	int status;
	CUTEST_ufn(&status,&n,x,objective);
	return status;
}

static int gradient_at(int n, const double *x, double *gradient){
	int status;
	CUTEST_ugr(&status,&n,x,gradient);
	return status;
}

static double residual_weight(const struct ProjectedFit *p, int row){
	return p->problem->weights ? p->problem->weights[row] : 1.;
}

/* For an affine residual block, Haa = M' M with M = [sqrt(W) Ja; sqrt(2 mu) I].
 * Use the right singular vectors of M to solve Haa X = cross. Apply the
 * rank cutoff to M, before the condition number is squared. */
static int solve_area_hessian(struct ProjectedFit *p, int q, int k, double mu, double *cross){
	const int rows = p->m+k, one = 1;
	const int svd_cols = k;
	int status;
	const int *linear = p->problem->projection->linear_cols;
	double vt[k*k], singular[k], coefficients[k], unused;
	for(int j = 0; j < k; ++j){
		for(int i = 0; i < p->m; ++i){
			p->augmented[j*rows+i] = sqrt(residual_weight(p,i))*p->jacobian[i*p->n+linear[j]];
		}
		for(int i = 0; i < k; ++i)p->augmented[j*rows+p->m+i] = i == j ? sqrt(2*mu) : 0.;
	}
	dgesvd_("N","A",&rows,&svd_cols,p->augmented,&rows,singular,&unused,&one,vt,&svd_cols,p->work,&p->lwork,&status);
	if(status)return status;
	for(int j = 0; j < q; ++j){
		double *rhs = cross+j*k;
		for(int l = 0; l < k; ++l){
			double inner = 0.;
			for(int i = 0; i < k; ++i)inner += vt[i*k+l]*rhs[i];
			coefficients[l] = singular[l] > singular[0]*1e-13 ? (inner/singular[l])/singular[l] : 0.;
		}
		for(int i = 0; i < k; ++i){
			rhs[i] = 0.;
			for(int l = 0; l < k; ++l)rhs[i] += vt[i*k+l]*coefficients[l];
		}
	}
	return 0;
}

/* Fit the linear variables at one trial value of the nonlinear coordinates.
 * The sinh map is invertible for both signs and uses the published start to
 * set units. All penalty terms are in the original variables. */
static int fit_point(struct ProjectedFit *p, int q, const double *v, double mu, double *x,
	double *objective, double *merit){
	const struct A4SqpLsqProjection *block = p->problem->projection;
	int k = p->n_linear, rows = p->m + k;
	for(int i = 0; i < q; ++i){
		x[p->free_cols[i]] = p->units[i]*sinh(v[i]);
		if(!isfinite(x[p->free_cols[i]]))return 1;
	}
	for(int j = 0; j < k; ++j)x[block->linear_cols[j]] = 0;
	if(block->eval_affine_model(p->problem->userdata,x,k,p->offset,p->basis))return 1;
	memset(p->augmented,0,sizeof(double)*(size_t)rows*k);
	for(int row = 0; row < p->m; ++row){
		double weight = sqrt(.5*residual_weight(p,row));
		p->rhs[row] = -weight*p->offset[row];
		for(int j = 0; j < k; ++j){
			p->augmented[j*rows+row] = weight*p->basis[row*k+j];
		}
	}
	for(int j = 0; j < k; ++j){
		p->augmented[j*rows+p->m+j] = sqrt(mu);
		p->rhs[p->m+j] = 0;
	}
	if(least_squares(rows,k,1,p->augmented,p->rhs,1e-13,p))return 1;
	for(int j = 0; j < k; ++j)x[block->linear_cols[j]] = p->rhs[j];
	if(objective_at(p->n,x,objective))return 1;
	*merit = *objective;
	for(int i = 0; i < p->n; ++i)*merit += mu*p->penalty[i]*x[i]*x[i];
	return !isfinite(*merit);
}

/* Eliminate the weight block from the exact penalized Hessian, then apply
 * the coordinate change and Jacobian column scaling. */
enum ReducedModelStatus { MODEL_ERROR, MODEL_CONVERGED, MODEL_READY };

static enum ReducedModelStatus reduced_model(struct ProjectedFit *p, int q, const double *v, const double *x, double mu,
	double *gradient, double *scale, double *eig, double *vectors,
	double *original_norm, double *free_norm, int trace_trial, double objective){
	const int n = p->n, k = p->n_linear;
	int status;
	const int *linear = p->problem->projection->linear_cols;
	double g[n], h[n*n], weight_hessian[k*k], cross[q*k], solved[q*k], chain[q];
	if(gradient_at(n,x,g))return MODEL_ERROR;
	*original_norm = inf_norm(n,g);
	if(p->trace && trace_trial >= 0){
		fprintf(stderr,"VP_POINT %d %.17g %.17g",trace_trial,mu,objective);
		for(int i = 0; i < n; ++i)fprintf(stderr," %.17g",x[i]);
		for(int i = 0; i < n; ++i)fprintf(stderr," %.17g",g[i]);
		fputc('\n',stderr);
		fflush(stderr);
	}
	if(!isfinite(*original_norm))return MODEL_ERROR;
	if(*original_norm <= p->tolerance)return MODEL_CONVERGED;
	if(p->problem->eval_objective_hessian(p->problem->userdata,x,h))return MODEL_ERROR;
	a4sqp_cutest_lsq_jacobian_dense(n,x,p->m,n,p->jacobian,&status);
	if(status)return MODEL_ERROR;
	for(int i = 0; i < n; ++i){
		h[i*n+i] += 2*mu*p->penalty[i];
		g[i] += 2*mu*p->penalty[i]*x[i];
	}
	*free_norm = 0;
	for(int j = 0; j < q; ++j){
		int col = p->free_cols[j];
		double norm2 = 0;
		chain[j] = p->units[j]*cosh(v[j]);
		for(int row = 0; row < p->m; ++row){
			double value = p->jacobian[row*n+col];
			norm2 += residual_weight(p,row)*value*value;
		}
		scale[j] = fmax(1e-5,sqrt(norm2)*chain[j]);
		gradient[j] = g[col]*chain[j]/scale[j];
		*free_norm = fmax(*free_norm,fabs(g[col]));
		for(int i = 0; i < k; ++i)cross[j*k+i] = h[col*n+linear[i]];
	}
	memcpy(solved,cross,sizeof(cross));
	if(p->use_area_svd){
		if(solve_area_hessian(p,q,k,mu,solved))return MODEL_ERROR;
	}else{
		for(int j = 0; j < k; ++j){
			for(int i = 0; i < k; ++i)weight_hessian[j*k+i] = h[linear[j]*n+linear[i]];
		}
		if(least_squares(k,k,q,weight_hessian,solved,1e-14,p))return MODEL_ERROR;
	}
	for(int j = 0; j < q; ++j){
		for(int i = 0; i <= j; ++i){
			double value = h[p->free_cols[j]*n+p->free_cols[i]];
			for(int a = 0; a < k; ++a)value -= cross[i*k+a]*solved[j*k+a];
			value *= chain[i]*chain[j];
			if(i == j)value += g[p->free_cols[j]]*x[p->free_cols[j]];
			vectors[j*q+i] = value/(scale[i]*scale[j]);
		}
	}
	dsyev_("V","U",&q,vectors,&q,eig,p->work,&p->lwork,&status);
	return status ? MODEL_ERROR : MODEL_READY;
}

static double shifted_step(int n, const double *eig, const double *g, double shift, double *step){
	double norm2 = 0;
	for(int j = 0; j < n; ++j){
		step[j] = -g[j]/fmax(1e-17,eig[j]+shift);
		norm2 += step[j]*step[j];
	}
	return sqrt(norm2);
}

static double trial_step(int q, const double *eig, const double *vectors, const double *g,
	const double *scale, double radius, const double *v, double *trial,
	double *step_norm, double *shrink){
	double rotated[q], step[q], norm2 = 0, predicted = 0;
	for(int j = 0; j < q; ++j){
		rotated[j] = 0;
		for(int i = 0; i < q; ++i)rotated[j] += vectors[j*q+i]*g[i];
		norm2 += rotated[j]*rotated[j];
	}
	if(eig[0] <= 0 || shifted_step(q,eig,rotated,0,step) > radius){
		double low = fmax(-eig[0],0.), high = low+fmax(sqrt(norm2)/radius,1e-13);
		for(int i = 0; i < 45; ++i){
			double mid = .5*(low+high);
			if(shifted_step(q,eig,rotated,mid,step) > radius)low = mid;
			else high = mid;
		}
		shifted_step(q,eig,rotated,high,step);
	}
	double limiter = 1;
	for(int j = 0; j < q; ++j){
		double dv = 0;
		for(int i = 0; i < q; ++i)dv += vectors[i*q+j]*step[i];
		trial[j] = dv/scale[j];
		limiter = fmax(limiter,fabs(trial[j]));
	}
	norm2 = 0;
	for(int j = 0; j < q; ++j){
		double d = step[j]/limiter;
		trial[j] = v[j]+trial[j]/limiter;
		predicted -= d*(rotated[j]+.5*eig[j]*d);
		norm2 += d*d;
	}
	*step_norm = sqrt(norm2);
	*shrink = limiter;
	return predicted;
}

static int gradient_improves(struct ProjectedFit *p, int q, const double *v, const double *x,
	double mu, const double *scale, const double *old){
	double grad[p->n], norm2 = 0, old_norm2 = 0;
	if(gradient_at(p->n,x,grad))return 0;
	for(int j = 0; j < q; ++j){
		int col = p->free_cols[j];
		double value = (grad[col]+2*mu*p->penalty[col]*x[col])*p->units[j]*cosh(v[j])/scale[j];
		norm2 += value*value;
		old_norm2 += old[j]*old[j];
	}
	return norm2 < old_norm2;
}

static enum A4SqpLsqStatus continuation(struct ProjectedFit *p, int fine_schedule, int unpenalized, int limit,
	double *x, struct A4SqpLsqStats *stats){
	const double all_schedule[] = {1,.01,1e-4,1e-6,1e-8,1e-10,0};
	const double weight_schedule[] = {1,.01,1e-4,1e-6,1e-7,1e-8,1e-9,1e-10,0};
	const double *schedule = fine_schedule ? weight_schedule : all_schedule;
	int stages = fine_schedule ? 9 : 7, stage_limit = fine_schedule ? 25 : 50;
	const int n = p->n, q = p->n_free;
	double v[q], next[q], trial[n], g[q], scale[q], eig[q], vectors[q*q], best[n], best_f;
	memcpy(best,x,sizeof(best));
	if(objective_at(n,x,&best_f))return A4SQP_LSQ_EVAL_ERROR;
	for(int j = 0; j < q; ++j)v[j] = asinh(x[p->free_cols[j]]/p->units[j]);
	for(int stage = 0; stage < stages; ++stage){
		double mu = unpenalized ? 0 : schedule[stage], radius = 3, f, merit;
		int last_accepted = -1;
		if(fit_point(p,q,v,mu,x,&f,&merit))break;
		for(int local = 0; local <= stage_limit; ++local){
			double free_norm = INFINITY, norm, shrink;
			if(f < best_f){
				best_f = f;
				memcpy(best,x,sizeof(best));
			}
			int trace_trial = last_accepted == stats->accepted_steps ? -1 : stats->iterations;
			last_accepted = stats->accepted_steps;
			enum ReducedModelStatus model = reduced_model(p,q,v,x,mu,g,scale,eig,vectors,
				&stats->grad_inf,&free_norm,trace_trial,f);
			if(model == MODEL_ERROR)goto fallback;
			if(model == MODEL_CONVERGED){
				stats->objective = f;
				return A4SQP_LSQ_SOLVED;
			}
			if(stats->iterations >= limit)goto fallback;
			if(local == stage_limit || (free_norm < fmax(3e-7,.005*mu) && eig[0] > -1e-7))break;
			++stats->iterations;
			double predicted = trial_step(q,eig,vectors,g,scale,radius,v,next,&norm,&shrink);
			if(!(predicted > 0))break;
			double ratio = -INFINITY;
			double trial_f, trial_merit;
			if(!fit_point(p,q,next,mu,trial,&trial_f,&trial_merit)){
				ratio = (merit-trial_merit)/predicted;
				double rounding = 1e-13*fmax(merit,1.);
				if(predicted < rounding && fabs(merit-trial_merit) < rounding
					&& gradient_improves(p,q,next,trial,mu,scale,g))ratio = 1;
				if(ratio > .05){
					memcpy(v,next,sizeof(v));
					memcpy(x,trial,sizeof(trial));
					f = trial_f;
					merit = trial_merit;
					++stats->accepted_steps;
				}
			}
			if(ratio < .25)radius = fmax(.25*norm,1e-12);
			if(ratio > .75 && shrink*norm > .8*radius)radius = fmin(1e5,2*radius);
		}
	}
fallback:
	memcpy(x,best,sizeof(best));
	stats->objective = best_f;
	double gradient[n];
	stats->grad_inf = gradient_at(n,x,gradient) ? INFINITY : inf_norm(n,gradient);
	return stats->iterations >= limit ? A4SQP_LSQ_MAX_ITER : A4SQP_LSQ_LINEAR_ERROR;
}

enum A4SqpLsqStatus __wrap_a4sqp_lsq_solve(const struct A4SqpLsqProblem *problem,
	const struct A4SqpLsqOptions *options, double *x, struct A4SqpLsqStats *stats){
	const char *penalty = getenv("A4SQP_VP_EXPERIMENT"), *hessian = getenv("A4SQP_HESSIAN");
	if(!penalty || !problem || !x || !options || !stats || !problem->projection || !problem->eval_objective_hessian || !hessian
		|| (strcmp(hessian,"EXACT_OBJ") && strcmp(hessian,"EXACT_LAGRANGIAN"))){
		return __real_a4sqp_lsq_solve(problem,options,x,stats);
	}
	int weights_only = strcmp(penalty,"weights") == 0;
	int unpenalized = strcmp(penalty,"none") == 0;
	if(!weights_only && !unpenalized && strcmp(penalty,"all"))return A4SQP_LSQ_INVALID_PROBLEM;
	const char *schedule = getenv("A4SQP_VP_SCHEDULE");
	if(schedule && strcmp(schedule,"fine") && strcmp(schedule,"coarse"))return A4SQP_LSQ_INVALID_PROBLEM;
	int fine_schedule = schedule ? strcmp(schedule,"fine") == 0 : weights_only;
	const char *schur = getenv("A4SQP_VP_SCHUR");
	if(schur && strcmp(schur,"svd") && strcmp(schur,"hessian"))return A4SQP_LSQ_INVALID_PROBLEM;
	const int n = problem->n_var, m = problem->n_res, k = problem->projection->n_linear;
	/* Dense study of small unbounded problems. Delegate other cases to the ordinary driver. */
	if(n > 160 || m > 10000 || k <= 0 || k >= n || m < k)return __real_a4sqp_lsq_solve(problem,options,x,stats);
	const int q = n-k;
	if(!problem->projection->linear_cols || !problem->projection->eval_affine_model)return A4SQP_LSQ_INVALID_PROBLEM;
	for(int i = 0; i < n; ++i){
		if((problem->x_lower && problem->x_lower[i] > -1e19)
			|| (problem->x_upper && problem->x_upper[i] < 1e19)){
			return __real_a4sqp_lsq_solve(problem,options,x,stats);
		}
	}
	int free_cols[q], count = 0, affine[n];
	double units[q], ridge[n];
	memset(affine,0,sizeof(affine));
	for(int j = 0; j < k; ++j){
		int col = problem->projection->linear_cols[j];
		if(col < 0 || col >= n || affine[col])return A4SQP_LSQ_INVALID_PROBLEM;
		affine[col] = 1;
	}
	for(int i = 0; i < n; ++i){
		ridge[i] = !weights_only || affine[i];
		if(!affine[i]){
			if(count >= q)return A4SQP_LSQ_INVALID_PROBLEM;
			free_cols[count] = i;
			units[count++] = fmax(fabs(x[i]),1e-8);
		}
	}
	if(count != q)return A4SQP_LSQ_INVALID_PROBLEM;
	struct ProjectedFit p = {.problem=problem,.n=n,.m=m,.n_linear=k,.n_free=count,.free_cols=free_cols,
		.units=units,.penalty=ridge,.tolerance=fmax(options->grad_tol,options->acceptable_tol),
		.lwork=100*(n+1),.trace=getenv("A4SQP_VP_TRACE") != NULL,
		.use_area_svd=schur && strcmp(schur,"svd") == 0};
	p.offset = malloc(sizeof(double)*m);
	p.basis = malloc(sizeof(double)*(size_t)m*k);
	p.augmented = malloc(sizeof(double)*(size_t)(m+k)*k);
	p.rhs = malloc(sizeof(double)*(m+k));
	p.jacobian = malloc(sizeof(double)*(size_t)m*n);
	p.work = malloc(sizeof(double)*p.lwork);
	enum A4SqpLsqStatus result = A4SQP_LSQ_EVAL_ERROR;
	memset(stats,0,sizeof(*stats));
	if(p.offset && p.basis && p.augmented && p.rhs && p.jacobian && p.work){
		result = continuation(&p,fine_schedule,unpenalized,options->max_iter,x,stats);
	}
	free(p.work);
	free(p.jacobian);
	free(p.rhs);
	free(p.augmented);
	free(p.basis);
	free(p.offset);
	return result;
}
