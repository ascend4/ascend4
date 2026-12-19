/*
 * Least-squares core solve utilities for A4SQP.
 */

#define ASC_BUILDING_INTERFACE

#include "a4sqp_lsq.h"

#include "a4sqp_core.h"
#include "a4sqp_hessian.h"

#include <limits.h>
#include <math.h>
#include <string.h>

struct A4SqpLsqPlan a4sqp_lsq_plan(
	const struct A4SqpLsqProblem *problem, const char *hessian,
	int automatic, int allow_discovery, int sqp_limit, int requested_limit
){
	if(sqp_limit <= 0)sqp_limit = 200;
	int limit = requested_limit > 0 ? requested_limit : sqp_limit;
	struct A4SqpLsqPlan plan = {limit,limit,0};
	if(!automatic || !problem || problem->n_res <= 0 || problem->n_var <= 0)return plan;
	if(problem->n_res < 1000 && (int64_t)problem->n_var * problem->n_res < 200000)return plan;
	if(requested_limit <= 0 && limit > 20)plan.first_limit = 20;
#ifdef A4SQP_WITH_LAPACK
	const char *model = a4sqp_resolve_hessian(hessian,problem->eval_objective_hessian != NULL);
	if(!allow_discovery || problem->n_var < 2 || problem->projection || !model
		|| (strcmp(model,"EXACT_OBJ") && strcmp(model,"EXACT_LAGRANGIAN")))return plan;
	if(a4sqp_lsq_first_bound(problem->n_var,problem->x_lower,problem->x_upper) >= 0)return plan;
	plan.discover = 1;
	plan.budget = limit < sqp_limit ? limit : sqp_limit;
	plan.first_limit = plan.budget < 20 ? plan.budget : 20;
#else
	(void)hessian;
	(void)allow_discovery;
#endif
	return plan;
}

static enum A4SqpLsqStatus a4sqp_lsq_gradient_status(const struct A4SqpLsqOptions *options, real64 norm){
	if(!isfinite(norm) || norm < 0.0)return A4SQP_LSQ_EVAL_ERROR;
	return norm <= fmax(options->grad_tol,options->acceptable_tol)
		? A4SQP_LSQ_SOLVED : A4SQP_LSQ_GRADIENT_REJECTED;
}

enum A4SqpLsqStatus a4sqp_lsq_retry_continuation(
	const struct A4SqpLsqProblem *problem, struct A4SqpLsqOptions options,
	int budget, real64 *trial, real64 *x, enum A4SqpLsqStatus *status,
	struct A4SqpLsqStats *stats, real64 (*check_gradient)(void *, const real64 *)
){
	if(!problem || !stats || !status || !a4sqp_lsq_stalled(*status) || !trial || !x || !check_gradient
		|| trial == x || stats->iterations < 0 || stats->iterations >= budget)
		return A4SQP_LSQ_INVALID_PROBLEM;
	int used = stats->iterations;
	int n = problem->n_var;
	options.max_iter = budget - used;
	options.mode = A4SQP_LSQ_MODE_CONTINUATION;
	struct A4SqpLsqStats next = {0};
	enum A4SqpLsqStatus result = a4sqp_lsq_solve(problem,&options,trial,&next);
	if(result == A4SQP_LSQ_SOLVED){
		next.grad_inf = check_gradient(problem->userdata,trial);
		/* A failed independent check invalidates the trial, even if the
		 * reduced objective appears better than the LM endpoint. */
		result = a4sqp_lsq_gradient_status(&options,next.grad_inf);
		if(result != A4SQP_LSQ_SOLVED){
			stats->iterations = used + next.iterations;
			return result;
		}
	}
	if(result == A4SQP_LSQ_SOLVED || (a4sqp_lsq_stalled(result) && next.iterations > 0
		&& isfinite(next.objective) && next.objective < stats->objective)){
		memcpy(x,trial,(size_t)n*sizeof(*x));
		*stats = next;
		*status = result;
	}
	stats->iterations = used + next.iterations;
	return result;
}

static real64 a4sqp_lsq_weight(const struct A4SqpLsqProblem *problem, int32 row){
	if(problem == NULL || problem->weights == NULL){
		return 1.0;
	}
	return problem->weights[row];
}

static real64 a4sqp_lsq_norm2(int32 n, const real64 *x){
	int32 i;
	real64 s = 0.0;
	if(x == NULL){
		return 0.0;
	}
	for(i = 0; i < n; ++i){
		s += x[i] * x[i];
	}
	return sqrt(s);
}

/* In physical coordinates the unit floor on the scaled Jacobian column
 * norm is 1/nominal. This also keeps LM damping invariant to a unit change. */
static real64 a4sqp_lsq_column_scale(const struct A4SqpLsqProblem *problem,
	const real64 *normal, int32 i
){
	real64 diag = normal[(size_t)i * problem->n_var + i];
	return fmax(sqrt(fabs(diag)),1.0 / a4sqp_lsq_nominal(problem,i));
}

/* Reconsider the active set after each accepted step. A gradient pointing
 * into the box means steepest descent points out of it. */
static int a4sqp_lsq_blocked(const struct A4SqpLsqProblem *problem, const real64 *x,
	int32 i, real64 gradient
){
	int lower = problem->x_lower && x[i] == problem->x_lower[i];
	int upper = problem->x_upper && x[i] == problem->x_upper[i];
	return (lower && gradient > 0) || (upper && gradient < 0) || (lower && upper);
}

static real64 a4sqp_lsq_stationarity_inf(
	const struct A4SqpLsqProblem *problem, const real64 *x, const real64 *normal,
	const real64 *gradient, int scaled
){
	int32 n = problem->n_var;
	real64 v = 0.0;
	for(int32 i = 0; i < n; ++i){
		real64 g = gradient[i];
		if(!isfinite(g) || !isfinite(x[i]))return INFINITY;
		if(a4sqp_lsq_blocked(problem,x,i,g))continue;
		real64 value = scaled ? g / a4sqp_lsq_column_scale(problem,normal,i)
			: g * a4sqp_lsq_nominal(problem,i);
		if(!isfinite(value))return INFINITY;
		v = fmax(v,fabs(value));
	}
	return v;
}

real64 a4sqp_lsq_gradient_inf(int32 n, const real64 *x, const real64 *lower,
	const real64 *upper, const real64 *gradient, const real64 *x_scale
){
	struct A4SqpLsqProblem box = {.n_var=n,.x_lower=lower,.x_upper=upper,.x_scale=x_scale};
	return a4sqp_lsq_stationarity_inf(&box,x,NULL,gradient,0);
}

static real64 a4sqp_lsq_acceptable_grad_tol(const struct A4SqpLsqOptions *opt){
	if(opt == NULL || opt->acceptable_tol <= 0.0 || opt->acceptable_tol < opt->grad_tol){
		return opt != NULL ? opt->grad_tol : 0.0;
	}
	return opt->acceptable_tol;
}

static real64 a4sqp_lsq_objective(
	const struct A4SqpLsqProblem *problem,
	const real64 *residuals
){
	int32 i;
	real64 obj = 0.0;
	for(i = 0; i < problem->n_res; ++i){
		obj += 0.5 * a4sqp_lsq_weight(problem,i) * residuals[i] * residuals[i];
	}
	return obj;
}

static real64 a4sqp_lsq_project_value(
	real64 value,
	real64 lower,
	real64 upper
){
	if(!a4sqp_core_is_lower_inf(lower) && value < lower){
		value = lower;
	}
	if(!a4sqp_core_is_upper_inf(upper) && value > upper){
		value = upper;
	}
	return value;
}

static real64 a4sqp_lsq_quadratic_reduction(
	int32 n,
	const real64 *normal,
	const real64 *gradient,
	const real64 *step
){
	int32 i;
	int32 j;
	real64 linear = 0.0;
	real64 quadratic = 0.0;
	if(normal == NULL || gradient == NULL || step == NULL){
		return 0.0;
	}
	for(i = 0; i < n; ++i){
		linear += gradient[i] * step[i];
		for(j = 0; j < n; ++j){
			quadratic += step[i] * normal[(size_t)i * n + j] * step[j];
		}
	}
	return -linear - 0.5 * quadratic;
}

/* One owner per direct solve, including the reduced solve for projected LM.
 * The linear solvers overwrite their factorization buffers on every trial. */
struct A4SqpLsqWorkspace {
	int32 m, n;
	int has_active;
	real64 *r, *r_trial, *x_trial;
	int32 *columns;
	real64 *values;
	real64 *normal, *gradient, *scale, *rhs, *step;
	real64 *damped;
	real64 *qr_matrix, *qr_rhs;
	real64 *qr_factors, *qr_work_rhs, *reflectors, *diagonal;
	int32 *perm;
};

static void a4sqp_lsq_workspace_destroy(struct A4SqpLsqWorkspace *w){
	A4SQP_FREE(w->r);
	A4SQP_FREE(w->r_trial);
	A4SQP_FREE(w->x_trial);
	A4SQP_FREE(w->columns);
	A4SQP_FREE(w->values);
	A4SQP_FREE(w->normal);
	A4SQP_FREE(w->gradient);
	A4SQP_FREE(w->scale);
	A4SQP_FREE(w->rhs);
	A4SQP_FREE(w->step);
	A4SQP_FREE(w->damped);
	A4SQP_FREE(w->qr_matrix);
	A4SQP_FREE(w->qr_rhs);
	A4SQP_FREE(w->qr_factors);
	A4SQP_FREE(w->qr_work_rhs);
	A4SQP_FREE(w->reflectors);
	A4SQP_FREE(w->diagonal);
	A4SQP_FREE(w->perm);
}

static int a4sqp_lsq_uses_trust(const struct A4SqpLsqOptions *opt){
	return opt->mode == A4SQP_LSQ_MODE_LM && opt->damping_update == A4SQP_LSQ_DAMPING_TRUST;
}

