/* Internal contract for an optional Gauss-Newton retry. The adapter must
 * establish linearity of all rows and provide the original objective as
 * 0.5 sum(w r^2). The SQP callbacks, bounds and row ordering stay unchanged. */
#ifndef ASC_A4SQP_FIT_H
#define ASC_A4SQP_FIT_H

#include "a4sqp_c.h"

enum {
	A4SQP_RECOVERY_MAX_DIM = 200,
	A4SQP_RECOVERY_MAX_RESIDUALS = 2000,
	A4SQP_RECOVERY_LIMIT = 64
};

struct A4SqpFit {
	int residuals;
	const double *weights;
	/* Fill residuals x n entries in row-major order. Zero means success. */
	int (*jacobian)(void *user, const double *x, double *values);
	int calls;
};

/* Screen before saving the initial point. Only inspect the objective and
 * residual Jacobian after an iteration or step failure. */
A4SQP_EXPORT(int) a4sqp_fit_eligible(A4SqpProblem p, const char *mode);

/* Returns an independently owned problem with the accepted statistics, or
 * NULL without changing the incumbent. The caller owns all fit buffers.
 * Inferred scales are used only in the absence of supplied nominals. */
A4SQP_EXPORT(A4SqpProblem) a4sqp_fit_retry(A4SqpProblem p, struct A4SqpFit *fit,
	void *user, const double *start, const double *inferred, double *x, double *objective,
	enum A4SqpApplicationReturnStatus *status);

#endif
