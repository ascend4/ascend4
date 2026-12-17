/*
	ASCEND modelling environment
	Copyright (C) 2006 Carnegie Mellon University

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
*/

#include "rel_blackbox.h"

#include <math.h>
#include <errno.h>
#include <stdarg.h>
#include <string.h>
#include <ascend/general/ascMalloc.h>
#include <ascend/general/panic.h>

#include <ascend/general/pairlist.h>
#include <ascend/general/dstring.h>

#include "symtab.h"
#include "functype.h"
#include "safe.h"

#include "vlist.h"
#include "dimen_io.h"
#include "find.h"
#include "atomvalue.h"
#include "parentchild.h"
#include "instance_name.h"
#include "relation.h"
#include "relation_util.h"
#include "instance_io.h"
#include "relation_io.h"
#include "instquery.h"
#include "visitinst.h"
#include "mathinst.h"
#include "extcall.h" /* for copy/destroy speciallist */
#include "packages.h" /* for init slv interp */
#include "name.h" /* for copy/destroy name */

#define WITH_BLACKBOX_DSOLVE

/* #define BLACKBOX_DEBUG */
#ifdef BLACKBOX_DEBUG
# define MSG CONSOLE_DEBUG
#else
# define MSG(ARGS...) ((void)0)
#endif

#define BBDEBUG 0 /* set 0 if not wanting spew, but don't remove this */

static int BlackBoxFinite(const double *values, int32 len){
	for(int32 i = 0; i < len; ++i){
		if(!isfinite(values[i]))return 0;
	}
	return 1;
}

static int BlackBoxNeedsCurrentOutputSeed(struct ExternalFunc *efunc){
	const char *name = efunc ? ExternalFuncName(efunc) : NULL;
	return name && 0 == strcmp(name, "fprops_rxn_eqm_TPn");
}

static void BlackBoxCacheLoadCurrentOutputs(struct BlackBoxCache *common, double *outputs){
	int32 i;
	if(!common || !outputs || !common->outputVars){
		return;
	}
	for(i = 0; i < common->outputsLen; ++i){
		if(common->outputVars[i]){
			outputs[i] = RealAtomValue(common->outputVars[i]);
		}
	}
}

/*------------------------------------------------------------------------------
  DIRECT SOLVE ROUTINE
*/

real64 *blackbox_dsolve(struct Instance *ri, struct Instance *v
		, int *able, int *nsolns
){
#ifdef WITH_BLACKBOX_DSOLVE
	enum Expr_enum reltype;
	struct relation *r;
	int lhsvar;
	struct Instance *arg;
	double resid;
	double *solns;

	r = (struct relation *)GetInstanceRelation(ri, &reltype);

	asc_assert(reltype == e_blackbox);

	lhsvar = RBBOX(r).lhsvar;
	/* return lhsval - value */
	arg = RelationVariable(r,lhsvar);

	if(arg != v){
		MSG("Direct solve not possible, wrong variable requested");
		*able = 0;
		*nsolns = 0;
		return NULL;
	}

	if(BlackBoxCalcResidual(NULL, &resid, r)){
# ifdef BLACKBOX_DEBUG
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"Unable to evaluate blackbox");
# endif
		*able = 0;
		*nsolns = 0;
		return NULL;
	}

    /* Avoid dynamic allocation: use static buffer for single solution */
    static double soln_buff[1];
    solns = soln_buff;
    solns[0] = RealAtomValue(v) - resid;
	MSG("Got solution %f for blackbox output", solns[0]);
	*able = 1;
	*nsolns = 1;
	return solns;
#else
	(void)ri; (void)v;
	*able = 0;
	*nsolns = 0;
	return NULL;
#endif
}	

/*------------------------------------------------------------------------------
  RESIDUAL AND GRADIENT EVALUATION ROUTINES
*/