static int a4sqp_lsq_workspace_init(struct A4SqpLsqWorkspace *w,
		int32 m, int32 n, const struct A4SqpLsqOptions *opt){
	const int qr = opt->linear_solver == A4SQP_LSQ_LINEAR_DENSE_QR;
	/* The caller destroys the workspace even on partial allocation. */
	*w = (struct A4SqpLsqWorkspace){.m=m,.n=n};
	if(n <= 0 || m <= 0 || !a4sqp_dense_square_fits(n) || (size_t)m > SIZE_MAX / sizeof(real64))return 1;
	if(qr && (m > INT_MAX - n || (size_t)(m + n) > SIZE_MAX / sizeof(real64) / (size_t)n))return 1;
	w->r = A4SQP_NEW_ARRAY(real64,m);
	w->r_trial = A4SQP_NEW_ARRAY(real64,m);
	w->x_trial = A4SQP_NEW_ARRAY(real64,n);
	w->columns = A4SQP_NEW_ARRAY(int32,n);
	w->values = A4SQP_NEW_ARRAY(real64,n);
	w->normal = A4SQP_NEW_ARRAY(real64,(size_t)n*n);
	w->gradient = A4SQP_NEW_ARRAY(real64,n);
	w->scale = A4SQP_NEW_ARRAY(real64,n);
	w->rhs = A4SQP_NEW_ARRAY(real64,n);
	w->step = A4SQP_NEW_ARRAY(real64,n);
	if(!w->r || !w->r_trial || !w->x_trial || !w->columns || !w->values
		|| !w->normal || !w->gradient || !w->scale || !w->rhs || !w->step)return 1;

	/* Trust damping brackets lambda with normal equations even for QR. */
	if(!qr || a4sqp_lsq_uses_trust(opt)){
		w->damped = A4SQP_NEW_ARRAY(real64,(size_t)n*n);
		if(!w->damped)return 1;
	}
	if(qr){
		w->qr_matrix = A4SQP_NEW_ARRAY(real64,(size_t)m*n);
		w->qr_rhs = A4SQP_NEW_ARRAY(real64,m);
		w->qr_factors = A4SQP_NEW_ARRAY(real64,(size_t)(m+n)*n);
		w->qr_work_rhs = A4SQP_NEW_ARRAY(real64,m+n);
		w->reflectors = A4SQP_NEW_ARRAY(real64,n);
		w->diagonal = A4SQP_NEW_ARRAY(real64,n);
		w->perm = A4SQP_NEW_ARRAY(int32,n);
		if(!w->qr_matrix || !w->qr_rhs || !w->qr_factors || !w->qr_work_rhs
			|| !w->reflectors || !w->diagonal || !w->perm)return 1;
	}
	return 0;
}

static int a4sqp_lsq_build_normal_equations(
	const struct A4SqpLsqProblem *problem, struct A4SqpLsqWorkspace *w
){
	const int32 m = w->m, n = w->n;
	int32 row;

	memset(w->normal,0,sizeof(real64) * (size_t)n * (size_t)n);
	memset(w->gradient,0,sizeof(real64) * (size_t)n);

	for(row = 0; row < m; ++row){
		int32 nnz = 0;
		int32 i;
		real64 weight = a4sqp_lsq_weight(problem,row);
		if(problem->eval_jacobian_row(problem->userdata,row,n,w->columns,w->values,&nnz)){
			return 1;
		}
		if(nnz < 0 || nnz > n){
			return 1;
		}
		for(i = 0; i < nnz; ++i){
			int32 col_i = w->columns[i];
			int32 j;
			if(col_i < 0 || col_i >= n){
				return 1;
			}
			w->gradient[col_i] += weight * w->values[i] * w->r[row];
			for(j = 0; j < nnz; ++j){
				int32 col_j = w->columns[j];
				if(col_j < 0 || col_j >= n){
					return 1;
				}
				w->normal[(size_t)col_i * n + col_j] += weight * w->values[i] * w->values[j];
			}
		}
	}
	return 0;
}

/* Pivoted Householder QR. Store each reflector, including its first entry,
 * in the lower triangle. Keep the diagonal of R separately. The trailing
 * column norms share workspace with the completed reflector coefficients. */
static int a4sqp_lsq_factor_qr(
	int32 rows, int32 cols, real64 *a, real64 *reflectors, real64 *diagonal, int32 *perm
){
	real64 max_col_norm = 0.0;
	real64 eps;
	int32 i,j,k;
	for(j = 0; j < cols; ++j){
		real64 col_norm2 = 0.0;
		for(i = 0; i < rows; ++i){
			col_norm2 += a[(size_t)i * (size_t)cols + (size_t)j]
				* a[(size_t)i * (size_t)cols + (size_t)j];
		}
		reflectors[j] = sqrt(col_norm2);
		perm[j] = j;
		if(reflectors[j] > max_col_norm){
			max_col_norm = reflectors[j];
		}
	}
	eps = 1e-12 * (max_col_norm > 1.0 ? max_col_norm : 1.0);
	for(k = 0; k < cols; ++k){
		int32 pivot = k;
		real64 norm2 = 0.0;
		real64 norm;
		real64 alpha;
		real64 v0;
		real64 vnorm2;
		real64 tau;
		real64 dot;
		real64 factor;
		for(j = k + 1; j < cols; ++j){
			if(reflectors[j] > reflectors[pivot]){
				pivot = j;
			}
		}
		if(pivot != k){
			int32 tmp_perm = perm[k];
			real64 tmp_norm = reflectors[k];
			perm[k] = perm[pivot];
			perm[pivot] = tmp_perm;
			reflectors[k] = reflectors[pivot];
			reflectors[pivot] = tmp_norm;
			for(i = 0; i < rows; ++i){
				real64 tmp = a[(size_t)i * (size_t)cols + (size_t)k];
				a[(size_t)i * (size_t)cols + (size_t)k] =
					a[(size_t)i * (size_t)cols + (size_t)pivot];
				a[(size_t)i * (size_t)cols + (size_t)pivot] = tmp;
			}
		}
		for(i = k; i < rows; ++i){
			real64 value = a[(size_t)i * (size_t)cols + (size_t)k];
			norm2 += value * value;
		}
		norm = sqrt(norm2);
		if(!isfinite(norm) || norm <= eps){
			return 1;
		}
		alpha = a[(size_t)k * (size_t)cols + (size_t)k] >= 0.0 ? -norm : norm;
		v0 = a[(size_t)k * (size_t)cols + (size_t)k] - alpha;
		vnorm2 = v0 * v0;
		for(i = k + 1; i < rows; ++i){
			real64 value = a[(size_t)i * (size_t)cols + (size_t)k];
			vnorm2 += value * value;
		}
		if(!isfinite(vnorm2) || vnorm2 <= eps * eps){
			return 1;
		}
		tau = 2.0 / vnorm2;
		for(j = k + 1; j < cols; ++j){
			dot = v0 * a[(size_t)k * (size_t)cols + (size_t)j];
			for(i = k + 1; i < rows; ++i){
				dot += a[(size_t)i * (size_t)cols + (size_t)k]
					* a[(size_t)i * (size_t)cols + (size_t)j];
			}
			factor = tau * dot;
			a[(size_t)k * (size_t)cols + (size_t)j] -= factor * v0;
			for(i = k + 1; i < rows; ++i){
				a[(size_t)i * (size_t)cols + (size_t)j] -=
					factor * a[(size_t)i * (size_t)cols + (size_t)k];
			}
			{
				real64 trailing_norm2 = 0.0;
				for(i = k + 1; i < rows; ++i){
					real64 value = a[(size_t)i * (size_t)cols + (size_t)j];
					trailing_norm2 += value * value;
				}
				reflectors[j] = sqrt(trailing_norm2);
			}
		}
		a[(size_t)k * cols + k] = v0;
		diagonal[k] = alpha;
		reflectors[k] = tau;
	}
	return 0;
}

static int a4sqp_lsq_apply_qr(
	int32 rows, int32 cols, const real64 *a, const real64 *reflectors,
	const real64 *diagonal, const int32 *perm, real64 *b, real64 *solution
){
	int32 i,j,k;
	for(k = 0; k < cols; ++k){
		real64 v0 = a[(size_t)k * cols + k];
		real64 tau = reflectors[k];
		real64 dot, factor;
		dot = v0 * b[k];
		for(i = k + 1; i < rows; ++i){
			dot += a[(size_t)i * (size_t)cols + (size_t)k] * b[i];
		}
		factor = tau * dot;
		b[k] -= factor * v0;
		for(i = k + 1; i < rows; ++i){
			b[i] -= factor * a[(size_t)i * (size_t)cols + (size_t)k];
		}
	}
	for(i = cols - 1; i >= 0; --i){
		real64 sum = b[i];
		for(j = i + 1; j < cols; ++j){
			sum -= a[(size_t)i * (size_t)cols + (size_t)j] * solution[j];
		}
		solution[i] = sum / diagonal[i];
		if(!isfinite(solution[i])){
			return 1;
		}
	}
	for(i = 0; i < cols; ++i){
		b[perm[i]] = solution[i];
	}
	for(i = 0; i < cols; ++i){
		solution[i] = b[i];
	}
	return 0;
}

static int a4sqp_lsq_solve_dense_qr(struct A4SqpLsqWorkspace *w, real64 lambda){
	const int32 m = w->m, n = w->n;
	const int32 rows = lambda > 0.0 || w->has_active ? m+n : m;
	if(rows < n)return 1;

	/* QR overwrites both inputs. Rebuild [J; sqrt(lambda) I] and [b; 0]
	 * from the scaled system, including the off-diagonal zeros on retries. */
	real64 *a = w->qr_factors, *b = w->qr_work_rhs;
	memcpy(a,w->qr_matrix,sizeof(*a) * (size_t)m*n);
	memcpy(b,w->qr_rhs,sizeof(*b) * (size_t)m);
	if(rows > m){
		real64 sqrt_lambda = sqrt(lambda);
		if(!isfinite(sqrt_lambda))return 1;
		memset(a + (size_t)m*n,0,sizeof(*a) * (size_t)n*n);
		memset(b + m,0,sizeof(*b) * (size_t)n);
		for(int32 i = 0; i < n; ++i){
			/* Pin blocked columns to zero even for undamped Gauss-Newton. */
			a[(size_t)(m+i)*n+i] = w->scale[i] == 0 ? 1.0 : sqrt_lambda;
		}
	}
	if(a4sqp_lsq_factor_qr(rows,n,a,w->reflectors,w->diagonal,w->perm))return 1;
	return a4sqp_lsq_apply_qr(rows,n,a,w->reflectors,w->diagonal,w->perm,b,w->step);
}

