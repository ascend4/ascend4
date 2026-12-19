/* Internal option translation shared by the ASCEND and CUTEst adapters. */
#ifndef ASC_A4SQP_ADAPTER_H
#define ASC_A4SQP_ADAPTER_H

#include "a4sqp_c.h"
#include "a4sqp_lsq.h"

/* Read from the solver parameter list or the environment. Strings are
 * borrowed from the adapter or the option metadata for the solve. */
struct A4SqpOptionValue {
	double number;
	const char *text;
};
typedef struct A4SqpOptionValue (*A4SqpReadOption)(
	void *data, int index, const struct A4SqpOptionInfo *info
);

/* A positive remaining limit overrides max_iter after a pre-solve.
 * Return the rejected keyword on error, NULL on success. */
A4SQP_CORE_EXPORT const char *a4sqp_apply_options(
	A4SqpProblem problem, A4SqpReadOption read_option, void *data, int remaining
);

/* Validate adapter-only choices before a direct fit can bypass SQP option
 * processing. Return the rejected keyword on error, NULL on success. */
A4SQP_CORE_EXPORT const char *a4sqp_lsq_settings(
	A4SqpReadOption read_option, void *data, struct A4SqpLsqSettings *settings
);

/* The two thresholds apply to their own sides of the box. In particular,
 * a large positive lower bound is not an absent upper bound. */
static inline real64 a4sqp_lower_bound(real64 value, real64 lower_inf){
	return value <= lower_inf ? A4SQP_NO_LOWER_BOUND : value;
}

static inline real64 a4sqp_upper_bound(real64 value, real64 upper_inf){
	return value >= upper_inf ? A4SQP_NO_UPPER_BOUND : value;
}

/* Use the same physical bounds for LSQ eligibility, steps and verification.
 * The CUTEst driver can convert its setup arrays in place. */
static inline void a4sqp_lsq_bounds(const struct A4SqpLsqSettings *settings, int32 n,
	const real64 *raw_lower, const real64 *raw_upper, real64 *lower, real64 *upper
){
	for(int32 i = 0; i < n; ++i){
		lower[i] = a4sqp_lower_bound(raw_lower[i],settings->lower_inf);
		upper[i] = a4sqp_upper_bound(raw_upper[i],settings->upper_inf);
	}
}

/* Keep the default LM pre-solve conservative. AUTO opts in to bounded LM,
 * and an explicit Gauss-Newton request also permits a box. */
static inline int a4sqp_lsq_requires_unbounded(const struct A4SqpLsqSettings *settings){
	return !settings->automatic && settings->options.mode != A4SQP_LSQ_MODE_GAUSS;
}

#endif
