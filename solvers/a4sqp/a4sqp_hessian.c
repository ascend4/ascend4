/*
 * Shared Hessian utilities for A4SQP frontends.
 */

#define ASC_BUILDING_INTERFACE

#include "a4sqp_hessian.h"

#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

const char *a4sqp_resolve_hessian(const char *requested, int available){
	if(!requested)return NULL;
	if(strcmp(requested,"limited-memory")==0)return "BFGS";
	if(strcmp(requested,"AUTO")==0)return available ? "EXACT_LAGRANGIAN" : "BFGS";
	if(strcmp(requested,"exact")==0)requested = "EXACT_LAGRANGIAN";
	if(!available && (!strcmp(requested,"EXACT_OBJ") || !strcmp(requested,"EXACT_LAGRANGIAN")))return NULL;
	return requested;
}

struct A4SqpHessianBuild {
	int32 n;
	real64 coeff;
	real64 *lower;
	int32 nnz;
	const int32 *positions;
};

int32 a4sqp_hessian_lower_triangle_nnz(int32 n){
	if(n < 0) return -1;
	int64_t count = (int64_t)n * ((int64_t)n + 1) / 2;
	return count > INT_MAX ? -1 : (int32)count;
}

int a4sqp_hessian_lower_triangle_structure(
	int32 n,
	int32 *irow,
	int32 *jcol
){
	int32 row;
	int32 col;
	int32 pos = 0;
	int32 nnz = a4sqp_hessian_lower_triangle_nnz(n);
	if(nnz < 0 || (size_t)nnz > SIZE_MAX / sizeof(*irow)){
		return 1;
	}
	if(n > 0 && (irow == NULL || jcol == NULL)){
		return 1;
	}
	for(col = 0; col < n; ++col){
		for(row = col; row < n; ++row){
			irow[pos] = row;
			jcol[pos] = col;
			++pos;
		}
	}
	return 0;
}

static int a4sqp_hessian_build_entry(void *ctx, int32 row, int32 col, real64 value){
	struct A4SqpHessianBuild *build = (struct A4SqpHessianBuild *)ctx;
	real64 weighted;
	if(
		build == NULL
		|| build->lower == NULL
		|| row < 0
		|| col < 0
		|| row >= build->n
		|| col >= build->n
		|| !isfinite(value)
	){
		return 0;
	}
	weighted = build->coeff * value;
	if(!isfinite(weighted) || fabs(weighted) <= 1e-18){
		return 0;
	}
	/* Packed columns have lengths n, n-1, ... . Both orientations
	 * contribute to the same location in the caller's lower triangle. */
	int32 first = row < col ? row : col;
	int32 last = row < col ? col : row;
	int32 pos = a4sqp_hessian_position(build->n,last,first);
	if(build->positions){
		int32 lo = 0, hi = build->nnz;
		while(lo < hi){
			int32 mid = lo + (hi-lo)/2;
			if(build->positions[mid] < pos)lo = mid+1;
			else hi = mid;
		}
		/* A missing nonzero invalidates this evaluation. Never silently
		 * discard curvature if the structure disagrees with AD. */
		if(lo == build->nnz || build->positions[lo] != pos)return 1;
		pos = lo;
	}
	build->lower[pos] += weighted;
	return 0;
}

int a4sqp_hessian_build_dense_lower_from_relations(
	int32 n,
	int32 m,
	real64 obj_factor,
	const real64 *lambda,
	A4SqpRelationHessianEvalFn eval_relation_hessian,
	void *ctx,
	real64 *values
){
	return a4sqp_hessian_build_lower_from_relations(n,m,obj_factor,lambda,
		eval_relation_hessian,ctx,a4sqp_hessian_lower_triangle_nnz(n),NULL,values);
}