static int a4sqp_lsq_solve_scaled_lm_step(struct A4SqpLsqWorkspace *w,
		enum A4SqpLsqLinearSolver solver, real64 lambda){
	const int32 n = w->n;
	if(solver == A4SQP_LSQ_LINEAR_DENSE_QR){
		return a4sqp_lsq_solve_dense_qr(w,lambda);
	}
	for(int32 i = 0; i < n; ++i){
		for(int32 j = 0; j < n; ++j){
			size_t ij = (size_t)i * n + j;
			w->damped[ij] = w->scale[i] == 0 || w->scale[j] == 0
				? (i == j ? 1.0 : 0.0) : w->normal[ij] / (w->scale[i] * w->scale[j]);
		}
		if(lambda > 0.0){
			w->damped[(size_t)i * n + i] += lambda;
		}
	}
	/* Each trial rebuilds damped. Keep the original RHS for damping retries. */
	memcpy(w->step,w->rhs,sizeof(*w->step) * (size_t)n);
	return a4sqp_core_solve_dense_system(w->damped,w->step,n,A4SQP_DENSE_LSQ_NORMAL);
}

static int a4sqp_lsq_find_trust_lm_step(struct A4SqpLsqWorkspace *w,
		const struct A4SqpLsqOptions *opt, real64 radius, real64 *lambda, real64 *scaled_step_norm){
	const int32 n = w->n;
	const enum A4SqpLsqLinearSolver solver = opt->linear_solver;
	const real64 lambda_min = opt->lambda_min, lambda_max = opt->lambda_max;
	real64 hi;
	real64 lo = 0.0;
	enum A4SqpLsqLinearSolver trust_solver = solver == A4SQP_LSQ_LINEAR_DENSE_QR
		? A4SQP_LSQ_LINEAR_NORMAL
		: solver;
	int solve_failed;
	int iter;
	if(lambda == NULL || scaled_step_norm == NULL || radius <= 0.0 || !isfinite(radius)){
		return 1;
	}
	solve_failed = a4sqp_lsq_solve_scaled_lm_step(w,trust_solver,0.0);
	if(!solve_failed){
		*scaled_step_norm = a4sqp_lsq_norm2(n,w->step);
		if(*scaled_step_norm <= radius){
			if(trust_solver != solver){
				solve_failed = a4sqp_lsq_solve_scaled_lm_step(w,solver,0.0);
				if(solve_failed){
					goto damped_step;
				}
				*scaled_step_norm = a4sqp_lsq_norm2(n,w->step);
			}
			*lambda = 0.0;
			return 0;
		}
	}
damped_step:
	hi = *lambda > lambda_min ? *lambda : 1.0;
	if(hi < lambda_min){
		hi = lambda_min;
	}
	while(hi <= lambda_max){
		if(!a4sqp_lsq_solve_scaled_lm_step(w,trust_solver,hi)){
			*scaled_step_norm = a4sqp_lsq_norm2(n,w->step);
			if(isfinite(*scaled_step_norm) && *scaled_step_norm <= radius){
				break;
			}
		}
		lo = hi;
		if(hi > lambda_max / 4.0){
			hi = lambda_max;
		}else{
			hi *= 4.0;
		}
		if(hi == lo){
			return 1;
		}
	}
	if(hi > lambda_max){
		return 1;
	}
	for(iter = 0; iter < 20; ++iter){
		real64 mid = lo > 0.0 ? sqrt(lo * hi) : 0.5 * hi;
		if(mid <= lo || mid >= hi){
			break;
		}
		if(a4sqp_lsq_solve_scaled_lm_step(w,trust_solver,mid)){
			lo = mid;
			continue;
		}
		*scaled_step_norm = a4sqp_lsq_norm2(n,w->step);
		if(!isfinite(*scaled_step_norm) || *scaled_step_norm > radius){
			lo = mid;
		}else{
			hi = mid;
		}
	}
	if(trust_solver != solver){
		real64 best_lambda = hi;
		real64 best_norm;
		real64 lower_lambda = 0.0;
		int refine;
		if(a4sqp_lsq_solve_scaled_lm_step(w,solver,best_lambda)){
			return 1;
		}
		best_norm = a4sqp_lsq_norm2(n,w->step);
		for(refine = 0; refine < 8 && best_lambda > lambda_min; ++refine){
			real64 candidate = best_lambda * 0.1;
			real64 candidate_norm;
			if(candidate < lambda_min){
				candidate = lambda_min;
			}
			if(best_norm >= 0.5 * radius || candidate == best_lambda){
				break;
			}
			if(a4sqp_lsq_solve_scaled_lm_step(w,solver,candidate)){
				break;
			}
			candidate_norm = a4sqp_lsq_norm2(n,w->step);
			if(!isfinite(candidate_norm)){
				break;
			}
			if(candidate_norm > radius){
				lower_lambda = candidate;
				break;
			}
			best_lambda = candidate;
			best_norm = candidate_norm;
		}
		if(lower_lambda > 0.0){
			real64 upper_lambda = best_lambda;
			for(refine = 0; refine < 8; ++refine){
				real64 candidate = sqrt(lower_lambda * upper_lambda);
				real64 candidate_norm;
				if(candidate <= lower_lambda || candidate >= upper_lambda){
					break;
				}
				if(a4sqp_lsq_solve_scaled_lm_step(w,solver,candidate)){
					lower_lambda = candidate;
					continue;
				}
				candidate_norm = a4sqp_lsq_norm2(n,w->step);
				if(!isfinite(candidate_norm) || candidate_norm > radius){
					lower_lambda = candidate;
				}else{
					upper_lambda = candidate;
					best_lambda = candidate;
					best_norm = candidate_norm;
				}
			}
			if(a4sqp_lsq_solve_scaled_lm_step(w,solver,best_lambda)){
				return 1;
			}
		}
		hi = best_lambda;
		*scaled_step_norm = best_norm;
	}else if(a4sqp_lsq_solve_scaled_lm_step(w,solver,hi)){
		return 1;
	}else{
		*scaled_step_norm = a4sqp_lsq_norm2(n,w->step);
	}
	if(!isfinite(*scaled_step_norm)){
		return 1;
	}
	*lambda = hi;
	return 0;
}

struct A4SqpLsqProjectionCtx {
	const struct A4SqpLsqProblem *full;
	int32 n_free;
	int32 n_linear;
	int32 *free_cols;
	int32 *full_to_free;
	real64 *full_x;
	real64 *z_cache;
	real64 *offset;
	real64 *linear_matrix;
	real64 *weighted_matrix;
	real64 *weighted_rhs;
	real64 *reflectors;
	real64 *diagonal;
	int32 *perm;
	real64 *linear_col_scale;
	real64 *linear_values;
	real64 *residuals;
	real64 *free_jacobian;
	real64 *projection_coeff;
	int32 *jac_columns;
	real64 *jac_values;
	int cache_valid;
	int jac_valid;
};

static int a4sqp_lsq_projection_cache_matches(
	const struct A4SqpLsqProjectionCtx *ctx,
	const real64 *z
){
	int32 i;
	if(ctx == NULL || z == NULL || !ctx->cache_valid || ctx->z_cache == NULL){
		return 0;
	}
	for(i = 0; i < ctx->n_free; ++i){
		if(ctx->z_cache[i] != z[i]){
			return 0;
		}
	}
	return 1;
}

static int a4sqp_lsq_projection_ensure(
	struct A4SqpLsqProjectionCtx *ctx,
	const real64 *z
){
	const struct A4SqpLsqProblem *full;
	const struct A4SqpLsqProjection *projection;
	int32 i;
	int32 row;
	if(ctx == NULL || z == NULL || ctx->full == NULL){
		return 1;
	}
	if(a4sqp_lsq_projection_cache_matches(ctx,z)){
		return 0;
	}
	full = ctx->full;
	projection = full->projection;
	if(projection == NULL || projection->eval_affine_model == NULL
		|| ctx->n_linear <= 0 || ctx->n_free < 0){
		return 1;
	}
	ctx->cache_valid = 0;
	ctx->jac_valid = 0;
	for(i = 0; i < ctx->n_free; ++i){
		ctx->full_x[ctx->free_cols[i]] = z[i];
	}
	if(projection->eval_affine_model(
		full->userdata,
		ctx->full_x,
		ctx->n_linear,
		ctx->offset,
		ctx->linear_matrix
	)){
		return 1;
	}
	for(row = 0; row < full->n_res; ++row){
		real64 weight = a4sqp_lsq_weight(full,row);
		real64 sqrt_weight;
		if(weight < 0.0 || !isfinite(weight)){
			return 1;
		}
		sqrt_weight = sqrt(weight);
		ctx->weighted_rhs[row] = -sqrt_weight * ctx->offset[row];
		for(i = 0; i < ctx->n_linear; ++i){
			ctx->weighted_matrix[(size_t)row * (size_t)ctx->n_linear + (size_t)i] =
				sqrt_weight * ctx->linear_matrix[(size_t)row * (size_t)ctx->n_linear + (size_t)i];
		}
	}
	for(i = 0; i < ctx->n_linear; ++i){
		real64 norm2 = 0.0;
		for(row = 0; row < full->n_res; ++row){
			real64 value = ctx->weighted_matrix[(size_t)row * (size_t)ctx->n_linear + (size_t)i];
			norm2 += value * value;
		}
		ctx->linear_col_scale[i] = sqrt(norm2);
		if(!isfinite(ctx->linear_col_scale[i]) || ctx->linear_col_scale[i] <= 0.0){
			ctx->linear_col_scale[i] = 1.0;
		}
		for(row = 0; row < full->n_res; ++row){
			ctx->weighted_matrix[(size_t)row * (size_t)ctx->n_linear + (size_t)i] /=
				ctx->linear_col_scale[i];
		}
	}
	if(a4sqp_lsq_factor_qr(full->n_res,ctx->n_linear,ctx->weighted_matrix,
		ctx->reflectors,ctx->diagonal,ctx->perm)){
		return 1;
	}
	if(a4sqp_lsq_apply_qr(full->n_res,ctx->n_linear,ctx->weighted_matrix,
		ctx->reflectors,ctx->diagonal,ctx->perm,ctx->weighted_rhs,ctx->linear_values)){
		return 1;
	}
	for(i = 0; i < ctx->n_linear; ++i){
		ctx->full_x[projection->linear_cols[i]] = ctx->linear_values[i] / ctx->linear_col_scale[i];
	}
	if(full->eval_residuals(full->userdata,ctx->full_x,ctx->residuals)){
		return 1;
	}
	memcpy(ctx->z_cache,z,sizeof(real64) * (size_t)ctx->n_free);
	ctx->cache_valid = 1;
	return 0;
}