/*
	Note:
	Assume a function in c/fortran that computes yhat(x),
	aka func(inputs_x, outputs_yhat);.
	This is fit into the ascend world by associating
	inputs_x directly to ascend variables and defining
	the ascend variables y in the outer model.
	The residual of the blackbox equations in the ascend model
	is y-yhat. The gradient is I - dyhat/dx, where dyhat/dx
	is the reduced jacobian of the blackbox.
*/
static int blackbox_fdiff(struct relation *r, struct BlackBoxCache *common);

/* A single EXTERNAL statement shares one value and Jacobian across its
 * output rows. Both must refer to the same base point, even with a nonzero
 * input tolerance. A failed call can overwrite any part of its buffers. */
static int BlackBoxUpdateValues(struct relation *r, struct BlackBoxCache *common){
	struct ExternalFunc *efunc = common->efunc;
	unsigned long *args = RBBOX(r).inputArgs;
	double tolerance = fabs(GetValueFuncTolerance(efunc));
	if(common->valuesValid){
		int32 c;
		for(c = 0; c < common->inputsLen; ++c){
			double x = RealAtomValue(RelationVariable(r,args[c]));
			if(!isfinite(x) || fabs(x - common->inputs[c]) > tolerance)break;
		}
		if(c == common->inputsLen)return 0;
	}

	common->valuesValid = common->jacobianValid = 0;
	for(int32 c = 0; c < common->inputsLen; ++c){
		common->inputs[c] = RealAtomValue(RelationVariable(r,args[c]));
		if(!isfinite(common->inputs[c]))return 1;
	}
	if(BlackBoxNeedsCurrentOutputSeed(efunc)){
		BlackBoxCacheLoadCurrentOutputs(common,common->outputs);
	}
	enum Request_type task = common->interp.task;
	common->interp.task = bb_func_eval;
	int error = GetValueFunc(efunc)(&common->interp,common->inputsLen,common->outputsLen,
		common->inputs,common->outputs,common->jacobian);
	common->interp.task = task;
	if(error)return error;
	if(!BlackBoxFinite(common->outputs,common->outputsLen))return 1;
	common->valuesValid = 1;
	++common->residCount;
	return 0;
}

int BlackBoxCalcResidual(struct Instance *i, double *res, struct relation *r){
	(void)i;
	struct BlackBoxCache *common = RelationBlackBoxCache(r);
	int error = BlackBoxUpdateValues(r,common);
	if(!error){
		/* The output variable can move even when the inputs are unchanged. */
		*res = RealAtomValue(RelationVariable(r,RBBOX(r).lhsvar)) - common->outputs[RBBOX(r).lhsindex];
		if(isfinite(*res))return 0;
	}
	*res = 1.0e8;
	return error ? error : 1;
}

static int BlackBoxUpdateJacobian(struct relation *r, struct BlackBoxCache *common){
	if(common->jacobianValid)return 0;
	ExtBBoxFunc *deriv = GetDerivFunc(common->efunc);
	enum Request_type task = common->interp.task;
	int error = ASC_BBOX_DERIV_FD;
	if(deriv){
		memcpy(common->inputsJac,common->inputs,common->inputsLen * sizeof(double));
		/* Some callbacks use outputs as a seed or overwrite them. */
		memcpy(common->outputsJac,common->outputs,common->outputsLen * sizeof(double));
		if(BlackBoxNeedsCurrentOutputSeed(common->efunc)){
			BlackBoxCacheLoadCurrentOutputs(common,common->outputsJac);
		}
		common->interp.task = bb_deriv_eval;
		error = deriv(&common->interp,common->inputsLen,common->outputsLen,
			common->inputsJac,common->outputsJac,common->jacobian);
	}
	if(error == ASC_BBOX_DERIV_FD){
		/* A callback requesting differences may have used the scratch inputs. */
		memcpy(common->inputsJac,common->inputs,common->inputsLen * sizeof(double));
		common->interp.task = bb_func_eval;
		error = blackbox_fdiff(r,common);
	}
	common->interp.task = task;
	if(error)return error;
	if(!BlackBoxFinite(common->jacobian,common->jacobianLen))return 1;
	common->jacobianValid = 1;
	++common->gradCount;
	return 0;
}