int a4sqp_hessian_build_lower_from_relations(
	int32 n, int32 m, real64 obj_factor, const real64 *lambda,
	A4SqpRelationHessianEvalFn eval_relation_hessian, void *ctx,
	int32 nnz, const int32 *positions, real64 *values
){
	struct A4SqpHessianBuild build;
	int32 rel;
	int status = 0;
	int32 full = a4sqp_hessian_lower_triangle_nnz(n);
	if(nnz < 0 || nnz > full || (!positions && nnz != full)
		|| (size_t)nnz > SIZE_MAX / sizeof(*values)
		|| m < 0 || eval_relation_hessian == NULL || (n > 0 && values == NULL)){
		return 1;
	}
	if(nnz)memset(values,0,(size_t)nnz * sizeof(*values));
	build.n = n;
	build.lower = values;
	build.nnz = nnz;
	build.positions = positions;
	if(isfinite(obj_factor) && fabs(obj_factor) > 1e-18){
		build.coeff = obj_factor;
		status = eval_relation_hessian(ctx,-1,&build,a4sqp_hessian_build_entry);
	}
	if(!status && lambda != NULL){
		for(rel = 0; rel < m; ++rel){
			if(isfinite(lambda[rel]) && fabs(lambda[rel]) > 1e-18){
				build.coeff = lambda[rel];
				status = eval_relation_hessian(ctx,rel,&build,a4sqp_hessian_build_entry);
				if(status){
					break;
				}
			}
		}
	}
	return status;
}

/* In-place Cholesky, row i stores H(i,i), H(i,i-1), ... . The factor
 * stays in the same band; keep increasing k order as in the dense test. */
int a4sqp_hessian_factor_band(real64 *band, int32 n, int32 width, real64 floor){
	for(int32 i = 0; i < n; ++i){
		int32 first = i >= width ? i-width+1 : 0;
		real64 *li = band + (size_t)i*width;
		for(int32 j = first; j <= i; ++j){
			const real64 *lj = band + (size_t)j*width;
			real64 sum = li[i-j];
			for(int32 k = first; k < j; ++k)sum -= li[i-k] * lj[j-k];
			if(!isfinite(sum))return 0;
			if(i == j){
				if(sum < floor)return 0;
				li[0] = sqrt(sum);
			}else{
				li[i-j] = sum / lj[0];
			}
		}
	}
	return 1;
}

void a4sqp_sparse_hessian_destroy(struct A4SqpSparseHessian *h){
	A4SQP_FREE(h->start);
	A4SQP_FREE(h->index);
	A4SQP_FREE(h->value);
	memset(h,0,sizeof(*h));
}

int a4sqp_hessian_try_band(struct A4SqpSparseHessian *h, int32 n, int32 count,
		const int32 *row, const int32 *col, const real64 *value, real64 min_diag){
	int32 width = 1;
	/* Re-evaluate bandwidth each time. A structural zero can become nonzero. */
	for(int32 k = 0; k < count; ++k){
		if(value[k] == 0.0)continue;
		int32 span = row[k] - col[k] + 1;
		if(span > width)width = span;
	}
	/* Even a completely filled band plus its compressed copy should be
	 * smaller than the original dense matrix. */
	if(width > n/4 || !a4sqp_dense_square_fits(n))return 0;
	real64 *band = A4SQP_NEW_ARRAY_CLEAR(real64,(size_t)n*width);
	if(!band)return -1;
	for(int32 k = 0; k < count; ++k){
		if(value[k] != 0.0)band[(size_t)row[k]*width + (row[k]-col[k])] += value[k];
	}
	/* The QP drops tiny entries, but the definiteness test must see them.
	 * Preserve the dense path's symmetrisation and accumulation order. */
	int32 nz = 0;
	for(int32 i = 0; i < n; ++i){
		real64 *line = band + (size_t)i*width;
		for(int32 j = 0; j < width; ++j){
			if(j)line[j] = 0.5 * (line[j] + line[j]);
			if(fabs(line[j]) > 1e-14)++nz;
		}
	}
	h->start = A4SQP_NEW_ARRAY(int32,n+1);
	h->index = A4SQP_NEW_ARRAY_OR_NULL(int32,nz);
	h->value = A4SQP_NEW_ARRAY_OR_NULL(real64,nz);
	if(!h->start || (nz && (!h->index || !h->value))){
		a4sqp_sparse_hessian_destroy(h);
		A4SQP_FREE(band);
		return -1;
	}
	nz = 0;
	for(int32 j = 0; j < n; ++j){
		h->start[j] = nz;
		for(int32 i = j; i < n && i-j < width; ++i){
			real64 v = band[(size_t)i*width + (i-j)];
			if(fabs(v) > 1e-14){
				h->index[nz] = i;
				h->value[nz++] = v;
			}
		}
	}
	h->start[n] = nz;
	int ok = a4sqp_hessian_factor_band(band,n,width,min_diag > 0.0 ? min_diag : 1e-12);
	A4SQP_FREE(band);
	if(!ok)a4sqp_sparse_hessian_destroy(h);
	return ok;
}

