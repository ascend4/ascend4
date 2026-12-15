/*
 * A4SQP solver parameters.
 */

#ifndef ASC_A4SQP_PARAMS_H
#define ASC_A4SQP_PARAMS_H

#include <ascend/system/slv_client.h>
#include <ascend/system/slv_param.h>

enum A4SqpParams {
	A4SQP_PARAM_SAFE_CALC = 0,
	A4SQP_PARAM_PROGRESS_CALLBACKS,
	A4SQP_PARAM_PROGRESS_LOG,
	A4SQP_PARAM_DUMP_VIEW,
#define A4SQP_OPTION(ID,...) A4SQP_PARAM_##ID,
#define A4SQP_METADATA A4SQP_OPTION
#include "a4sqp_options.inc"
#undef A4SQP_METADATA
#undef A4SQP_OPTION
	A4SQP_PARAM_COUNT,
	A4SQP_PARAM_CORE_BASE = A4SQP_PARAM_SCALEOPT
};

int a4sqp_get_default_parameters(
	slv_system_t server,
	SlvClientToken asys,
	slv_parameters_t *parameters
);

#endif