int BlackBoxCalcResidGrad(struct Instance *i, double *res, double *gradient, struct relation *r){
	struct BlackBoxCache *common = RelationBlackBoxCache(r);
	/* Leave a finite row for callers inspecting the result after an error. */
	memset(gradient,0,NumberVariables(r) * sizeof(double));
	gradient[RBBOX(r).lhsvar - 1] = 1.0;
	int error = BlackBoxCalcResidual(i,res,r);
	if(error)return error;
	error = BlackBoxUpdateJacobian(r,common);
	if(error)return error;

	/* Merged arguments can contribute more than once to the same variable. */
	const double *row = common->jacobian + common->inputsLen * RBBOX(r).lhsindex;
	for(int32 c = 0; c < common->inputsLen; ++c){
		gradient[RBBOX(r).inputArgs[c] - 1] -= row[c];
	}
	return 0;
}

int BlackBoxCalcGradient(struct Instance *i, double *gradient, struct relation *r){
	double residual;
	return BlackBoxCalcResidGrad(i,&residual,gradient,r);
}

struct Instance *BlackBoxGetOutputVar(CONST struct relation *r){
 	unsigned long lhsVarNumber;
	struct Instance *i;
	assert(r != NULL);

	lhsVarNumber = RBBOX(r).lhsvar;
	i = RelationVariable(r, lhsVarNumber);
	return i;
}

static int g_cbbdcount=0;
struct BlackBoxData *CreateBlackBoxData(struct BlackBoxCache *common){
	struct BlackBoxData *b = (struct BlackBoxData *)ascmalloc(sizeof(struct BlackBoxData));
	g_cbbdcount++;
	b->count = g_cbbdcount;
	assert(common!=NULL);
	b->common = common;
	AddRefBlackBoxCache(common);
#if BBDEBUG
	FPRINTF(ASCERR,"CreateBlackBoxData(%p) made BBD#%d (%p)\n",common,b->count, b);
#endif
	return b;
}

static
struct BlackBoxCache *CloneBlackBoxCache(struct BlackBoxCache *b){
	return CreateBlackBoxCache(b->inputsLen , b->outputsLen, b->argListNames, b->dataName, b->efunc);
}

void CopyBlackBoxDataByReference(struct relation *src
		, struct relation *dest, void * bboxtable_p){
	unsigned long entry;
	struct pairlist_t *bboxtable = (struct pairlist_t *)bboxtable_p;
	struct BlackBoxCache * newCache = NULL, *oldCache;
	struct BlackBoxData *b;
	struct BlackBoxData *a;
	assert(src);
	assert(dest);
	a = RelationBlackBoxData(src);
	oldCache = RelationBlackBoxCache(src);
	assert(a != NULL);

	/* at moment, key is src cache and val is first dest bbd */
	entry = pairlist_contains(bboxtable, oldCache);
	if (entry) {
		/* everyone gets a unique bbd and shared cache */
		b = (struct BlackBoxData *)pairlist_valueAt(bboxtable, entry);
#if BBDEBUG
		FPRINTF(ASCERR,"CopyBlackBoxDataByReference(%p, %p): found already cloned cache C#%d (%p)in BBD#%d (%p)\n",src,dest,b->common->count, b->common, b->count, b);
#endif
		newCache = b->common;
		b = CreateBlackBoxData(newCache);
	} else {
		/* dup common */
		/* This is common across a single box output array of rels,
		not across all box instances sharing relation data.
		All the array pointers, etc are different.
		*/
		newCache = CloneBlackBoxCache(oldCache); /* starts refc 1 for our scope. */
		b = CreateBlackBoxData(newCache);
		DeleteRefBlackBoxCache(dest, &newCache); /* left our scope. now null */
		pairlist_append(bboxtable, oldCache, b); /* next relation in same array will find its data in the table now, because it has the same a. */
#if BBDEBUG
		FPRINTF(ASCERR,"CopyBlackBoxDataByReference(%p, %p): cloned cache C#%d (%p)into BBD#%d (%p) with new cache C#%d (%p)\n",src,dest,oldCache->count, oldCache, b->count, b,b->common->count, b->common);
#endif
	}

	dest->externalData = b;
}