int a4sqp_hessian_dense_try_cholesky(
	const real64 *hess,
	int32 n,
	real64 shift,
	real64 pivot_floor
){
	real64 *l = NULL;
	int32 i;
	int32 j;
	int32 k;
	int ok = 0;
	if(hess == NULL || n <= 0 || !a4sqp_dense_square_fits(n)){
		return 0;
	}
	if(!isfinite(shift) || shift < 0.0){
		shift = 0.0;
	}
	if(!isfinite(pivot_floor) || pivot_floor <= 0.0){
		pivot_floor = 1e-12;
	}
	l = A4SQP_NEW_ARRAY_CLEAR(real64,(size_t)n * (size_t)n);
	if(l == NULL){
		return 0;
	}
	for(i = 0; i < n; ++i){
		for(j = 0; j <= i; ++j){
			real64 sum = hess[(size_t)i * n + j];
			if(i == j){
				sum += shift;
			}
			for(k = 0; k < j; ++k){
				sum -= l[(size_t)i * n + k] * l[(size_t)j * n + k];
			}
			if(i == j){
				if(!isfinite(sum) || sum < pivot_floor){
					goto cleanup;
				}
				l[(size_t)i * n + i] = sqrt(sum);
			}else{
				real64 ljj = l[(size_t)j * n + j];
				if(!isfinite(ljj) || ljj <= 0.0){
					goto cleanup;
				}
				l[(size_t)i * n + j] = sum / ljj;
			}
		}
	}
	ok = 1;

cleanup:
	A4SQP_FREE(l);
	return ok;
}

real64 a4sqp_hessian_dense_regularize_psd(real64 *hess, int32 n, real64 min_diag){
	int32 i;
	int32 j;
	real64 shift = 0.0;
	real64 scale = 1.0;
	int tries;
	if(hess == NULL || n <= 0 || !a4sqp_dense_square_fits(n)){
		return 0.0;
	}
	if(!isfinite(min_diag) || min_diag < 0.0){
		min_diag = 1e-8;
	}
	for(i = 0; i < n; ++i){
		for(j = i + 1; j < n; ++j){
			real64 a = hess[(size_t)i * n + j];
			real64 b = hess[(size_t)j * n + i];
			real64 sym;
			if(!isfinite(a)){
				a = 0.0;
			}
			if(!isfinite(b)){
				b = 0.0;
			}
			sym = 0.5 * (a + b);
			hess[(size_t)i * n + j] = sym;
			hess[(size_t)j * n + i] = sym;
		}
		if(!isfinite(hess[(size_t)i * n + i])){
			hess[(size_t)i * n + i] = 0.0;
		}
		if(fabs(hess[(size_t)i * n + i]) > scale){
			scale = fabs(hess[(size_t)i * n + i]);
		}
	}
	for(i = 0; i < n; ++i){
		for(j = 0; j < n; ++j){
			if(i == j){
				continue;
			}
			if(!isfinite(hess[(size_t)i * n + j])){
				hess[(size_t)i * n + j] = 0.0;
				hess[(size_t)j * n + i] = 0.0;
			}
			if(fabs(hess[(size_t)i * n + j]) > scale){
				scale = fabs(hess[(size_t)i * n + j]);
			}
		}
	}
	if(scale < 1.0){
		scale = 1.0;
	}
	for(tries = 0; tries < 12; ++tries){
		if(a4sqp_hessian_dense_try_cholesky(hess,n,shift,min_diag)){
			break;
		}
		if(shift <= 0.0){
			shift = fmax(min_diag,1e-8 * scale);
		}else{
			shift *= 10.0;
		}
	}
	if(shift > 0.0){
		for(i = 0; i < n; ++i){
			hess[(size_t)i * n + i] += shift;
		}
	}
	for(i = 0; i < n; ++i){
		if(hess[(size_t)i * n + i] < min_diag){
			hess[(size_t)i * n + i] = min_diag;
		}
	}
	return shift;
}

