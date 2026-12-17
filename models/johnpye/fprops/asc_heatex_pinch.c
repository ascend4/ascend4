/*	ASCEND modelling environment
	Copyright (C) 2008 Carnegie Mellon University

	This program is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2, or (at your option)
	any later version.

	This program is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*//** @file
	Pinch model of heat exchanger calculated with FPROPS.
*/

//#define ASC_HEATEX_DEBUG

/* include the external function API from libascend... */
#include <ascend/compiler/extfunc.h>

/* include error reporting API as well, so we can send messages to user */
#include <ascend/utilities/error.h>

/* for accessing the DATA instance */
#include <ascend/compiler/child.h>
#include <ascend/general/list.h>
#include <ascend/compiler/module.h>
#include <ascend/compiler/childinfo.h>
#include <ascend/compiler/parentchild.h>
#include <ascend/compiler/slist.h>
#include <ascend/compiler/type_desc.h>
#include <ascend/compiler/packages.h>
#include <ascend/compiler/symtab.h>
#include <ascend/compiler/instquery.h>
#include <ascend/compiler/instmacro.h>
#include <ascend/compiler/instance_types.h>

/* the code that we're wrapping... */
#include "helmholtz.h"
#include "sat.h"
#include "solve_ph.h"
#include "derivs.h"
#include <float.h>
#include <string.h>
#include <limits.h>
#include <math.h>

/* for the moment, species data are defined in C code, we'll implement something
better later on, hopefully. */
#include "fluids.h"

#ifndef ASC_EXPORT
# error "Where is ASC_EXPORT?"
#endif

typedef struct{
	const PureFluid *comp[2];/* 0 = cold, 1 = hot */
	int n;
	/* Keep only the limiting states from a successful value evaluation. */
	int valid, slice;
	double inputs[7];
	FluidState2 state[2];
} HeatExData;

typedef struct{
	double p,h,mdot;
} StreamData;

/*------------------------------------------------------------------------------
  FORWARD DECLARATIONS
*/

ExtBBoxInitFunc heatex_prepare;
ExtBBoxFunc heatex_calc;

static void heatex_final(struct BBoxInterp *bbox){
	HeatExData *data = bbox->user_data;
	if(!data)return;
	for(int i=0; i<2; ++i){
		if(data->comp[i])fprops_fluid_destroy((PureFluid *)data->comp[i]);
	}
	ASC_FREE(data);
	bbox->user_data = NULL;
}

/*------------------------------------------------------------------------------
  GLOBALS
*/

/* place to store symbols needed for accessing ASCEND's instance tree */
static symchar *heatex_symbols[3];
#define COMPONENT_SYM heatex_symbols[0]
#define COMPONENT_HOT_SYM heatex_symbols[1]
#define N_SYM heatex_symbols[2]

static const char *heatex_help = "Calculate heat exchanger pinch temperature (detailed analysis)";

/*------------------------------------------------------------------------------
  REGISTRATION FUNCTION
*/

/**
	This is the function called from "IMPORT heatex_pinch"

	It sets up the functions contained in this external library, but doesn't
	actually create any specific external-relation instances.
*/
extern
ASC_EXPORT int heatex_pinch_register(){
	int result = 0;

	ERROR_REPORTER_HERE(ASC_USER_WARNING,"HEATEX is still EXPERIMENTAL.\n");

	result += CreateUserFunctionBlackBox("heatex_DT_phmphmQ"
		,heatex_prepare
		,heatex_calc
		,heatex_calc
		,(ExtBBoxFunc*)NULL /* hessian not provided yet */ \
		,heatex_final \
		,7, 1 /* inputs, outputs */
		,heatex_help
		,0.0
	);

	if(result){
		ERROR_REPORTER_HERE(ASC_PROG_NOTE,"result = %d\n",result);
	}
	return result;
}

/**
   'heatex_prepare' just gets the stream details and the number of slices for
	internal calculation, and checks that the stream names are valid in FPROPS.

	TODO FIXME allow general support for specification of components, incl type,source.
*/
int heatex_prepare(struct BBoxInterp *bbox,
	   struct Instance *data,
	   struct gl_list_t *arglist
){
	HeatExData *hxd = ASC_NEW_CLEAR(HeatExData);
	if(!hxd)goto fail;

	struct Instance *compinst[2], *ninst;
	const char *comp[2];

	N_SYM = AddSymbol("n");
	/* we look through these 0,1 below */
	heatex_symbols[0] = AddSymbol("component");
	heatex_symbols[1] = AddSymbol("component_hot");

	ninst = ChildByChar(data,N_SYM);
	if(!ninst){
		ERROR_REPORTER_HERE(ASC_USER_ERROR
			,"Couldn't locate '%s' in DATA, please check usage.",SCP(N_SYM)
		);
		goto fail;
	}
	if(InstanceKind(ninst)!=INTEGER_CONSTANT_INST || IC_INST(ninst)->value < 1 || IC_INST(ninst)->value >= INT_MAX){
		ERROR_REPORTER_HERE(ASC_USER_ERROR,"DATA member '%s' must be a positive integer_constant",SCP(N_SYM));
		goto fail;
	}
	hxd->n = IC_INST(ninst)->value;

	int i;
	for(i=0;i<2;++i){
		/* get the component names for cold and hot sides */
		compinst[i] = ChildByChar(data,heatex_symbols[i]);
		if(!compinst[i]){
			ERROR_REPORTER_HERE(ASC_USER_ERROR
				,"Couldn't locate '%s' in DATA, please check usage."
				,SCP(heatex_symbols[i])
			);
			goto fail;
		}
		if(InstanceKind(compinst[i])!=SYMBOL_CONSTANT_INST){
			ERROR_REPORTER_HERE(ASC_USER_ERROR,"DATA member '%s' must be a symbol_constant",SCP(heatex_symbols[i]));
			goto fail;
		}
		comp[i] = SCP(SYMC_INST(compinst[i])->value);
		if(comp[i]==NULL || strlen(comp[i])==0){
			ERROR_REPORTER_HERE(ASC_USER_ERROR,"'%s' is NULL or empty",heatex_symbols[i]);
			goto fail;
		}

		hxd->comp[i] = fprops_fluid(comp[i], NULL,NULL);
		if(hxd->comp[i] == NULL){
			ERROR_REPORTER_HERE(ASC_USER_ERROR,"Heat exchanger %s name '%s' not recognised. Check list of supported species.",SCP(heatex_symbols[i]),comp[i]);
			goto fail;
		}
	}

	bbox->user_data = hxd;
	return 0;

fail:
	bbox->user_data = hxd;
	heatex_final(bbox);
	return 1;
}