/* Trial evaluations need the fitted residuals. Construct the reduced
 * Jacobian only when the solver requests derivatives at an accepted point. */
static int a4sqp_lsq_projection_jacobian(struct A4SqpLsqProjectionCtx *ctx){
	const struct A4SqpLsqProblem *full = ctx->full;
	int32 row,i,j;
	if(ctx->jac_valid){
		return 0;
	}
	memset(ctx->free_jacobian,0,
		sizeof(real64) * (size_t)full->n_res * (size_t)ctx->n_free);
	for(row = 0; row < full->n_res; ++row){
		int32 nnz = 0;
		if(full->eval_jacobian_row(
			full->userdata,
			row,
			full->n_var,
			ctx->jac_columns,
			ctx->jac_values,
			&nnz
		)){
			return 1;
		}
		if(nnz < 0 || nnz > full->n_var){
			return 1;
		}
		for(i = 0; i < nnz; ++i){
			int32 full_col = ctx->jac_columns[i];
			int32 free_col;
			if(full_col < 0 || full_col >= full->n_var){
				return 1;
			}
			free_col = ctx->full_to_free[full_col];
			if(free_col >= 0){
				ctx->free_jacobian[(size_t)row * (size_t)ctx->n_free + (size_t)free_col] =
					ctx->jac_values[i];
			}
		}
	}
	for(i = 0; i < ctx->n_free; ++i){
		for(row = 0; row < full->n_res; ++row){
			real64 weight = a4sqp_lsq_weight(full,row);
			if(weight < 0.0 || !isfinite(weight)){
				return 1;
			}
			ctx->weighted_rhs[row] = sqrt(weight)
				* ctx->free_jacobian[(size_t)row * (size_t)ctx->n_free + (size_t)i];
		}
		if(a4sqp_lsq_apply_qr(
			full->n_res,
			ctx->n_linear,
			ctx->weighted_matrix,
			ctx->reflectors,ctx->diagonal,ctx->perm,
			ctx->weighted_rhs,
			ctx->projection_coeff + (size_t)i * (size_t)ctx->n_linear
		)){
			return 1;
		}
		for(j = 0; j < ctx->n_linear; ++j){
			ctx->projection_coeff[(size_t)i * (size_t)ctx->n_linear + (size_t)j] /=
				ctx->linear_col_scale[j];
		}
	}
	for(row = 0; row < full->n_res; ++row){
		int32 free_col;
		for(free_col = 0; free_col < ctx->n_free; ++free_col){
			real64 correction = 0.0;
			for(i = 0; i < ctx->n_linear; ++i){
				correction += ctx->linear_matrix[(size_t)row * (size_t)ctx->n_linear + (size_t)i]
					* ctx->projection_coeff[(size_t)free_col * (size_t)ctx->n_linear + (size_t)i];
			}
			ctx->free_jacobian[(size_t)row * (size_t)ctx->n_free + (size_t)free_col] -= correction;
		}
	}
	ctx->jac_valid = 1;
	return 0;
}

static int a4sqp_lsq_projected_eval_residuals(void *userdata, const real64 *z, real64 *residuals){
	struct A4SqpLsqProjectionCtx *ctx = (struct A4SqpLsqProjectionCtx *)userdata;
	if(ctx == NULL || residuals == NULL || a4sqp_lsq_projection_ensure(ctx,z)){
		return 1;
	}
	memcpy(residuals,ctx->residuals,sizeof(real64) * (size_t)ctx->full->n_res);
	return 0;
}

static int a4sqp_lsq_projected_eval_jacobian_row(
	void *userdata,
	int32 row,
	int32 capacity,
	int32 *columns,
	real64 *values,
	int32 *nnz
){
	struct A4SqpLsqProjectionCtx *ctx = (struct A4SqpLsqProjectionCtx *)userdata;
	int32 count = 0;
	int32 i;
	if(ctx == NULL || ctx->full == NULL || nnz == NULL || capacity < 0){
		return 1;
	}
	*nnz = 0;
	if(!ctx->cache_valid || row < 0 || row >= ctx->full->n_res || a4sqp_lsq_projection_jacobian(ctx)){
		return 1;
	}
	for(i = 0; i < ctx->n_free; ++i){
		real64 value = ctx->free_jacobian[(size_t)row * (size_t)ctx->n_free + (size_t)i];
		if(value == 0.0){
			continue;
		}
		if(count >= capacity){
			return 1;
		}
		columns[count] = i;
		values[count] = value;
		count++;
	}
	*nnz = count;
	return 0;
}

static int a4sqp_lsq_projected_progress(void *userdata, const struct A4SqpLsqIteration *iteration){
	struct A4SqpLsqProjectionCtx *ctx = (struct A4SqpLsqProjectionCtx *)userdata;
	if(ctx == NULL || ctx->full == NULL || ctx->full->progress == NULL){
		return 0;
	}
	return ctx->full->progress(ctx->full->userdata,iteration);
}

static int a4sqp_lsq_build_qr_system(
	const struct A4SqpLsqProblem *problem, struct A4SqpLsqWorkspace *w
){
	const int32 m = w->m, n = w->n;
	int32 row;
	memset(w->qr_matrix,0,sizeof(real64) * (size_t)m * (size_t)n);
	for(row = 0; row < m; ++row){
		int32 nnz = 0;
		int32 i;
		int has_free_derivative = 0;
		real64 weight = a4sqp_lsq_weight(problem,row);
		real64 sqrt_weight;
		if(weight < 0.0 || !isfinite(weight)){
			return 1;
		}
		sqrt_weight = sqrt(weight);
		if(problem->eval_jacobian_row(problem->userdata,row,n,w->columns,w->values,&nnz)){
			return 1;
		}
		if(nnz < 0 || nnz > n){
			return 1;
		}
		for(i = 0; i < nnz; ++i){
			int32 col = w->columns[i];
			if(col < 0 || col >= n){
				return 1;
			}
			if(w->scale[col] == 0 || w->values[i] == 0)continue;
			has_free_derivative = 1;
			w->qr_matrix[(size_t)row * (size_t)n + (size_t)col] += sqrt_weight * w->values[i] / w->scale[col];
		}
		/* A constant term in the linearised fit cannot affect the step.
		 * Rotating a large such residual into the RHS loses precision. */
		w->qr_rhs[row] = has_free_derivative ? -sqrt_weight * w->r[row] : 0;
	}
	return 0;
}

static void a4sqp_lsq_defaults(struct A4SqpLsqOptions *dst, const struct A4SqpLsqOptions *src){
	memset(dst,0,sizeof(*dst));
	if(src != NULL){
		*dst = *src;
	}
	if(
		dst->linear_solver != A4SQP_LSQ_LINEAR_NORMAL
		&& dst->linear_solver != A4SQP_LSQ_LINEAR_DENSE_QR
	){
		dst->linear_solver = A4SQP_LSQ_LINEAR_DENSE_QR;
	}
	if(dst->max_iter <= 0){
		dst->max_iter = 50;
	}
	if(dst->max_backtrack <= 0){
		dst->max_backtrack = 20;
	}
	if(
		dst->damping_update != A4SQP_LSQ_DAMPING_NIELSEN
		&& dst->damping_update != A4SQP_LSQ_DAMPING_MINPACK
		&& dst->damping_update != A4SQP_LSQ_DAMPING_BOLD
		&& dst->damping_update != A4SQP_LSQ_DAMPING_TRUST
	){
		dst->damping_update = A4SQP_LSQ_DAMPING_NIELSEN;
	}
	if(dst->grad_tol <= 0.0){
		dst->grad_tol = 1e-7;
	}
	if(dst->step_tol <= 0.0){
		dst->step_tol = 1e-8;
	}
	if(dst->lambda_init <= 0.0){
		dst->lambda_init = dst->mode == A4SQP_LSQ_MODE_LM ? 1e-3 : 0.0;
	}
	if(dst->lambda_min <= 0.0){
		dst->lambda_min = 1e-12;
	}
	if(dst->lambda_max <= 0.0){
		dst->lambda_max = 1e12;
	}
}

static void a4sqp_lsq_fill_stats(
	struct A4SqpLsqStats *stats,
	int iter,
	real64 objective,
	real64 grad_inf,
	real64 step_norm,
	real64 lambda,
	int accepted_steps
){
	if(stats == NULL){
		return;
	}
	stats->iterations = iter;
	stats->objective = objective;
	stats->grad_inf = grad_inf;
	stats->step_norm = step_norm;
	stats->lambda = lambda;
	stats->accepted_steps = accepted_steps;
}

/* Keep physical displacements for model agreement and progress reporting.
 * Test for stalls in SQP coordinates, and update the trust radius in the
 * diagonally scaled coordinates used by the linear solver. */