void a4sqp_hessian_dense_mul(const real64 *hess, int32 n, const real64 *x, real64 *y){
	int32 i;
	int32 j;
	if(hess == NULL || x == NULL || y == NULL || n <= 0 || !a4sqp_dense_square_fits(n)){
		return;
	}
	for(i = 0; i < n; ++i){
		real64 sum = 0.0;
		for(j = 0; j < n; ++j){
			sum += hess[(size_t)i * n + j] * x[j];
		}
		y[i] = sum;
	}
}

void a4sqp_dense_hessian_init(struct A4SqpDenseHessian *model){
	if(model == NULL){
		return;
	}
	model->n = 0;
	model->updates = 0;
	model->last_reg = 0.0;
	model->dense = NULL;
}

void a4sqp_dense_hessian_destroy(struct A4SqpDenseHessian *model){
	if(model == NULL){
		return;
	}
	A4SQP_FREE(model->dense);
	model->dense = NULL;
	model->n = 0;
	model->updates = 0;
	model->last_reg = 0.0;
}

int a4sqp_dense_hessian_reset_identity(
	struct A4SqpDenseHessian *model,
	int32 n,
	real64 diag
){
	int32 i;
	if(model == NULL || !a4sqp_dense_square_fits(n)){
		return 1;
	}
	if(model->n != n || (n > 0 && model->dense == NULL)){
		a4sqp_dense_hessian_destroy(model);
		if(n > 0){
			model->dense = A4SQP_NEW_ARRAY_CLEAR(real64,(size_t)n * (size_t)n);
			if(model->dense == NULL){
				return 1;
			}
		}
		model->n = n;
	}
	if(!isfinite(diag) || diag <= 0.0){
		diag = 1.0;
	}
	if(n > 0){
		memset(model->dense,0,sizeof(real64) * (size_t)n * (size_t)n);
	}
	for(i = 0; i < n; ++i){
		model->dense[(size_t)i * n + i] = diag;
	}
	model->updates = 0;
	model->last_reg = 0.0;
	return 0;
}

int a4sqp_dense_hessian_sync_identity(struct A4SqpDenseHessian *model, int32 n){
	if(model == NULL || !a4sqp_dense_square_fits(n)){
		return 1;
	}
	if(model->n == n && (n == 0 || model->dense != NULL)){
		return 0;
	}
	return a4sqp_dense_hessian_reset_identity(model,n,1.0);
}

real64 a4sqp_dense_hessian_regularize_psd(
	struct A4SqpDenseHessian *model,
	real64 min_diag
){
	if(model == NULL || model->dense == NULL || model->n <= 0){
		return 0.0;
	}
	model->last_reg = a4sqp_hessian_dense_regularize_psd(model->dense,model->n,min_diag);
	return model->last_reg;
}

