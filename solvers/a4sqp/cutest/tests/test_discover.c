/* Adapter regression for the squared residual (a + b^2 - 2)^2 at (0,0).
 * Compile discovery with -Dcalloc=test_calloc to exercise partial allocations. */
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "cutest.h"
#include "solvers/a4sqp/cutest/a4sqp_cutest_discover.h"

enum Scenario { AFFINE, LARGE, CUTEST_OOM, CURVED };
static enum Scenario scenario;
static int allocation_count, fail_at;

void *test_calloc(size_t n, size_t size){
	if(++allocation_count==fail_at)return NULL;
	return calloc(n,size);
}

void CUTEST_udimse(integer *status, integer *groups, integer *values, integer *indices){
	*status = 0;
	*groups = 1;
	*indices = 2;
	*values = scenario==LARGE ? INT_MAX-2 : 3;
}

void CUTEST_ueh(integer *status, const integer *n, const double *x,
	integer *groups, const integer *cap, integer *rp, integer *vp, const integer *nr,
	integer *idx, const integer *nv, double *h, const logical *byrows){
	(void)x; (void)byrows;
	assert(*n==2 && *cap==2 && *nr==3 && *nv==5);
	*status = 0;
	if(scenario==CUTEST_OOM){
		*status = 1;
		return;
	}
	*groups = 1;
	rp[0]=1; rp[1]=3; vp[0]=1; vp[1]=4;
	idx[0]=1; idx[1]=2;
	h[0]=2; h[1]=0; h[2]=-8;
}

void a4sqp_cutest_lsq_residuals(int n, const double *x, int rows, double *r, int *status){
	assert(n==2 && rows==1);
	r[0] = x[0]+x[1]*x[1]-2;
	if(scenario==CURVED)r[0] += x[0]*x[0]*x[0];
	*status = 0;
}

void a4sqp_cutest_lsq_jacobian_dense(int n, const double *x, int rows, int ld,
	double *jac, int *status){
	assert(n==2 && rows==1 && ld==2);
	jac[0] = scenario==CURVED ? 1+3*x[0]*x[0] : 1;
	jac[1] = 2*x[1];
	*status = 0;
}

static struct A4SqpDiscovery check(enum Scenario test, int mib, const char *reason, int calls){
	int columns[2] = {-1,-1};
	double x[2] = {0,0};
	struct A4SqpDiscovery result = {0};
	scenario = test;
	allocation_count = 0;
	int count = a4sqp_cutest_discover(2,1,x,mib,columns,&result);
	assert(count == (test==AFFINE && mib>0 && !fail_at));
	assert(columns[0]==(count ? 0 : -1) && columns[1]==-1);
	assert(result.reason && strstr(result.reason,reason));
	assert(result.hessian_calls==calls);
	return result;
}

int main(void){
	check(AFFINE,0,"disabled",0);
	check(LARGE,16,"exceeds memory budget",0);
	check(CUTEST_OOM,16,"element Hessian allocation failed",1);
	check(CURVED,16,"signed residual check failed",1);
	struct A4SqpDiscovery ok = check(AFFINE,16,"validated",1);
	assert(ok.residual_calls==4 && ok.jacobian_calls==2);

	/* Mask, four element buffers, then five signed-residual buffers. A
	 * failed probe must release partial storage and never publish columns. */
	assert(allocation_count==10);
	for(fail_at=1; fail_at<=10; ++fail_at){
		const char *reason = fail_at==1 ? "could not allocate discovery mask"
			: fail_at<=5 ? "discovery allocation failed" : "validation allocation failed";
		check(AFFINE,16,reason,fail_at>5);
	}
	fail_at = 0;
	check(AFFINE,16,"validated",1);
	puts("CUTEst in-process discovery allocation and affinity checks passed.");
	return 0;
}