void DestroyBlackBoxData(struct relation *rel, struct BlackBoxData *b){
#if BBDEBUG
	FPRINTF(ASCERR,"DestroyBlackBoxData(%p): destroying bbd %p BBD#%d\n",rel,b,b->count);
#endif
	DeleteRefBlackBoxCache(rel, &(b->common));
	b->count *= -1;
	ascfree(b);
}

/*------------------------------------------------------------------------------
  BLACKBOX GRADIENT BY FINITE-DIFFERENCE
*/

/* Real inputs need not be solver variables. Read optional scaling and
 * bounds directly from the atom without a dependency on the solver layer. */
static double blackbox_field(struct Instance *arg, const char *name, double fallback){
	if(InstanceKind(arg) != REAL_ATOM_INST)return fallback;
	struct Instance *field = ChildByChar(arg,AddSymbol(name));
	if(!field || InstanceKind(field) != REAL_INST)return fallback;
	double value = RealAtomValue(field);
	return isfinite(value) ? value : fallback;
}

/* One call per column in the usual case. Prefer a full step inside the
 * bounds, then try the other side if the callback rejects the first. */
static int blackbox_fdiff(struct relation *r, struct BlackBoxCache *common){
	ExtBBoxFunc *value = GetValueFunc(common->efunc);
	int32 n = common->inputsLen, m = common->outputsLen;
	/* A value callback may write its Jacobian argument too. Keep it
	 * separate from the columns accumulated at the base point. */
	double *scratch = ASC_NEW_ARRAY_CLEAR(double,common->jacobianLen);
	if(!scratch && common->jacobianLen)return 1;
	int error = 0;
	for(int32 c = 0; c < n; ++c){
		struct Instance *arg = RelationVariable(r,RBBOX(r).inputArgs[c]);
		double x = common->inputs[c];
		double nominal = fabs(blackbox_field(arg,"nominal",0.0));
		double scale = fmax(fabs(x),nominal);
		double h = 1e-6 * (scale > 0.0 ? scale : 1.0);
		double lower = blackbox_field(arg,"lower_bound",-HUGE_VAL);
		double upper = blackbox_field(arg,"upper_bound",HUGE_VAL);
		double points[2] = {x + h, x - h};
		if(lower < upper && lower <= x && x <= upper){
			points[0] = fmin(points[0],upper);
			points[1] = fmax(points[1],lower);
			if(x + h > upper && x - points[1] > points[0] - x){
				double tmp = points[0];
				points[0] = points[1];
				points[1] = tmp;
			}
		}
		error = 1;
		for(int side = 0; side < 2; ++side){
			double dx = points[side] - x;
			if(!isfinite(dx) || dx == 0.0)continue;
			common->inputsJac[c] = points[side];
			memcpy(common->outputsJac,common->outputs,m * sizeof(double));
			error = value(&common->interp,n,m,common->inputsJac,common->outputsJac,scratch);
			common->inputsJac[c] = x;
			if(error)continue;
			for(int32 j = 0; j < m; ++j){
				double d = (common->outputsJac[j] - common->outputs[j]) / dx;
				if(!isfinite(d)){
					error = 1;
					break;
				}
				common->jacobian[j*n + c] = d;
			}
			if(!error)break;
		}
		if(error)break;
	}
	ASC_FREE(scratch);
	return error;
}

/*------------------------------------------------------------------------------
  BLACK BOX CACHE
*/


