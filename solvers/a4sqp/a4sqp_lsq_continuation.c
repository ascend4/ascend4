/* Dense variable projection with all-variable quadratic continuation.
 * LAPACK uses column-major factors. User callbacks use solver coordinates. */
#include "a4sqp_lsq.h"

#ifdef A4SQP_WITH_LAPACK
#include <limits.h>
#include <math.h>
#include <string.h>

extern void dgelsy_(int *,int *,int *,double *,int *,double *,int *,int *,
	double *,int *,double *,int *,int *);
/* LP64 Fortran LAPACK ABI, with trailing lengths for CHARACTER arguments. */
extern void dsyev_(const char *,const char *,int *,double *,int *,double *,double *,int *,int *,size_t,size_t);
extern void dgesvd_(const char *,const char *,int *,int *,double *,int *,double *,
	double *,int *,double *,int *,double *,int *,int *,size_t,size_t);

struct ProjectedFit {
	const struct A4SqpLsqProblem *problem;
	int n, m, n_linear, n_free, lwork;
	int *free_cols, *columns, *pivot;
	double *units, *offset, *basis, *augmented, *rhs, *work;
	double *residuals, *values, *raw_gradient, *column_norm2;
	double *vt, *singular, *coefficients, *hessian, *cross, *solved, *chain;
	double *rotated, *step, *v, *next, *trial, *gradient, *scale, *eig, *vectors, *best;
};

static double residual_weight(const struct ProjectedFit *p, int row){
	return p->problem->weights ? p->problem->weights[row] : 1.;
}

static int eval_objective(struct ProjectedFit *p, const double *x, double *f){
	if(p->problem->eval_residuals(p->problem->userdata,x,p->residuals))return 1;
	*f = 0;
	for(int i = 0; i < p->m; ++i){
		double r = p->residuals[i];
		*f += .5*residual_weight(p,i)*r*r;
	}
	return !isfinite(*f);
}

/* The residual callback has set the frontend point. Accumulate the full
 * unpenalized gradient and column norms without storing the full Jacobian. */
static int derivatives(struct ProjectedFit *p, double *norm){
	memset(p->raw_gradient,0,(size_t)p->n*sizeof(double));
	memset(p->column_norm2,0,(size_t)p->n*sizeof(double));
	for(int row = 0; row < p->m; ++row){
		int nnz = 0;
		double w = residual_weight(p,row);
		if(p->problem->eval_jacobian_row(p->problem->userdata,row,p->n,p->columns,p->values,&nnz)
			|| nnz < 0 || nnz > p->n)return 1;
		for(int j = 0; j < nnz; ++j){
			int col = p->columns[j];
			double a = p->values[j];
			if(col < 0 || col >= p->n || !isfinite(a))return 1;
			p->raw_gradient[col] += w*p->residuals[row]*a;
			p->column_norm2[col] += w*a*a;
		}
	}
	*norm = 0;
	for(int i = 0; i < p->n; ++i){
		if(!isfinite(p->raw_gradient[i]) || !isfinite(p->column_norm2[i]))return 1;
		*norm = fmax(*norm,fabs(p->raw_gradient[i])*a4sqp_lsq_nominal(p->problem,i));
	}
	return 0;
}

/* For an affine residual block, Haa = M' M with M = [sqrt(W) Ja; sqrt(2 mu) I].
 * Use the right singular vectors of M to solve Haa X = cross. Apply the
 * rank cutoff to M, before the condition number is squared. */