void a4sqp_dense_hessian_mul(
	const struct A4SqpDenseHessian *model,
	const real64 *x,
	real64 *y
){
	if(model == NULL){
		return;
	}
	a4sqp_hessian_dense_mul(model->dense,model->n,x,y);
}

int a4sqp_dense_hessian_bfgs_update_with_scaling(
	struct A4SqpDenseHessian *model,
	const real64 *new_scaled_x,
	const real64 *new_scaled_grad,
	const real64 *old_scaled_x,
	const real64 *old_scaled_grad,
	real64 min_diag,
	int scale_initial_model
){
	if(
		model == NULL
		|| model->n <= 0
		|| model->dense == NULL
		|| new_scaled_x == NULL
		|| new_scaled_grad == NULL
		|| old_scaled_x == NULL
		|| old_scaled_grad == NULL
	){
		return 0;
	}
	int32 n = model->n;
	real64 *pair = A4SQP_NEW_ARRAY(real64,2*(size_t)n);
	if(!pair)return 1;
	for(int32 i = 0; i < n; ++i){
		pair[i] = new_scaled_x[i] - old_scaled_x[i];
		pair[n+i] = new_scaled_grad[i] - old_scaled_grad[i];
	}
	int status = a4sqp_dense_hessian_apply_secant(model,pair,pair+n,min_diag,scale_initial_model);
	A4SQP_FREE(pair);
	return status;
}

int a4sqp_dense_hessian_apply_secant(struct A4SqpDenseHessian *model, const real64 *s,
		real64 *y, real64 min_diag, int scale_initial_model){
	const real64 eps = 1e-12;
	int32 i, j, n = model->n;
	real64 sy = 0.0, yy = 0.0, sbs = 0.0, theta = 1.0;
	real64 *bs = A4SQP_NEW_ARRAY(real64,n);
	if(!bs)return 1;
	for(i = 0; i < n; ++i){
		sy += s[i] * y[i];
		yy += y[i] * y[i];
	}
	if(scale_initial_model && model->updates == 0 && sy > eps && yy > eps){
		real64 gamma = yy / sy;
		if(!isfinite(gamma) || gamma < 1e-8){
			gamma = 1e-8;
		}else if(gamma > 1e8){
			gamma = 1e8;
		}
		if(a4sqp_dense_hessian_reset_identity(model,n,gamma)){
			A4SQP_FREE(bs);
			return 1;
		}
	}
	a4sqp_dense_hessian_mul(model,s,bs);
	for(i = 0; i < n; ++i){
		sbs += s[i] * bs[i];
	}
	if(sy < 0.2 * sbs && sbs > eps){
		theta = 0.8 * sbs / (sbs - sy);
	}
	if(theta < 1.0){
		sy = 0.0;
		for(i = 0; i < n; ++i){
			y[i] = theta * y[i] + (1.0 - theta) * bs[i];
			sy += s[i] * y[i];
		}
	}
	if(sy <= eps || sbs <= eps){
		A4SQP_FREE(bs);
		return 0;
	}
	for(i = 0; i < n; ++i){
		for(j = 0; j < n; ++j){
			model->dense[(size_t)i * n + j] += y[i] * y[j] / sy - bs[i] * bs[j] / sbs;
		}
	}
	(void)a4sqp_dense_hessian_regularize_psd(model,min_diag);
	++model->updates;
	A4SQP_FREE(bs);
	return 0;
}

int a4sqp_dense_hessian_bfgs_update(
	struct A4SqpDenseHessian *model,
	const real64 *new_scaled_x,
	const real64 *new_scaled_grad,
	const real64 *old_scaled_x,
	const real64 *old_scaled_grad,
	real64 min_diag
){
	return a4sqp_dense_hessian_bfgs_update_with_scaling(
		model,new_scaled_x,new_scaled_grad,old_scaled_x,old_scaled_grad,min_diag,1
	);
}