static int a4sqp_lsq_prepare_trial(const struct A4SqpLsqProblem *problem,
	struct A4SqpLsqWorkspace *w, const real64 *x, real64 alpha, real64 step_tol,
	real64 *step_norm, real64 *trust_norm
){
	real64 x2 = 0, step2 = 0, trust2 = 0, physical2 = 0;
	for(int32 i = 0; i < w->n; ++i){
		real64 lower = problem->x_lower ? problem->x_lower[i] : A4SQP_NO_LOWER_BOUND;
		real64 upper = problem->x_upper ? problem->x_upper[i] : A4SQP_NO_UPPER_BOUND;
		real64 d = w->scale[i] == 0 ? 0 : alpha * (w->step[i] / w->scale[i]);
		real64 proposed = x[i] + d;
		real64 trial = a4sqp_lsq_project_value(proposed,lower,upper);
		/* Subtracting nearly equal values introduces noise in the predicted
		 * reduction. Only reconstruct a clipped or unrepresentable step. */
		if(trial != proposed || trial == x[i])d = trial - x[i];
		w->x_trial[i] = trial;
		w->step[i] = d;
		real64 nominal = a4sqp_lsq_nominal(problem,i);
		real64 z = x[i] / nominal, dz = d / nominal, scaled = w->scale[i] * d;
		x2 += z * z;
		step2 += dz * dz;
		trust2 += scaled * scaled;
		physical2 += d * d;
	}
	*trust_norm = sqrt(trust2);
	*step_norm = sqrt(physical2);
	return sqrt(step2) <= fmin(step_tol,1e-12 * (1.0 + sqrt(x2)));
}

static enum A4SqpLsqStatus a4sqp_lsq_iterate_direct(
	const struct A4SqpLsqProblem *problem, const struct A4SqpLsqOptions *opt,
	real64 *x, struct A4SqpLsqStats *stats, struct A4SqpLsqWorkspace *w
){
	const int32 n = w->n;
	real64 obj;
	real64 grad_inf;
	real64 step_norm = 0.0;
	real64 lambda = opt->lambda_init;
	real64 trust_radius = 0.1;
	real64 roundoff_gradient = INFINITY;
	int accepted_steps = 0;
	int iter;
	int32 i;

	/* The initial point can itself be stationary outside the box. */
	for(i = 0; i < n; ++i){
		real64 lo = problem->x_lower ? problem->x_lower[i] : A4SQP_NO_LOWER_BOUND;
		real64 hi = problem->x_upper ? problem->x_upper[i] : A4SQP_NO_UPPER_BOUND;
		if(!(lo <= hi) || !isfinite(x[i]))return A4SQP_LSQ_INVALID_PROBLEM;
		x[i] = a4sqp_lsq_project_value(x[i],lo,hi);
	}
	if(problem->eval_residuals(problem->userdata,x,w->r)){
		a4sqp_lsq_fill_stats(stats,0,0.0,0.0,0.0,lambda,0);
		return A4SQP_LSQ_EVAL_ERROR;
	}
	obj = a4sqp_lsq_objective(problem,w->r);

	for(iter = 0; ; ++iter){
		int accepted = 0;
		int trial;
		real64 alpha = 1.0;
		real64 local_lambda = lambda;
		real64 scaled_step_norm = 0.0;

		if(!isfinite(obj) || a4sqp_lsq_build_normal_equations(problem,w)){
			a4sqp_lsq_fill_stats(stats,iter,obj,0.0,step_norm,lambda,accepted_steps);
			return A4SQP_LSQ_EVAL_ERROR;
		}
		grad_inf = a4sqp_lsq_stationarity_inf(problem,x,w->normal,w->gradient,opt->scaled_stationarity);
		if(opt->scaled_stationarity && grad_inf <= a4sqp_lsq_acceptable_grad_tol(opt)){
			/* A large Jacobian column can hide a significant gradient. The
			 * full test is cheap here and LM may still have steps to spare. */
			grad_inf = a4sqp_lsq_stationarity_inf(problem,x,NULL,w->gradient,0);
		}
		if(!isfinite(grad_inf)){
			a4sqp_lsq_fill_stats(stats,iter,obj,grad_inf,step_norm,lambda,accepted_steps);
			return A4SQP_LSQ_EVAL_ERROR;
		}
		/* Check every accepted point, including the last allowed step,
		 * before deciding whether we can afford another factorization. */
		if(grad_inf <= opt->grad_tol || iter >= opt->max_iter){
			a4sqp_lsq_fill_stats(stats,iter,obj,grad_inf,step_norm,lambda,accepted_steps);
			return grad_inf <= opt->grad_tol ? A4SQP_LSQ_SOLVED : A4SQP_LSQ_MAX_ITER;
		}
		/* Zero scale removes an active column from both linear solvers.
		 * Keep the original gradient and normal matrix for model agreement. */
		w->has_active = 0;
		for(i = 0; i < n; ++i){
			if(a4sqp_lsq_blocked(problem,x,i,w->gradient[i])){
				w->has_active = 1;
				w->scale[i] = w->rhs[i] = 0.0;
				continue;
			}
			w->scale[i] = a4sqp_lsq_column_scale(problem,w->normal,i);
			w->rhs[i] = -w->gradient[i] / w->scale[i];
		}
		if(opt->linear_solver == A4SQP_LSQ_LINEAR_DENSE_QR && a4sqp_lsq_build_qr_system(problem,w)){
			a4sqp_lsq_fill_stats(stats,iter,obj,0.0,step_norm,lambda,accepted_steps);
			return A4SQP_LSQ_EVAL_ERROR;
		}

		for(trial = 0; trial < opt->max_backtrack; ++trial){
			int step_failed;
			/* Solve the LM system in diagonally scaled coordinates; this is
			 * equivalent to damping by diag(J'J) but better conditioned. */
			if(a4sqp_lsq_uses_trust(opt)){
				step_failed = a4sqp_lsq_find_trust_lm_step(w,opt,trust_radius,&local_lambda,&scaled_step_norm);
			}else{
				step_failed = a4sqp_lsq_solve_scaled_lm_step(w,opt->linear_solver,local_lambda);
			}
			if(step_failed){
				if(opt->mode == A4SQP_LSQ_MODE_GAUSS && local_lambda <= 0.0){
					local_lambda = opt->lambda_min;
				}else{
					local_lambda *= 10.0;
					if(local_lambda <= 0.0){
						local_lambda = opt->lambda_min;
					}
				}
				if(local_lambda > opt->lambda_max){
					break;
				}
				continue;
			}
			int small = a4sqp_lsq_prepare_trial(problem,w,x,alpha,opt->step_tol,&step_norm,&scaled_step_norm);
			real64 predicted_reduction = a4sqp_lsq_quadratic_reduction(n,w->normal,w->gradient,w->step);
			real64 noise = (w->m + 2.0) * DBL_EPSILON * obj;
			/* A small step can still remove most of a small residual.
			 * After a rounding tie require gradient progress before
			 * evaluating another trial with no measurable reduction. */
			if(!(predicted_reduction > noise) && (small || (w->has_active && grad_inf >= roundoff_gradient))){
				a4sqp_lsq_fill_stats(stats,iter,obj,grad_inf,step_norm,local_lambda,accepted_steps);
				if(grad_inf <= a4sqp_lsq_acceptable_grad_tol(opt)){
					return A4SQP_LSQ_SOLVED;
				}
				return A4SQP_LSQ_MAX_ITER;
			}
			{
				real64 trial_obj = 0.0;
				real64 actual_reduction = 0.0;
				real64 rho = 0.0;
				int trial_eval_failed = problem->eval_residuals(problem->userdata,w->x_trial,w->r_trial);
				if(!trial_eval_failed){
					trial_obj = a4sqp_lsq_objective(problem,w->r_trial);
					actual_reduction = obj - trial_obj;
				}
				if(predicted_reduction > 0.0 && isfinite(predicted_reduction)){
					rho = actual_reduction / predicted_reduction;
				}
				/* Active bounds can leave a large irreducible sum of squares.
				 * If both reductions are below the rounding error of that sum,
				 * keep damping steady and require the projected gradient to
				 * improve before taking another such step. */
				int tied = w->has_active && predicted_reduction > 0.0
					&& predicted_reduction <= noise && fabs(actual_reduction) <= noise;
				if(!trial_eval_failed && isfinite(trial_obj) && (actual_reduction >= 0.0 || tied)){
					roundoff_gradient = tied ? grad_inf : INFINITY;
					memcpy(x,w->x_trial,sizeof(real64) * (size_t)n);
					memcpy(w->r,w->r_trial,sizeof(real64) * (size_t)w->m);
					obj = trial_obj;
					accepted = 1;
					accepted_steps++;
					if(opt->mode == A4SQP_LSQ_MODE_LM && !tied){
						if(opt->damping_update == A4SQP_LSQ_DAMPING_TRUST){
							lambda = local_lambda;
							if(rho < 0.25){
								trust_radius = 0.25 * scaled_step_norm;
								if(trust_radius < 1e-12){
									trust_radius = 1e-12;
								}
							}else if(rho > 0.75){
								real64 grown_radius = 2.0 * scaled_step_norm;
								if(grown_radius > trust_radius){
									trust_radius = grown_radius;
								}
							}
						}else if(opt->damping_update == A4SQP_LSQ_DAMPING_MINPACK){
							if(rho > 0.75){
								lambda = fmax(opt->lambda_min,local_lambda * 0.5);
							}else if(rho < 0.25){
								lambda = fmin(opt->lambda_max,local_lambda * 2.0);
							}else{
								lambda = local_lambda;
							}
						}else if(opt->damping_update == A4SQP_LSQ_DAMPING_BOLD){
							if(rho > 0.75){
								lambda = fmax(opt->lambda_min,local_lambda * 0.1);
							}else if(rho > 0.25){
								lambda = fmax(opt->lambda_min,local_lambda * 0.5);
							}else{
								lambda = fmin(opt->lambda_max,local_lambda * 2.0);
							}
						}else{
							/* Nielsen-style damping update from model agreement. */
							if(predicted_reduction > 0.0 && isfinite(rho) && rho > 0.0){
								real64 factor = 1.0 - pow(2.0 * rho - 1.0, 3.0);
								if(factor < 1.0 / 3.0){
									factor = 1.0 / 3.0;
								}else if(factor > 3.0){
									factor = 3.0;
								}
								lambda = fmax(opt->lambda_min,local_lambda * factor);
							}else{
								lambda = fmax(opt->lambda_min,local_lambda * 0.3);
							}
						}
					}else{
						lambda = local_lambda;
					}
					if(problem->progress != NULL){
						struct A4SqpLsqIteration progress;
						progress.iter = iter + 1;
						progress.objective = obj;
						progress.grad_inf = grad_inf;
						progress.step_norm = step_norm;
						progress.lambda = lambda;
						progress.alpha = alpha;
						progress.accepted = 1;
						if(problem->progress(problem->userdata,&progress)){
							a4sqp_lsq_fill_stats(stats,iter+1,obj,grad_inf,step_norm,lambda,accepted_steps);
							return A4SQP_LSQ_EVAL_ERROR;
						}
					}
					break;
				}
			}
			if(opt->mode == A4SQP_LSQ_MODE_LM){
				if(opt->damping_update == A4SQP_LSQ_DAMPING_TRUST){
					trust_radius *= 0.25;
					if(trust_radius <= 1e-12){
						break;
					}
				}else{
					local_lambda *= 10.0;
					if(local_lambda <= 0.0){
						local_lambda = opt->lambda_min;
					}
					if(local_lambda > opt->lambda_max){
						break;
					}
				}
			}else{
				alpha *= 0.5;
				if(alpha <= 1e-12){
					break;
				}
			}
		}
		if(!accepted){
			a4sqp_lsq_fill_stats(stats,iter,obj,grad_inf,step_norm,lambda,accepted_steps);
			return A4SQP_LSQ_LINEAR_ERROR;
		}
	}
}