/*------------------------------------------------------------------------------
  EVALULATION ROUTINES
*/

#define CALCPREPARE(NIN,NOUT) \
	/* a few checks about the input requirements */ \
	if(ninputs != NIN)return -1; \
	if(noutputs != NOUT)return -2; \
	if(inputs==NULL)return -3; \
	if(outputs==NULL)return -4; \
	if(bbox==NULL)return -5; \
	\
	/* the 'user_data' in the black box object will contain the */\
	/* coefficients required for this fluid; cast it to the required form: */\
	HeatExData *heatex_data = bbox->user_data

/* A missing slice could hide the limiting temperature difference. Reject
 * the whole trial before publishing any partial minimum. */
static int stream_temperature(const PureFluid *fluid, double p, double h, FluidState2 *state, double *T){
	if(!isfinite(h))return 1;
	FpropsError err = FPROPS_NO_ERROR;
	*state = fprops_solve_ph(p,h,fluid,&err);
	if(err)return 1;
	*T = fprops_T(*state,&err);
	return err || !isfinite(*T);
}

static int pinch_derivatives(const HeatExData *data, const double *x, double *jac){
	if(!jac)return -7;
	if(!data->valid || memcmp(data->inputs,x,sizeof(data->inputs)))return ASC_BBOX_DERIV_FD;
	double J[2][8];
	for(int k = 0; k < 2; ++k){
		FpropsError err = FPROPS_NO_ERROR;
		double T = fprops_T(data->state[k],&err);
		double rho = fprops_rho(data->state[k],&err);
		if(err || !(rho > 0) || fprops_Tvsx_ph_jacobian(data->comp[k],T,1./rho,J[k]))
			return ASC_BBOX_DERIV_FD;
	}
	/* Differentiate Th - Tc at the unique minimum of the sampled profile.
	 * Keep both mass-flow columns. ASCEND sums them for aliased inputs. */
	double a = (double)data->slice/data->n;
	double cold = J[0][1]*a/x[2], hot = J[1][1]*(1.-a)/x[5];
	jac[0] = -J[0][0];
	jac[1] = -J[0][1];
	jac[2] = cold*x[6]/x[2];
	jac[3] = J[1][0];
	jac[4] = J[1][1];
	jac[5] = hot*x[6]/x[5];
	jac[6] = -cold-hot;
	return 0;
}

int heatex_calc(struct BBoxInterp *bbox, int ninputs, int noutputs,
		double *inputs, double *outputs, double *jacobian){
	CALCPREPARE(7,1);
	if(!heatex_data || heatex_data->n < 1)return -6;
	if(bbox->task == bb_deriv_eval)return pinch_derivatives(heatex_data,inputs,jacobian);
	heatex_data->valid = 0;
	for(int i = 0; i < ninputs; ++i)if(!isfinite(inputs[i]))return 1;
	StreamData cold = {inputs[0],inputs[1],inputs[2]};
	StreamData hot = {inputs[3],inputs[4],inputs[5]};
	if(cold.mdot <= 0 || hot.mdot <= 0 || cold.p <= 0 || hot.p <= 0)return 1;
	double Q = inputs[6], DT_min = DBL_MAX, second = DBL_MAX;
	int n = heatex_data->n;
	for(int i = 0; i <= n; ++i){
		double hh = hot.h - Q/hot.mdot*(n-i)/n;
		double hc = cold.h + Q/cold.mdot*i/n;
		double Th,Tc;
		FluidState2 sh,sc;
		if(stream_temperature(heatex_data->comp[1],hot.p,hh,&sh,&Th))return 2;
		if(stream_temperature(heatex_data->comp[0],cold.p,hc,&sc,&Tc))return 3;
		double DT = Th - Tc;
		if(!isfinite(DT))return 1;
		if(DT < DT_min){
			second = DT_min;
			DT_min = DT;
			heatex_data->slice = i;
			heatex_data->state[0] = sc;
			heatex_data->state[1] = sh;
		}else if(DT < second)second = DT;
	}
	memcpy(heatex_data->inputs,inputs,sizeof(heatex_data->inputs));
	heatex_data->valid = second-DT_min > 1e-8*fmax(1.,fabs(DT_min));
	outputs[0] = DT_min;
	return 0;
}
