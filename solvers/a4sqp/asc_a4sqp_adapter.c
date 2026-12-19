/*
 * A4SQP slv_system_t adapter.
 */

#define ASC_BUILDING_INTERFACE

#include "asc_a4sqp_adapter.h"

#include "asc_a4sqp_internal.h"
#include "a4sqp_scale.h"
#include <ascend/general/ascMalloc.h>
#include <string.h>

int asc_a4sqp_build_view(struct A4SqpSystem *sys, slv_system_t server){
	if(!sys || a4sqp_view_capture_values(sys,server,SLV_PARAM_BOOL(&sys->params,A4SQP_PARAM_SAFE_CALC)))return 1;
	return asc_a4sqp_complete_view(sys);
}

int asc_a4sqp_complete_view(struct A4SqpSystem *sys){
	struct A4SqpView *view = &sys->view;
	if(a4sqp_view_capture_derivatives(sys,SLV_PARAM_BOOL(&sys->params,A4SQP_PARAM_SAFE_CALC))){
		return 1;
	}
	const char *scaleopt = SLV_PARAM_CHAR(&sys->params,A4SQP_PARAM_SCALEOPT);
	if(sys->start_nominals){
		if(view->n_var != sys->start_nominals_n)return 1;
		return a4sqp_view_apply_scaling_with_nominals(view,scaleopt,sys->start_nominals);
	}
	if(view->n_var > 0 && strcmp(scaleopt,"NONE") != 0
		&& strcmp(SLV_PARAM_CHAR(&sys->params,A4SQP_PARAM_VARIABLE_SCALE_PRIORITY),"START") == 0
	){
		/* Capture once at presolve. Callback views are rebuilt at trial points. */
		sys->start_nominals = ASC_NEW_ARRAY(real64,view->n_var);
		if(!sys->start_nominals)return 1;
		sys->start_nominals_n = view->n_var;
		for(int32 i = 0; i < view->n_var; ++i){
			sys->start_nominals[i] = a4sqp_start_nominal(view->var_value[i],view->var_nominal[i]);
		}
		return a4sqp_view_apply_scaling_with_nominals(view,scaleopt,sys->start_nominals);
	}
	return a4sqp_view_apply_scaling(view,scaleopt);
}