static enum A4SqpLsqStatus a4sqp_lsq_solve_direct(
	const struct A4SqpLsqProblem *problem,
	const struct A4SqpLsqOptions *options,
	real64 *x,
	struct A4SqpLsqStats *stats
){
	if(problem == NULL || x == NULL || problem->n_var < 0 || problem->n_res <= 0
		|| problem->eval_residuals == NULL || problem->eval_jacobian_row == NULL
	){
		return A4SQP_LSQ_INVALID_PROBLEM;
	}
	struct A4SqpLsqOptions opt;
	a4sqp_lsq_defaults(&opt,options);
	if(problem->n_var == 0){
		a4sqp_lsq_fill_stats(stats,0,0.0,0.0,0.0,opt.lambda_init,0);
		return A4SQP_LSQ_SOLVED;
	}

	struct A4SqpLsqWorkspace workspace;
	enum A4SqpLsqStatus status = A4SQP_LSQ_INVALID_PROBLEM;
	if(!a4sqp_lsq_workspace_init(&workspace,problem->n_res,problem->n_var,&opt)){
		status = a4sqp_lsq_iterate_direct(problem,&opt,x,stats,&workspace);
	}
	a4sqp_lsq_workspace_destroy(&workspace);
	return status;
}

/* The envelope gradient is the free block of J'Wr at the conditional fit.
 * Retain all components for the stationarity test, including the fitted ones. */
static int a4sqp_lsq_projected_gradient(struct A4SqpLsqProjectionCtx *ctx,
	real64 *gradient, real64 *scale, real64 *norm
){
	const struct A4SqpLsqProblem *full = ctx->full;
	memset(gradient,0,(size_t)full->n_var * sizeof(*gradient));
	memset(scale,0,(size_t)ctx->n_free * sizeof(*scale));
	for(int row = 0; row < full->n_res; ++row){
		int nnz = 0;
		real64 w = a4sqp_lsq_weight(full,row);
		if(full->eval_jacobian_row(full->userdata,row,full->n_var,ctx->jac_columns,
			ctx->jac_values,&nnz) || nnz < 0 || nnz > full->n_var)return 1;
		for(int j = 0; j < nnz; ++j){
			int col = ctx->jac_columns[j];
			real64 val = ctx->jac_values[j];
			if(col < 0 || col >= full->n_var || !isfinite(val))return 1;
			gradient[col] += w * ctx->residuals[row] * val;
			int f = ctx->full_to_free[col];
			if(f >= 0)scale[f] += w * val * val;
		}
	}
	for(int i = 0; i < full->n_var; ++i){
		if(!isfinite(gradient[i]))return 1;
	}
	for(int j = 0; j < ctx->n_free; ++j){
		if(!isfinite(scale[j]))return 1;
		scale[j] = scale[j] > 0 ? sqrt(scale[j]) : 1;
	}
	*norm = a4sqp_lsq_stationarity_inf(full,ctx->full_x,NULL,gradient,0);
	return 0;
}

/* With B = sqrt(W) J_a and B D^-1 P = Q R from the conditional fit,
 * solve R' Y = P' D^-1 H_az. Then H_reduced = H_zz - Y' Y.
 * No inverse or normal-equations factorization of B is needed. */
static int a4sqp_lsq_reduced_hessian(struct A4SqpLsqProjectionCtx *ctx, int q,
	real64 *h, const real64 *scale, real64 *reduced
){
	const struct A4SqpLsqProblem *full = ctx->full;
	const int32 *linear = full->projection->linear_cols;
	int n = full->n_var, k = ctx->n_linear;
	if(full->eval_objective_hessian(full->userdata,ctx->full_x,h))return 1;
	for(int j = 0; j < q; ++j){
		real64 *y = ctx->projection_coeff + (size_t)j*k;
		for(int i = 0; i < k; ++i){
			int a = ctx->perm[i];
			real64 rhs = h[(size_t)ctx->free_cols[j]*n+linear[a]] / ctx->linear_col_scale[a];
			for(int l = 0; l < i; ++l)rhs -= ctx->weighted_matrix[(size_t)l*k+i] * y[l];
			y[i] = rhs / ctx->diagonal[i];
		}
		for(int i = 0; i <= j; ++i){
			const real64 *other = ctx->projection_coeff + (size_t)i*k;
			real64 value = h[(size_t)ctx->free_cols[j]*n+ctx->free_cols[i]];
			for(int a = 0; a < k; ++a)value -= other[a] * y[a];
			value = (value / scale[i]) / scale[j];
			if(!isfinite(value))return 1;
			reduced[(size_t)i*q+j] = reduced[(size_t)j*q+i] = value;
		}
	}
	return 0;
}

/* Try the exact Newton step first. Shift indefinite curvature in Jacobian
 * column-scaled coordinates until Cholesky gives a descent direction.
 * The full Hessian buffer can be reused after forming the Schur complement. */
static int a4sqp_lsq_newton_direction(const struct A4SqpLsqProjectionCtx *ctx,
	const real64 *model, const real64 *gradient, const real64 *scale,
	const struct A4SqpLsqOptions *opt, real64 *factor, real64 *step,
	real64 *shift, real64 *slope
){
	int q = ctx->n_free;
	*shift = 0;
	while(isfinite(*shift) && *shift <= opt->lambda_max){
		memcpy(factor,model,(size_t)q*q*sizeof(*factor));
		for(int j = 0; j < q; ++j){
			factor[(size_t)j*q+j] += *shift;
			step[j] = -gradient[ctx->free_cols[j]] / scale[j];
		}
		if(!a4sqp_core_solve_spd_cholesky(factor,step,q)){
			*slope = 0;
			for(int j = 0; j < q; ++j){
				step[j] /= scale[j];
				*slope += gradient[ctx->free_cols[j]] * step[j];
			}
			if(isfinite(*slope) && *slope < 0)return 0;
		}
		*shift = *shift > 0 ? 10 * (*shift) : fmax(opt->lambda_min,1e-6);
	}
	return 1;
}

