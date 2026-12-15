#ifndef A4SQP_BENCHMARK_CHAIN_H
#define A4SQP_BENCHMARK_CHAIN_H

/* A chain with quartic on-site terms and quadratic nearest-neighbour
 * coupling. The minimizer is the all-ones vector. */
struct chain_test {
	int base, calls, inject_indefinite;
	double second, third;
};

static int chain_value(int n, double *x, int fresh, double *f, void *data){
	(void)fresh; (void)data;
	*f = 0.0;
	for(int i = 0; i < n; ++i){
		double d = x[i]-1.0, jump = i ? x[i]-x[i-1] : 0.0;
		*f += 0.5*(d*d+jump*jump) + 0.25*d*d*d*d;
	}
	return 1;
}

static int chain_gradient(int n, double *x, int fresh, double *g, void *data){
	(void)fresh; (void)data;
	for(int i = 0; i < n; ++i){
		double d = x[i]-1.0;
		g[i] = d + d*d*d + (i ? x[i]-x[i-1] : 0.0) + (i+1<n ? x[i]-x[i+1] : 0.0);
	}
	return 1;
}

static int chain_hessian(int n, double *x, int fresh, double factor, int m, double *lambda,
		int new_lambda, int nz, int *row, int *col, double *v, void *data){
	struct chain_test *test = data;
	(void)fresh; (void)m; (void)lambda; (void)new_lambda;
	if(nz != 3*n-2)return 0;
	if(!v){
		for(int i = 0; i < n; ++i){
			int j = test->base+i;
			row[3*i] = col[3*i] = j;
			if(i+1 == n)break;
			/* Split each off-diagonal coefficient across both triangles. */
			row[3*i+1] = col[3*i+2] = j;
			col[3*i+1] = row[3*i+2] = j+1;
		}
		return 1;
	}
	++test->calls;
	if(test->calls == 2)test->second = x[0];
	if(test->calls == 3)test->third = x[0];
	/* Inject an indefinite model once, after a successful Newton step,
	 * to require the backup BFGS update. Then resume exact derivatives. */
	int inject = test->inject_indefinite && test->calls == 2;
	for(int i = 0; i < n; ++i){
		double d = x[i]-1.0;
		v[3*i] = inject ? -1.0 : factor*(1+(i>0)+(i+1<n)+3*d*d);
		if(i+1 == n)break;
		v[3*i+1] = inject ? 0.0 : -0.25*factor;
		v[3*i+2] = inject ? 0.0 : -0.75*factor;
	}
	return 1;
}

#endif