static int g_cbbccount = 0;
/* count of currently live BlackBoxCache objects */
static int g_bbccurrent = 0;

/** Return number of currently live cache objects. */
int BlackBoxCacheAlive(void) {
	return g_bbccurrent;
}

#define JACMAGIC -3.141592071828
struct BlackBoxCache *CreateBlackBoxCache(
	int32 inputsLen,
	int32 outputsLen,
	struct gl_list_t *argListNames,
	struct Name *dataName,
	struct ExternalFunc *efunc
)
{
	struct BlackBoxCache *b = (struct BlackBoxCache *)ascmalloc(sizeof(struct BlackBoxCache));
	g_cbbccount++;
	g_bbccurrent++;
	b->count = g_cbbccount;
 	b->interp.task = bb_none;
	b->interp.status = calc_all_ok;
	b->interp.user_data = NULL;
	b->argListNames = DeepCopySpecialList(argListNames,(CopyFunc)CopyName);
	b->dataName = CopyName(dataName);
	b->inputsLen = inputsLen;
	b->outputsLen = outputsLen;
	b->jacobianLen = inputsLen*outputsLen;
	b->hessianLen = 0; /* FIXME. */
	b->inputs = (double *)ascmalloc(inputsLen*sizeof(double));
	b->inputsJac = (double *)ascmalloc(inputsLen*sizeof(double));
	b->outputs = (double *)ascmalloc(outputsLen*sizeof(double));
	b->outputsJac = ASC_NEW_ARRAY(double,outputsLen);
	b->valuesValid = b->jacobianValid = 0;
	b->outputVars = outputsLen > 0 ? (struct Instance **)ascmalloc(outputsLen*sizeof(struct Instance *)) : NULL;
	b->jacobian = (double*)ascmalloc(outputsLen*inputsLen*sizeof(double)+sizeof(double));
	b->jacobian[outputsLen*inputsLen] = JACMAGIC;
	b->hessian = NULL;
	b->residCount = 0;
	b->gradCount = 0;
	b->refCount = 1;
	b->efunc = efunc;
	for(int32 i = 0; i < outputsLen; ++i){
		if(b->outputVars){
			b->outputVars[i] = NULL;
		}
	}
	return b;
}

void InitBBox(struct Instance *context, struct BlackBoxCache *b){
	ExtBBoxInitFunc * init;
	REL_ERRORLIST err = REL_ERRORLIST_EMPTY;
	unsigned long nbr, br;
	struct gl_list_t *tmp;

	struct gl_list_t *arglist;
	struct Instance *data;

	/* fish up data from name. */
	if (b->dataName != NULL) {
		tmp = FindInstances(context,b->dataName,&err);
		assert(tmp != NULL);
		assert(gl_length(tmp) == 1);
		data = (struct Instance *)gl_fetch(tmp,1);
		gl_destroy(tmp);
		assert(data != NULL);
	} else {
		data = NULL;
	}

	/* convert arglistnames to arglist. */
#if BBDEBUG
    WriteNamesInList2D(ASCERR, b->argListNames, ", ", "\n");
#endif
	nbr = gl_length(b->argListNames);
	arglist = gl_create(nbr);
	for (br = 1; br <= nbr; br++) {
		tmp = (struct gl_list_t *)gl_fetch(b->argListNames,br);
		tmp = FindInstancesFromNames(context,tmp,&err);
		assert(tmp != NULL);
		gl_append_ptr(arglist,tmp);
	}
	if(b->outputVars && b->outputsLen > 0){
		long out = (long)b->outputsLen;
		for(br = nbr; br >= 1 && out > 0; --br){
			struct gl_list_t *ilist = (struct gl_list_t *)gl_fetch(arglist, br);
			unsigned long len = gl_length(ilist);
			while(len > 0 && out > 0){
				b->outputVars[out - 1] = (struct Instance *)gl_fetch(ilist, len);
				--out;
				--len;
			}
		}
	}

	/* The callback's DATA may have changed since the previous init. */
	b->valuesValid = b->jacobianValid = 0;
	init = GetInitFunc(b->efunc);
	b->interp.task = bb_first_call;
	(*init)( &(b->interp), data, arglist);
	b->interp.task = bb_none;
	/* free the temporary argument lists now no longer needed */
	for (br = 1; br <= nbr; ++br) {
		struct gl_list_t *ilist = (struct gl_list_t *)gl_fetch(arglist, br);
		gl_destroy(ilist);
	}
	gl_destroy(arglist);
}