static enum A4SqpLsqStatus a4sqp_lsq_projected_newton(struct A4SqpLsqProjectionCtx *ctx,
	const struct A4SqpLsqOptions *options, real64 *z, struct A4SqpLsqStats *stats
){
	const int n = ctx->full->n_var, q = ctx->n_free;
	const int m = ctx->full->n_res;
	struct A4SqpLsqOptions opt;
	a4sqp_lsq_defaults(&opt,options);
	real64 *h = A4SQP_NEW_ARRAY(real64,(size_t)n*n);
	real64 *model = A4SQP_NEW_ARRAY(real64,(size_t)q*q);
	real64 *gradient = A4SQP_NEW_ARRAY(real64,n);
	real64 *scale = A4SQP_NEW_ARRAY(real64,q);
	real64 *step = A4SQP_NEW_ARRAY(real64,q);
	real64 *trial = A4SQP_NEW_ARRAY(real64,q);
	real64 *base_residuals = A4SQP_NEW_ARRAY(real64,m);
	real64 obj = INFINITY, grad_inf = INFINITY, step_norm = 0, shift = 0, alpha = 1;
	int iter = 0, accepted = 0;
	enum A4SqpLsqStatus status = A4SQP_LSQ_EVAL_ERROR;
	if(!h || !model || !gradient || !scale || !step || !trial || !base_residuals)goto done;
	for(;;){
		if(a4sqp_lsq_projection_ensure(ctx,z))break;
		obj = a4sqp_lsq_objective(ctx->full,ctx->residuals);
		if(!isfinite(obj) || a4sqp_lsq_projected_gradient(ctx,gradient,scale,&grad_inf))break;
		if(accepted && ctx->full->progress){
			struct A4SqpLsqIteration progress = {iter,obj,grad_inf,step_norm,shift,alpha,1};
			if(ctx->full->progress(ctx->full->userdata,&progress))break;
		}
		if(grad_inf <= opt.grad_tol){
			status = A4SQP_LSQ_SOLVED;
			break;
		}
		if(iter >= opt.max_iter){
			status = A4SQP_LSQ_MAX_ITER;
			break;
		}
		if(a4sqp_lsq_reduced_hessian(ctx,q,h,scale,model))break;
		real64 slope;
		if(a4sqp_lsq_newton_direction(ctx,model,gradient,scale,&opt,h,step,&shift,&slope)){
			status = A4SQP_LSQ_LINEAR_ERROR;
			break;
		}
		alpha = 1;
		int took_step = 0, valid_trial = 0;
		memcpy(base_residuals,ctx->residuals,(size_t)m*sizeof(*base_residuals));
		iter++;
		for(int bt = 0; bt < opt.max_backtrack; ++bt, alpha *= 0.5){
			for(int j = 0; j < q; ++j)trial[j] = z[j] + alpha*step[j];
			if(!memcmp(z,trial,(size_t)q*sizeof(*z))){
				valid_trial = 1;
				break;
			}
			if(a4sqp_lsq_projection_ensure(ctx,trial))continue;
			real64 next = a4sqp_lsq_objective(ctx->full,ctx->residuals);
			if(!isfinite(next))continue;
			valid_trial = 1;
			/* Difference the squared residuals row by row. Two rounded
			 * objective totals can coincide even for a good Newton step. */
			real64 change = 0;
			for(int row = 0; row < m; ++row){
				real64 r = base_residuals[row], t = ctx->residuals[row];
				change += a4sqp_lsq_weight(ctx->full,row) * (t-r) * (0.5*t+0.5*r);
			}
			if(!isfinite(change) || change >= 0 || change > 1e-4*alpha*slope)continue;
			memcpy(z,trial,(size_t)q*sizeof(*z));
			step_norm = alpha*a4sqp_lsq_norm2(q,step);
			obj = next;
			took_step = 1;
			accepted++;
			break;
		}
		if(!took_step){
			if(!valid_trial)break;
			status = grad_inf <= a4sqp_lsq_acceptable_grad_tol(&opt)
				? A4SQP_LSQ_SOLVED : A4SQP_LSQ_LINEAR_ERROR;
			break;
		}
	}
done:
	a4sqp_lsq_fill_stats(stats,iter,obj,grad_inf,step_norm,shift,accepted);
	A4SQP_FREE(base_residuals);
	A4SQP_FREE(trial);
	A4SQP_FREE(step);
	A4SQP_FREE(scale);
	A4SQP_FREE(gradient);
	A4SQP_FREE(model);
	A4SQP_FREE(h);
	return status;
}

static enum A4SqpLsqStatus a4sqp_lsq_solve_projected(
	const struct A4SqpLsqProblem *problem,
	const struct A4SqpLsqOptions *options,
	real64 *x,
	struct A4SqpLsqStats *stats
){
	const struct A4SqpLsqProjection *projection;
	struct A4SqpLsqProjectionCtx ctx;
	struct A4SqpLsqProblem reduced;
	real64 *z = NULL;
	real64 *z_lower = NULL;
	real64 *z_upper = NULL;
	real64 *z_scale = NULL;
	int32 *is_linear = NULL;
	enum A4SqpLsqStatus status;
	int32 i;
	int32 j;
	int32 n_free = 0;
	int newton = options && options->mode == A4SQP_LSQ_MODE_PROJECTED_NEWTON;

	if(problem == NULL || problem->projection == NULL || x == NULL){
		return A4SQP_LSQ_INVALID_PROBLEM;
	}
	projection = problem->projection;
	if(projection->n_linear <= 0 || projection->linear_cols == NULL
		|| projection->eval_affine_model == NULL
		|| projection->n_linear >= problem->n_var
		|| problem->n_res < projection->n_linear){
		return A4SQP_LSQ_INVALID_PROBLEM;
	}

	memset(&ctx,0,sizeof(ctx));
	memset(&reduced,0,sizeof(reduced));

	is_linear = A4SQP_NEW_ARRAY(int32,problem->n_var);
	ctx.full_to_free = A4SQP_NEW_ARRAY(int32,problem->n_var);
	if(is_linear == NULL || ctx.full_to_free == NULL){
		status = A4SQP_LSQ_EVAL_ERROR;
		goto cleanup;
	}
	for(i = 0; i < problem->n_var; ++i){
		is_linear[i] = 0;
		ctx.full_to_free[i] = -1;
	}
	for(i = 0; i < projection->n_linear; ++i){
		int32 col = projection->linear_cols[i];
		if(col < 0 || col >= problem->n_var || is_linear[col]){
			status = A4SQP_LSQ_INVALID_PROBLEM;
			goto cleanup;
		}
		if(a4sqp_lsq_bounded(problem->x_lower,problem->x_upper,col)){
			status = A4SQP_LSQ_INVALID_PROBLEM;
			goto cleanup;
		}
		is_linear[col] = 1;
	}
	for(i = 0; i < problem->n_var; ++i){
		if(!is_linear[i]){
			n_free++;
		}
	}
	if(n_free <= 0){
		status = A4SQP_LSQ_INVALID_PROBLEM;
		goto cleanup;
	}

	ctx.free_cols = A4SQP_NEW_ARRAY(int32,n_free);
	z = A4SQP_NEW_ARRAY(real64,n_free);
	z_lower = A4SQP_NEW_ARRAY(real64,n_free);
	z_upper = A4SQP_NEW_ARRAY(real64,n_free);
	if(problem->x_scale)z_scale = A4SQP_NEW_ARRAY(real64,n_free);
	ctx.full_x = A4SQP_NEW_ARRAY(real64,problem->n_var);
	ctx.z_cache = A4SQP_NEW_ARRAY(real64,n_free);
	ctx.offset = A4SQP_NEW_ARRAY(real64,problem->n_res);
	ctx.linear_matrix = A4SQP_NEW_ARRAY(real64,(size_t)problem->n_res * (size_t)projection->n_linear);
	ctx.weighted_matrix = A4SQP_NEW_ARRAY(real64,(size_t)problem->n_res * (size_t)projection->n_linear);
	ctx.reflectors = A4SQP_NEW_ARRAY(real64,projection->n_linear);
	ctx.diagonal = A4SQP_NEW_ARRAY(real64,projection->n_linear);
	ctx.perm = A4SQP_NEW_ARRAY(int32,projection->n_linear);
	ctx.weighted_rhs = A4SQP_NEW_ARRAY(real64,problem->n_res);
	ctx.linear_col_scale = A4SQP_NEW_ARRAY(real64,projection->n_linear);
	ctx.linear_values = A4SQP_NEW_ARRAY(real64,projection->n_linear);
	ctx.residuals = A4SQP_NEW_ARRAY(real64,problem->n_res);
	if(!newton)ctx.free_jacobian = A4SQP_NEW_ARRAY(real64,(size_t)problem->n_res * (size_t)n_free);
	ctx.projection_coeff = A4SQP_NEW_ARRAY(real64,(size_t)n_free * (size_t)projection->n_linear);
	ctx.jac_columns = A4SQP_NEW_ARRAY(int32,problem->n_var);
	ctx.jac_values = A4SQP_NEW_ARRAY(real64,problem->n_var);
	if(ctx.free_cols == NULL || z == NULL || z_lower == NULL || z_upper == NULL
		|| (problem->x_scale && !z_scale)
		|| ctx.full_x == NULL || ctx.z_cache == NULL || ctx.offset == NULL
		|| ctx.linear_matrix == NULL || ctx.reflectors == NULL || ctx.diagonal == NULL || ctx.perm == NULL
		|| ctx.weighted_matrix == NULL
		|| ctx.weighted_rhs == NULL || ctx.linear_col_scale == NULL
		|| ctx.linear_values == NULL || ctx.residuals == NULL
		|| (!newton && ctx.free_jacobian == NULL) || ctx.projection_coeff == NULL
		|| ctx.jac_columns == NULL || ctx.jac_values == NULL){
		status = A4SQP_LSQ_EVAL_ERROR;
		goto cleanup;
	}

	memcpy(ctx.full_x,x,sizeof(real64) * (size_t)problem->n_var);
	j = 0;
	for(i = 0; i < problem->n_var; ++i){
		if(is_linear[i]){
			continue;
		}
		ctx.free_cols[j] = i;
		ctx.full_to_free[i] = j;
		z[j] = x[i];
		z_lower[j] = problem->x_lower != NULL ? problem->x_lower[i] : A4SQP_NO_LOWER_BOUND;
		z_upper[j] = problem->x_upper != NULL ? problem->x_upper[i] : A4SQP_NO_UPPER_BOUND;
		if(z_scale)z_scale[j] = problem->x_scale[i];
		j++;
	}

	ctx.full = problem;
	ctx.n_free = n_free;
	ctx.n_linear = projection->n_linear;
	ctx.cache_valid = 0;

	reduced.n_var = n_free;
	reduced.n_res = problem->n_res;
	reduced.weights = problem->weights;
	reduced.x_lower = z_lower;
	reduced.x_upper = z_upper;
	reduced.x_scale = z_scale;
	reduced.userdata = &ctx;
	reduced.eval_residuals = a4sqp_lsq_projected_eval_residuals;
	reduced.eval_jacobian_row = a4sqp_lsq_projected_eval_jacobian_row;
	reduced.progress = problem->progress != NULL ? a4sqp_lsq_projected_progress : NULL;
	reduced.projection = NULL;

	if(newton && a4sqp_lsq_projection_ensure(&ctx,z)){
		/* No fitted point to restore. A failed initial fit may be costly. */
		a4sqp_lsq_fill_stats(stats,0,INFINITY,INFINITY,0,0,0);
		status = A4SQP_LSQ_EVAL_ERROR;
		goto cleanup;
	}
	status = newton ? a4sqp_lsq_projected_newton(&ctx,options,z,stats)
		: a4sqp_lsq_solve_direct(&reduced,options,z,stats);
	if(a4sqp_lsq_projection_ensure(&ctx,z)){
		if(status == A4SQP_LSQ_SOLVED || status == A4SQP_LSQ_MAX_ITER){
			status = A4SQP_LSQ_EVAL_ERROR;
		}
	}else{
		memcpy(x,ctx.full_x,sizeof(real64) * (size_t)problem->n_var);
	}

cleanup:
	A4SQP_FREE(is_linear);
	A4SQP_FREE(ctx.full_to_free);
	A4SQP_FREE(ctx.free_cols);
	A4SQP_FREE(z);
	A4SQP_FREE(z_lower);
	A4SQP_FREE(z_upper);
	A4SQP_FREE(z_scale);
	A4SQP_FREE(ctx.full_x);
	A4SQP_FREE(ctx.z_cache);
	A4SQP_FREE(ctx.offset);
	A4SQP_FREE(ctx.linear_matrix);
	A4SQP_FREE(ctx.weighted_matrix);
	A4SQP_FREE(ctx.reflectors);
	A4SQP_FREE(ctx.diagonal);
	A4SQP_FREE(ctx.perm);
	A4SQP_FREE(ctx.weighted_rhs);
	A4SQP_FREE(ctx.linear_col_scale);
	A4SQP_FREE(ctx.linear_values);
	A4SQP_FREE(ctx.residuals);
	A4SQP_FREE(ctx.free_jacobian);
	A4SQP_FREE(ctx.projection_coeff);
	A4SQP_FREE(ctx.jac_columns);
	A4SQP_FREE(ctx.jac_values);
	return status;
}

