/* Optional in-process structure discovery for the CUTEst driver. */
#ifndef A4SQP_CUTEST_DISCOVER_H
#define A4SQP_CUTEST_DISCOVER_H

struct A4SqpDiscovery {
	const char *reason;
	int hessian_calls, residual_calls, jacobian_calls;
	unsigned long long estimated_bytes;
};

/* After any element-Hessian call, reset the CUTEst workspace before the
 * next solve, including when discovery returns zero columns. */
int a4sqp_cutest_discover(int n, int rows, const double *x, int mib,
	int *columns, struct A4SqpDiscovery *result);
#endif