int32 BlackBoxCacheInputsLen(struct BlackBoxCache *b){
	assert(b != NULL);
	return b->inputsLen;
}


void AddRefBlackBoxCache(struct BlackBoxCache *b){
	assert(b != NULL);
	(b->refCount)++;
}


static void DestroyBlackBoxCache(struct relation *rel, struct BlackBoxCache *b){
	struct ExternalFunc *efunc;
	ExtBBoxFinalFunc *final;
	assert(b != NULL);
	if (b->jacobian[b->outputsLen*b->inputsLen] != JACMAGIC)
	{
		ERROR_REPORTER_HERE(ASC_PROG_WARNING, "Jacobian overrun detected while destroying BlackBoxCache. Debug the user blackbox implementation.\n");
	}
#if BBDEBUG
	FPRINTF(ASCERR,"DestroyBlackBoxCache(%p,%p): destroying %d\n",rel,b,b->count);
#endif
	ascfree(b->inputs);
	ascfree(b->inputsJac);
	ascfree(b->outputs);
	ascfree(b->outputsJac);
	ascfree(b->outputVars);
	ascfree(b->jacobian);
	DeepDestroySpecialList(b->argListNames,(DestroyFunc)DestroyName);
	b->argListNames = NULL;
	DestroyName(b->dataName);
	b->dataName = NULL;
	b->inputsLen = -(b->inputsLen);
	b->outputsLen = -(b->outputsLen);
	b->jacobianLen = -(b->jacobianLen);
	b->hessianLen = -(b->hessianLen);
	b->inputs = NULL;
	b->inputsJac = NULL;
	b->outputs = NULL;
	b->outputsJac = NULL;
	b->outputVars = NULL;
	b->jacobian = NULL;
	b->hessian = NULL;
	b->residCount = -(b->residCount);
	b->gradCount = -(b->gradCount);
	b->refCount = -3;
	if (rel != NULL) {
		/* rel is null with refcount 0 only when there's a bbox array
		instantiation failure or we're in a weird copy process.
		Either way, we don't need final. */
		efunc = b->efunc;
		final = GetFinalFunc(efunc);
		b->interp.task = bb_last_call;
		(*final)(&(b->interp));
		b->efunc = NULL;
    }
    b->count *= -1;
	/* decrement live cache count */
	g_bbccurrent--;
    ascfree(b);
}


void DeleteRefBlackBoxCache(struct relation *rel, struct BlackBoxCache **b){
	struct BlackBoxCache * d = *b;
	assert(b != NULL && *b != NULL);
	if (d->refCount > 0) {
		(d->refCount)--;
#if BBDEBUG
	FPRINTF(ASCERR,"DeleteRefBlackBoxCache(%p,%p): C#%d refcount reduced to %d in bbox %p\n",rel,d,d->count,d->refCount,b);
#endif
		*b = NULL;
	}
	if (d->refCount == 0) {
#if BBDEBUG
		FPRINTF(ASCERR,"DeleteRefBlackBoxCache(%p,%p): bbc refcount reduced to %d in bbox %p\n",rel,d,d->count,b);
#endif
		DestroyBlackBoxCache(rel,d);
		*b = NULL;
		return;
	}
	if (d->refCount < 0) {
#if BBDEBUG
		FPRINTF(ASCERR, "Attempt to delete BlackBoxCache (%p) too often.\n", *b);
#endif
		*b = NULL;
	}
}