enum A4SqpLsqStatus a4sqp_lsq_solve(
	const struct A4SqpLsqProblem *input,
	const struct A4SqpLsqOptions *options,
	real64 *x,
	struct A4SqpLsqStats *stats
){
	if(!input)return A4SQP_LSQ_INVALID_PROBLEM;
	/* Callbacks can access the caller's descriptor through userdata. Keep
	 * the dimensions and callbacks used to size this solve's workspaces. */
	struct A4SqpLsqProblem snapshot = *input;
	struct A4SqpLsqProjection projection;
	if(input->projection){
		projection = *input->projection;
		snapshot.projection = &projection;
	}
	const struct A4SqpLsqProblem *problem = &snapshot;
	if(!a4sqp_dense_square_fits(problem->n_var))return A4SQP_LSQ_INVALID_PROBLEM;
	if(problem->x_scale){
		for(int32 i = 0; i < problem->n_var; ++i){
			if(!isfinite(problem->x_scale[i]) || problem->x_scale[i] <= 0.0)
				return A4SQP_LSQ_INVALID_PROBLEM;
		}
	}
	if(problem->projection && problem->projection->n_linear > 0){
		if(problem->n_var <= 0 || problem->n_res <= 0
			|| (size_t)problem->n_res > SIZE_MAX / sizeof(real64) / (size_t)problem->n_var)
			return A4SQP_LSQ_INVALID_PROBLEM;
	}
	if(options && a4sqp_lsq_requires_projection(options->mode)){
		if(!x || !problem->projection || problem->projection->n_linear <= 0
			|| !problem->eval_objective_hessian || !problem->eval_residuals || !problem->eval_jacobian_row)
			return A4SQP_LSQ_INVALID_PROBLEM;
		if(a4sqp_lsq_first_bound(problem->n_var,problem->x_lower,problem->x_upper) >= 0)
			return A4SQP_LSQ_INVALID_PROBLEM;
	}
	enum A4SqpLsqStatus status;
	if(options && options->mode == A4SQP_LSQ_MODE_CONTINUATION){
#ifdef A4SQP_WITH_LAPACK
		struct A4SqpLsqOptions opt;
		struct A4SqpLsqStats local = {0};
		a4sqp_lsq_defaults(&opt,options);
		status = a4sqp_lsq_continuation(problem,&opt,x,stats ? stats : &local);
#else
		return A4SQP_LSQ_INVALID_PROBLEM;
#endif
	}else if(problem->projection && problem->projection->n_linear > 0){
		status = a4sqp_lsq_solve_projected(problem,options,x,stats);
	}else{
		status = a4sqp_lsq_solve_direct(problem,options,x,stats);
	}
	/* Stationarity alone cannot certify feasibility. Check all physical
	 * variables after reconstructing any projected block, including for
	 * points that may be retained as improved SQP starts. */
	if(status == A4SQP_LSQ_SOLVED || a4sqp_lsq_stalled(status)){
		for(int32 i = 0; i < problem->n_var; ++i){
			if(!isfinite(x[i]))return A4SQP_LSQ_EVAL_ERROR;
			if((problem->x_lower && !(x[i] >= problem->x_lower[i]))
				|| (problem->x_upper && !(x[i] <= problem->x_upper[i])))
				return A4SQP_LSQ_BOUND_VIOLATION;
		}
	}
	return status;
}

/* Discovery can rebuild an adapter's residual view. From this point on,
 * evaluate only a validated projection, or leave the LM endpoint alone. */
static int a4sqp_lsq_auto_retry(
	struct A4SqpLsqProblem problem, struct A4SqpLsqOptions opt, const real64 *start,
	real64 *x, A4SqpLsqDiscover discover, A4SqpLsqCheckGradient check_gradient,
	struct A4SqpLsqResult *result
){
	int budget = result->plan.budget;
	int used = result->stats.iterations;
	if(!a4sqp_lsq_stalled(result->status) || used >= budget)return 0;
	result->lm_iterations = used;
	struct A4SqpLsqProjection projection = {0};
	int found = discover(problem.userdata,start,used,budget-used,&projection);
	if(found <= 0)return found;
	real64 *trial = A4SQP_NEW_ARRAY(real64,problem.n_var);
	if(!trial)return 0;
	memcpy(trial,start,(size_t)problem.n_var * sizeof(*trial));
	problem.projection = &projection;
	result->continuation_attempted = 1;
	result->continuation_status = a4sqp_lsq_retry_continuation(&problem,opt,budget,
		trial,x,&result->status,&result->stats,check_gradient);
	result->gradient_checked = result->status == A4SQP_LSQ_SOLVED;
	/* Only an actual AUTO retry shares its iteration budget with SQP. */
	result->remaining -= result->stats.iterations;
	A4SQP_FREE(trial);
	return 0;
}

enum A4SqpLsqOutcome a4sqp_lsq_presolve(
	const struct A4SqpLsqProblem *input, const struct A4SqpLsqSettings *settings,
	real64 *x, A4SqpLsqDiscover discover, A4SqpLsqCheckGradient check_gradient,
	struct A4SqpLsqResult *result
){
	if(!result)return A4SQP_LSQ_HANDOFF;
	*result = (struct A4SqpLsqResult){.status=A4SQP_LSQ_INVALID_PROBLEM};
	if(!settings)return A4SQP_LSQ_HANDOFF;
	result->remaining = settings->sqp_limit;
	if(!input || !x || input->n_var <= 0 || input->n_res <= 0 || !a4sqp_dense_square_fits(input->n_var)
		|| (settings->mode_name && !strcmp(settings->mode_name,"OFF"))
		|| (input->projection && !check_gradient))return A4SQP_LSQ_HANDOFF;
	struct A4SqpLsqProblem problem = *input;
	struct A4SqpLsqOptions opt;
	a4sqp_lsq_defaults(&opt,&settings->options);
	result->plan = a4sqp_lsq_plan(&problem,settings->hessian,settings->automatic,
		discover && check_gradient && opt.linear_solver == A4SQP_LSQ_LINEAR_DENSE_QR,
		settings->sqp_limit,settings->options.max_iter);
	opt.max_iter = result->plan.first_limit;
	real64 *start = A4SQP_NEW_ARRAY(real64,problem.n_var);
	if(!start)return A4SQP_LSQ_HANDOFF;
	size_t bytes = (size_t)problem.n_var * sizeof(*start);
	memcpy(start,x,bytes);
	struct A4SqpLsqStats *stats = &result->stats;
	result->status = a4sqp_lsq_solve(&problem,&opt,x,stats);
	if(problem.projection && opt.mode != A4SQP_LSQ_MODE_CONTINUATION
		&& result->status == A4SQP_LSQ_EVAL_ERROR && stats->iterations == 0){
		/* A conditional fit can be singular at the initial point. Keep the
		 * residual formulation and try again without eliminating variables. */
		result->affine_fallback = 1;
		problem.projection = NULL;
		if(opt.mode == A4SQP_LSQ_MODE_PROJECTED_NEWTON)opt.mode = A4SQP_LSQ_MODE_LM;
		memcpy(x,start,bytes);
		*stats = (struct A4SqpLsqStats){0};
		result->status = a4sqp_lsq_solve(&problem,&opt,x,stats);
	}
	if(check_gradient && result->status == A4SQP_LSQ_SOLVED){
		/* Reduced or column-normalised gradients can hide a large component
		 * of the original objective gradient in the SQP coordinates. */
		stats->grad_inf = check_gradient(problem.userdata,x);
		result->status = a4sqp_lsq_gradient_status(&opt,stats->grad_inf);
		result->gradient_checked = result->status == A4SQP_LSQ_SOLVED;
	}
	enum A4SqpLsqOutcome outcome = A4SQP_LSQ_HANDOFF;
	if(result->plan.discover && a4sqp_lsq_auto_retry(problem,opt,start,x,discover,check_gradient,result) < 0){
		outcome = A4SQP_LSQ_DISCOVERY_ERROR;
	}else if(result->status == A4SQP_LSQ_SOLVED){
		outcome = stats->grad_inf <= opt.grad_tol ? A4SQP_LSQ_STRICT : A4SQP_LSQ_ACCEPTABLE;
	}else if(result->remaining <= 0){
		outcome = A4SQP_LSQ_LIMIT;
	}else if(settings->keep_improved && a4sqp_lsq_stalled(result->status)
			&& isfinite(stats->objective) && memcmp(start,x,bytes) != 0){
		result->handoff_improved = 1;
	}else{
		memcpy(x,start,bytes);
	}
	A4SQP_FREE(start);
	return outcome;
}
