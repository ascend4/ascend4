/*
 * A4SQP scaling helpers.
 */

#ifndef ASC_A4SQP_SCALE_H
#define ASC_A4SQP_SCALE_H

#include "a4sqp_view.h"
#include <math.h>

static inline real64 a4sqp_positive_scale(real64 value){
	if(!isfinite(value) || value <= 0.0){
		return 1.0;
	}
	return value;
}

static inline real64 a4sqp_start_nominal(real64 start, real64 fallback){
	return isfinite(start) && start != 0.0 ? fmax(1.0,fabs(start)) : fallback;
}

A4SQP_CORE_EXPORT const char *a4sqp_scale_mode_name(const char *mode);
A4SQP_CORE_EXPORT int a4sqp_view_apply_scaling(struct A4SqpView *view, const char *mode);
A4SQP_CORE_EXPORT int a4sqp_view_apply_scaling_with_nominals(struct A4SqpView *view, const char *mode, const real64 *nominals);
void a4sqp_view_apply_fixed_scaling(struct A4SqpView *view, const real64 *variables, const real64 *rows);

#endif