static int solve_affine_hessian(struct ProjectedFit *p, double mu, double *cross){
	int k = p->n_linear, rows = p->m+k, status, one = 1;
	double *vt = p->vt, *singular = p->singular, *coefficients = p->coefficients;
	double unused;
	for(int j = 0; j < k; ++j){
		for(int i = 0; i < p->m; ++i){
			p->augmented[(size_t)j*rows+i] = sqrt(residual_weight(p,i))*p->basis[(size_t)i*k+j];
		}
		for(int i = 0; i < k; ++i)p->augmented[(size_t)j*rows+p->m+i] = i == j ? sqrt(2*mu) : 0.;
	}
	dgesvd_("N","A",&rows,&k,p->augmented,&rows,singular,&unused,&one,vt,&k,p->work,&p->lwork,&status,1,1);
	if(status || !isfinite(singular[0]))return 1;
	for(int j = 0; j < p->n_free; ++j){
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
 * The sinh map is invertible for both signs and uses the starting point to
 * set units. All penalty terms are in the original variables. */
static int fit_point(struct ProjectedFit *p, const double *v, double mu, double *x,
	double *objective, double *merit){
	const struct A4SqpLsqProjection *block = p->problem->projection;
	int k = p->n_linear, rows = p->m + k, status, rank, one = 1;
	double cutoff = 1e-13;
	for(int i = 0; i < p->n_free; ++i){
		x[p->free_cols[i]] = p->units[i]*sinh(v[i]);
		if(!isfinite(x[p->free_cols[i]]))return 1;
	}
	for(int j = 0; j < k; ++j)x[block->linear_cols[j]] = 0;
	if(block->eval_affine_model(p->problem->userdata,x,k,p->offset,p->basis))return 1;
	memset(p->augmented,0,sizeof(double)*(size_t)rows*k);
	for(int row = 0; row < p->m; ++row){
		double weight = sqrt(.5*residual_weight(p,row));
		p->rhs[row] = -weight*p->offset[row];
		if(!isfinite(p->rhs[row]))return 1;
		for(int j = 0; j < k; ++j){
			double entry = weight*p->basis[(size_t)row*k+j];
			if(!isfinite(entry))return 1;
			p->augmented[(size_t)j*rows+row] = entry;
		}
	}
	for(int j = 0; j < k; ++j){
		p->augmented[(size_t)j*rows+p->m+j] = sqrt(mu);
		p->rhs[p->m+j] = 0;
	}
	memset(p->pivot,0,(size_t)k*sizeof(int));
	dgelsy_(&rows,&k,&one,p->augmented,&rows,p->rhs,&rows,p->pivot,&cutoff,&rank,p->work,&p->lwork,&status);
	if(status)return 1;
	for(int j = 0; j < k; ++j){
		if(!isfinite(p->rhs[j]))return 1;
		x[block->linear_cols[j]] = p->rhs[j];
	}
	if(eval_objective(p,x,objective))return 1;
	*merit = *objective;
	for(int i = 0; i < p->n; ++i)*merit += mu*x[i]*x[i];
	return !isfinite(*merit);
}

/* Eliminate the affine block from the exact penalized Hessian, then apply
 * the coordinate change and Jacobian column scaling. */
static int reduced_model(struct ProjectedFit *p, const double *v, const double *x, double mu,
	double *gradient, double *scale, double *eig, double *vectors,
	double *free_norm){
	int n = p->n, k = p->n_linear, q = p->n_free, status;
	const int *linear = p->problem->projection->linear_cols;
	double *g = p->raw_gradient, *h = p->hessian, *chain = p->chain;
	double *cross = p->cross, *solved = p->solved;
	if(p->problem->eval_objective_hessian(p->problem->userdata,x,h))return 1;
	for(int i = 0; i < n; ++i){
		h[i*n+i] += 2*mu;
		g[i] += 2*mu*x[i];
	}
	*free_norm = 0;
	for(int j = 0; j < q; ++j){
		int col = p->free_cols[j];
		double norm2 = p->column_norm2[col];
		chain[j] = p->units[j]*cosh(v[j]);
		scale[j] = fmax(1e-5,sqrt(norm2)*chain[j]);
		gradient[j] = g[col]*chain[j]/scale[j];
		if(!isfinite(gradient[j]) || !isfinite(scale[j]))return 1;
		*free_norm = fmax(*free_norm,fabs(g[col]));
		for(int i = 0; i < k; ++i)cross[j*k+i] = h[col*n+linear[i]];
	}
	memcpy(solved,cross,(size_t)q*k*sizeof(*cross));
	if(solve_affine_hessian(p,mu,solved))return 1;
	for(int j = 0; j < q; ++j){
		for(int i = 0; i <= j; ++i){
			double value = h[p->free_cols[j]*n+p->free_cols[i]];
			for(int a = 0; a < k; ++a)value -= cross[i*k+a]*solved[j*k+a];
			value *= chain[i]*chain[j];
			if(i == j)value += g[p->free_cols[j]]*x[p->free_cols[j]];
			vectors[j*q+i] = value/(scale[i]*scale[j]);
			if(!isfinite(vectors[j*q+i]))return 1;
		}
	}
	dsyev_("V","U",&q,vectors,&q,eig,p->work,&p->lwork,&status,1,1);
	return status;
}

static double shifted_step(int n, const double *eig, const double *g, double shift, double *step){
	double norm2 = 0;
	for(int j = 0; j < n; ++j){
		step[j] = -g[j]/fmax(1e-17,eig[j]+shift);
		norm2 += step[j]*step[j];
	}
	return sqrt(norm2);
}

/* Solve the shifted model in its eigenbasis, then cap the displacement in
 * each sinh coordinate. Recompute the prediction for the capped step. */
static double trial_step(int q, const double *eig, const double *vectors, const double *g,
	const double *scale, double radius, const double *v, double *trial,
	double *step_norm, double *shrink, double *rotated, double *step){
	double norm2 = 0, predicted = 0;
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

/* When predicted and actual reductions are both within rounding error,
 * compare gradients using the same metric at both points. */
static int gradient_improves(struct ProjectedFit *p, double mu){
	double norm, old2 = 0, new2 = 0;
	if(derivatives(p,&norm))return 0;
	for(int j = 0; j < p->n_free; ++j){
		int col = p->free_cols[j];
		double g = (p->raw_gradient[col]+2*mu*p->trial[col])*p->units[j]*cosh(p->next[j])/p->scale[j];
		new2 += g*g;
		old2 += p->gradient[j]*p->gradient[j];
	}
	return new2 < old2;
}

static enum A4SqpLsqStatus run_stages(struct ProjectedFit *p, const struct A4SqpLsqOptions *options,
	double *x, struct A4SqpLsqStats *stats){
	const double schedule[] = {1,.01,1e-4,1e-6,1e-7,1e-8,1e-9,1e-10,0};
	/* Test only the original objective gradient, including fitted variables.
	 * The driver sets acceptable_tol to zero when acceptable termination is off. */
	double tolerance = fmax(options->grad_tol,options->acceptable_tol);
	double best_f;
	enum A4SqpLsqStatus status = A4SQP_LSQ_LINEAR_ERROR;
	if(eval_objective(p,x,&best_f) || derivatives(p,&stats->grad_inf))return A4SQP_LSQ_EVAL_ERROR;
	stats->objective = best_f;
	if(stats->grad_inf <= tolerance)return A4SQP_LSQ_SOLVED;
	memcpy(p->best,x,(size_t)p->n*sizeof(*x));
	for(int j = 0; j < p->n_free; ++j)p->v[j] = asinh(x[p->free_cols[j]]/p->units[j]);

	for(size_t stage = 0; stage < sizeof(schedule)/sizeof(*schedule); ++stage){
		double mu = schedule[stage], radius = 3, f, merit, free_norm = INFINITY;
		int model_valid = 0, new_step = 0;
		if(fit_point(p,p->v,mu,x,&f,&merit)){
			status = A4SQP_LSQ_EVAL_ERROR;
			break;
		}
		for(int local = 0; ; ++local){
			if(!model_valid){
				if(f < best_f){
					best_f = f;
					memcpy(p->best,x,(size_t)p->n*sizeof(*x));
				}
				stats->objective = f;
				if(derivatives(p,&stats->grad_inf)){
					status = A4SQP_LSQ_EVAL_ERROR;
					goto fallback;
				}
				if(new_step && p->problem->progress){
					struct A4SqpLsqIteration it = {stats->iterations,f,stats->grad_inf,stats->step_norm,mu,1,1};
					if(p->problem->progress(p->problem->userdata,&it)){
						return A4SQP_LSQ_EVAL_ERROR;
					}
				}
				if(stats->grad_inf <= tolerance)return A4SQP_LSQ_SOLVED;
			}
			if(stats->iterations >= options->max_iter){
				status = A4SQP_LSQ_MAX_ITER;
				goto fallback;
			}
			if(local == 25)break;
			if(!model_valid){
				if(reduced_model(p,p->v,x,mu,p->gradient,p->scale,p->eig,p->vectors,&free_norm)){
					status = A4SQP_LSQ_EVAL_ERROR;
					goto fallback;
				}
				model_valid = 1;
			}
			if(mu > 0 && free_norm < fmax(3e-7,.005*mu) && p->eig[0] > -1e-7)break;
			double norm, shrink;
			double predicted = trial_step(p->n_free,p->eig,p->vectors,p->gradient,p->scale,radius,
				p->v,p->next,&norm,&shrink,p->rotated,p->step);
			++stats->iterations;
			if(!(predicted > 0) || !isfinite(predicted))break;
			double ratio = -INFINITY;
			double trial_f, trial_merit;
			if(!fit_point(p,p->next,mu,p->trial,&trial_f,&trial_merit)){
				ratio = (merit-trial_merit)/predicted;
				double rounding = 1e-13*fmax(merit,1.);
				if(predicted < rounding && fabs(merit-trial_merit) < rounding
					&& gradient_improves(p,mu))ratio = 1;
				if(ratio > .05){
					memcpy(p->v,p->next,(size_t)p->n_free*sizeof(double));
					memcpy(x,p->trial,(size_t)p->n*sizeof(*x));
					f = trial_f;
					merit = trial_merit;
					stats->step_norm = norm;
					stats->lambda = mu;
					++stats->accepted_steps;
					model_valid = 0;
					new_step = 1;
				}
			}
			if(ratio < .25)radius = fmax(.25*norm,1e-12);
			if(ratio > .75 && shrink*norm > .8*radius)radius = fmin(1e5,2*radius);
		}
	}
fallback:
	memcpy(x,p->best,(size_t)p->n*sizeof(*x));
	stats->grad_inf = INFINITY;
	if(eval_objective(p,x,&stats->objective) || derivatives(p,&stats->grad_inf))return A4SQP_LSQ_EVAL_ERROR;
	return status;
}

enum A4SqpLsqStatus a4sqp_lsq_continuation(const struct A4SqpLsqProblem *problem,
	const struct A4SqpLsqOptions *options, double *x, struct A4SqpLsqStats *stats){
	int n = problem->n_var, m = problem->n_res, k = problem->projection->n_linear;
	memset(stats,0,sizeof(*stats));
	stats->objective = stats->grad_inf = INFINITY;
	if(k <= 0 || k >= n || !problem->projection->linear_cols || !problem->projection->eval_affine_model
		|| n > INT_MAX/n || m > INT_MAX-100*(n+1))return A4SQP_LSQ_INVALID_PROBLEM;
	int rows = m+k, q = n-k;
	if((size_t)rows > SIZE_MAX/sizeof(double)/(size_t)k)return A4SQP_LSQ_INVALID_PROBLEM;
	/* Room for DGESVD on the tall augmented block as well as the smaller
	 * pivoted QR and symmetric eigensolve. Sizes above fit LAPACK integers. */
	struct ProjectedFit p = {.problem=problem,.n=n,.m=m,.n_linear=k,.n_free=q,.lwork=m+100*(n+1)};
	enum A4SqpLsqStatus status = A4SQP_LSQ_EVAL_ERROR;
#define ALLOCATE(member,count) do { \
	p.member = calloc((size_t)(count),sizeof(*p.member)); \
	if(!p.member)goto cleanup; \
} while(0)
	ALLOCATE(free_cols,q);
	ALLOCATE(columns,n);
	ALLOCATE(pivot,k);
	ALLOCATE(units,q);
	ALLOCATE(values,n);
	ALLOCATE(raw_gradient,n);
	ALLOCATE(column_norm2,n);
	ALLOCATE(singular,k);
	ALLOCATE(coefficients,k);
	ALLOCATE(chain,q);
	ALLOCATE(rotated,q);
	ALLOCATE(step,q);
	ALLOCATE(v,q);
	ALLOCATE(next,q);
	ALLOCATE(trial,n);
	ALLOCATE(gradient,q);
	ALLOCATE(scale,q);
	ALLOCATE(eig,q);
	ALLOCATE(best,n);
	ALLOCATE(offset,m);
	ALLOCATE(residuals,m);
	ALLOCATE(basis,(size_t)m*k);
	ALLOCATE(augmented,(size_t)rows*k);
	ALLOCATE(rhs,rows);
	ALLOCATE(work,p.lwork);
	ALLOCATE(hessian,(size_t)n*n);
	ALLOCATE(vt,(size_t)k*k);
	ALLOCATE(vectors,(size_t)q*q);
	ALLOCATE(cross,(size_t)q*k);
	ALLOCATE(solved,(size_t)q*k);
#undef ALLOCATE
	status = A4SQP_LSQ_INVALID_PROBLEM;
	for(int i = 0; i < m; ++i){
		double w = residual_weight(&p,i);
		if(!isfinite(w) || w < 0)goto cleanup;
	}
	for(int i = 0; i < k; ++i){
		int col = problem->projection->linear_cols[i];
		if(col < 0 || col >= n || p.columns[col])goto cleanup;
		p.columns[col] = 1;
	}
	int j = 0;
	for(int i = 0; i < n; ++i){
		if(!isfinite(x[i]))goto cleanup;
		if(p.columns[i])continue;
		p.free_cols[j] = i;
		p.units[j++] = fmax(fabs(x[i]),1e-8);
	}
	status = run_stages(&p,options,x,stats);
cleanup:
	free(p.free_cols);
	free(p.columns);
	free(p.pivot);
	free(p.units);
	free(p.values);
	free(p.raw_gradient);
	free(p.column_norm2);
	free(p.singular);
	free(p.coefficients);
	free(p.chain);
	free(p.rotated);
	free(p.step);
	free(p.v);
	free(p.next);
	free(p.trial);
	free(p.gradient);
	free(p.scale);
	free(p.eig);
	free(p.best);
	free(p.offset);
	free(p.residuals);
	free(p.basis);
	free(p.augmented);
	free(p.rhs);
	free(p.work);
	free(p.hessian);
	free(p.vt);
	free(p.vectors);
	free(p.cross);
	free(p.solved);
	return status;
}
#endif
