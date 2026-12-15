/*	ASCEND modelling environment
 Copyright (C) 2006-2011 Carnegie Mellon University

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
*//**
 @file
 Access to the IDA integrator for ASCEND. IDA is a DAE solver that comes
 as part of the GPL-licensed SUNDIALS solver package from LLNL.

 IDA provides the non-linear parts, as well as a number of pluggable linear
 solvers: dense, banded and krylov types.

 We also implement here an EXPERIMENTAL direct sparse linear solver for IDA
 using the ASCEND linsolqr routines.

 @see http://www.llnl.gov/casc/sundials/
 *//*
 by John Pye, May 2006
 */

#define _GNU_SOURCE

#include "ida.h"
#include "idalinear.h"
#include "idaanalyse.h"
#include "idasparse.h"
#include "idatypes.h"
#ifdef ASC_IDA_USE_IDAS
# include "idasens.h"
#endif
#include "idaprec.h"

#include <stdio.h>
#include <stdint.h>
#include "idacalc.h"
#include "idaio.h"
#include "idaboundary.h"

#include <signal.h>
#include <setjmp.h>
#include <fenv.h>
#include <math.h>
#include <float.h>

#ifdef ASC_WITH_MMIO
# include <mmio.h>
#endif

#include <ascend/general/platform.h>
#include <ascend/utilities/error.h>
#include <ascend/utilities/ascSignal.h>
#include <ascend/general/panic.h>
#include <ascend/compiler/instance_enum.h>
#include <ascend/compiler/packages.h>
#include <ascend/solver/solver.h>

#include <ascend/system/slv_client.h>
#include <ascend/system/conditional.h>
#include <ascend/system/bndman.h>
#include <ascend/system/relman.h>
#include <ascend/system/block.h>
#include <ascend/system/slv_stdcalls.h>
#include <ascend/system/jacobian.h>
#include <ascend/system/bndman.h>

#include <ascend/utilities/config.h>
#include <ascend/integrator/integrator.h>

#ifndef IDA_DEBUG
# define IDA_DEBUG 0
#endif
#if !IDA_DEBUG
# undef CONSOLE_DEBUG
# define CONSOLE_DEBUG(...) ((void)0)
#endif

#if IDA_DEBUG
# define MSG CONSOLE_DEBUG
#else
# define MSG(...)
#endif

/* #define FEX_DEBUG */
/* #define SOLVE_DEBUG */
/* #define STATS_DEBUG */
/* #define DESTROY_DEBUG */

/*-------------------------------------------------------------
 SOLVER REGISTRATION
 */

/*
	The following functions are declared static because we don't want them
	ever to be called directly from outside code. Instead, they are call via
	function pointers passed through the ida_register function.
*/
static IntegratorCreateFn integrator_ida_create;
static IntegratorParamsDefaultFn integrator_ida_params_default;
static IntegratorInitialiseFn integrator_ida_initialise;
static IntegratorSolveFn integrator_ida_solve;
static IntegratorFreeFn integrator_ida_free;

static int integrator_ida_get_version(char *buf, size_t buflen){
	if(buf == NULL || buflen == 0){
		return 1;
	}
#ifdef ASC_IDA_KLU
	const char *klu = "with KLU";
#else
	const char *klu = "KLU-less";
#endif
#ifdef ASC_IDA_USE_IDAS
	const char *backend = "IDAS";
#else
	const char *backend = "IDA";
#endif
#ifdef SUNDIALS_VERSION
	snprintf(buf,buflen,"SUNDIALS %s (%s); backend %s; LRSlv; QRSlv",SUNDIALS_VERSION,klu,backend);
#else
	snprintf(buf,buflen,"SUNDIALS %d.%d (%s); backend %s; LRSlv; QRSlv",SUNDIALS_VERSION_MAJOR,SUNDIALS_VERSION_MINOR,klu,backend);
#endif
	return 0;
}

/**
 This data structure contains pointers to the various functions that are
 exposed to libascend in order for ASCEND to drive this solver.
 */
static const IntegratorInternals integrator_ida_internals = {
		integrator_ida_create, integrator_ida_params_default,
		integrator_ida_analyse, integrator_ida_initialise, integrator_ida_solve,
		integrator_ida_write_matrix, integrator_ida_debug, integrator_ida_free,
		INTEG_IDA, "IDA" };

/**
 This function is accessed by libascend when loading this solver. The
 function will register the integrator such that it can then be applied
 to solving problems.
 */
extern ASC_EXPORT int ida_register(void) {
	MSG("Registering IDA...");
	if(integrator_register(&integrator_ida_internals)){
		return 1;
	}
	integrator_register_version("IDA",integrator_ida_get_version);
	return 0;
}

/*-------------------------------------------------------------
 FORWARD DECLS
 */

typedef void ( IntegratorVarVisitorFn)(IntegratorSystem *integ,
		struct var_variable *var, const int *varindx);

/*static IntegratorVarVisitorFn integrator_dae_classify_var;
 static void integrator_visit_system_vars(IntegratorSystem *integ,IntegratorVarVisitorFn *visitor);
 static void integrator_dae_show_var(IntegratorSystem *integ, struct var_variable *var, const int *varindx); */

#ifdef STATS_DEBUG
static int integrator_ida_stats(void *ida_mem, IntegratorIdaStats *s);
#endif

/*-------------------------------------------------------------
 SETUP/TEARDOWN ROUTINES
 */

/**
 Allocate memory inside the IntegratorIdaData structure at
 the time when IDA is assigned to a particular system as its integrator.
 */
static void integrator_ida_create(IntegratorSystem *integ) {
	MSG("ALLOCATING IDA ENGINE DATA");
	IntegratorIdaData *enginedata;
	enginedata = ASC_NEW(IntegratorIdaData);
#ifdef ASC_IDA_USE_IDAS
	enginedata->sens = NULL;
	integ->solve_forward = ida_sens_solve;
#endif
	MSG("enginedata = %p",enginedata);
	enginedata->rellist = NULL;
	enginedata->bndlist = NULL;
	enginedata->nbnds = 0;
	enginedata->boundary_root_tol = NULL;
	enginedata->guardroots = NULL;
	enginedata->guardcontexts = NULL;
	enginedata->nguardroots = 0;
	enginedata->nroots = 0;
	enginedata->safeeval = 0;
	enginedata->warned_minstep_ignored = 0;
	enginedata->event_times = NULL;
	enginedata->event_times_cap = 0;
	enginedata->event_times_count = 0;
	enginedata->event_times_next = 0;
	enginedata->vfilter.matchbits = VAR_SVAR | VAR_INCIDENT | VAR_ACTIVE
			| VAR_FIXED;
	enginedata->vfilter.matchvalue = VAR_SVAR | VAR_INCIDENT | VAR_ACTIVE | 0;
	enginedata->pfree = NULL;

	enginedata->rfilter.matchbits = REL_EQUALITY | REL_INCLUDED | REL_ACTIVE;
	enginedata->rfilter.matchvalue = REL_EQUALITY | REL_INCLUDED | REL_ACTIVE;

	enginedata->flagfn = NULL;
	enginedata->flagfntype = NULL;
	enginedata->flagnamefn = NULL;
#if SUNDIALS_VERSION_MAJOR >= 5
	enginedata->linear_solver = NULL;
	enginedata->matrix = NULL;
	enginedata->sparse = NULL;
	enginedata->allocated_n = 0;
#endif
#if SUNDIALS_VERSION_MAJOR >= 6
	enginedata->sunctx = NULL;
# if SUNDIALS_VERSION_MAJOR >= 7
	if(SUNContext_Create(SUN_COMM_NULL, &enginedata->sunctx)){
# else
	if(SUNContext_Create(NULL, &enginedata->sunctx)){
# endif
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"Failed to create SUNDIALS context for IDA");
	}
#endif

	integ->enginedata = (void *) enginedata;

	integrator_ida_params_default(integ);
}

/**
 Free any memory specifically allocated for use by our ASCEND wrapper for
 the IDA integrator, other than that which the IDA code itself may be
 managing.
 */
static void integrator_ida_free(void *enginedata) {
#ifdef DESTROY_DEBUG
	MSG("DESTROYING IDA engine data at %p",enginedata);
#endif
	IntegratorIdaData *d = (IntegratorIdaData *) enginedata;
	asc_assert(d);
	if (d->pfree) {
		MSG("DESTROYING preconditioner data using fn at %p",d->pfree);
		/* free the preconditioner data, whatever it happens to be */
		(d->pfree)(enginedata);
	}

	ASC_FREE(d->rellist);
	if(d->boundary_root_tol != NULL) ASC_FREE(d->boundary_root_tol);
	if(d->guardroots != NULL){
		ASC_FREE(d->guardroots);
		d->guardroots = NULL;
	}
	if(d->guardcontexts != NULL){
		ASC_FREE(d->guardcontexts);
		d->guardcontexts = NULL;
	}
	if(d->event_times != NULL){
		ASC_FREE(d->event_times);
		d->event_times = NULL;
	}

#if SUNDIALS_VERSION_MAJOR >= 5
	if(d->linear_solver != NULL){
		SUNLinSolFree(d->linear_solver);
		d->linear_solver = NULL;
	}
	if(d->matrix != NULL){
		SUNMatDestroy(d->matrix);
		d->matrix = NULL;
	}
#endif
#if SUNDIALS_VERSION_MAJOR >= 6
	if(d->sunctx != NULL){
		SUNContext_Free(&d->sunctx);
	}
#endif

#ifdef DESTROY_DEBUG
	MSG("Now destroying the enginedata");
#endif
	ida_sparse_free(d);
	ASC_FREE(d);
#ifdef DESTROY_DEBUG
	MSG("enginedata freed");
#endif
}

static int integrator_ida_initialise(IntegratorSystem *integ){
	int qrslv_index;

	if(!integrator_has_initial_relations(integ)){
		return 0;
	}
	if(!solver_engine_named("QRSlv") && package_load("qrslv", NULL) != 0){
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"Unable to load QRSlv for IDA initialization solve");
		return 1;
	}
	qrslv_index = slv_lookup_client("QRSlv");
	if(qrslv_index < 0){
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"QRSlv is unavailable for IDA initialization solve");
		return 2;
	}
#ifdef ASC_IDA_USE_IDAS
	if(integrator_ida_enginedata(integ)->sens){
		return integrator_initialise_with_hook(integ, qrslv_index, ida_sens_initial);
	}
#endif
	return integrator_initialise_with_solver(integ, qrslv_index);
}

IntegratorIdaData *integrator_ida_enginedata(IntegratorSystem *integ) {
	IntegratorIdaData *d;
	assert(integ!=NULL);
	assert(integ->enginedata!=NULL);
	assert(integ->engine==INTEG_IDA);
	d = ((IntegratorIdaData *) (integ->enginedata));
	return d;
}

/*-------------------------------------------------------------
 PARAMETERS FOR IDA
 */

/**
 Here the full set of parameters is defined, along with upper/lower bounds,
 etc. The values are stuck into the integ->params structure.

 To add a new parameter, first give it a name IDA_PARAM_* in enum ida_parameters in
 idatypes.h. Then add a slv_param_*(...) statement below to define the type, description and range
 for the new parameter.

 @return 0 on success
 */
static int integrator_ida_params_default(IntegratorSystem *integ) {
	asc_assert(integ!=NULL);
	asc_assert(integ->engine==INTEG_IDA);
	slv_parameters_t *p;
	p = &(integ->params);

	slv_destroy_parms(p);

	if (p->parms == NULL) {
		MSG("params NULL");
		p->parms = ASC_NEW_ARRAY(struct slv_parameter, IDA_PARAMS_SIZE);
		if (p->parms == NULL)
			return -1;
		p->dynamic_parms = 1;
	} else {
		MSG("params not NULL");
	}

	/* reset the number of parameters to zero so that we can check it at the end */
	p->num_parms = 0;

	slv_param_bool(p, IDA_PARAM_STATS,
		(SlvParameterInitBool) {{"stats", "Report IDA statistics", 1,
		"Report solver selection and counters before consistency/integration resets."}, FALSE});

	slv_param_bool(p,IDA_PARAM_AUTODIFF,
		(SlvParameterInitBool) { {"autodiff"
						,"Use auto-diff?",1
						,"Use automatic differentiation of expressions (1) or use numerical derivatives (0)"
			}, TRUE}
	);

	slv_param_char(p,IDA_PARAM_CALCIC
		,(SlvParameterInitChar) { {"calcic"
				,"Initial conditions calcuation",1
				,"Use specified values of ydot to solve for inital y (Y),"
				" or use the the values of the differential variables (yd) to solve"
				" for the pure algebraic variables (ya) along with the derivatives"
				" of the differential variables (yddot) (YA_YDP), or else don't solve"
				" the intial conditions at all (NONE). See IDA manual p 41 (IDASetId)"
		}, "YA_YDP"}, (char *[]) {"Y", "YA_YDP", "NONE",NULL}
	);

	slv_param_bool(p,IDA_PARAM_SAFEEVAL
		,(SlvParameterInitBool) { {"safeeval"
				,"Use safe evaluation?",1
				,"Use 'safe' function evaluation routines (TRUE) or allow ASCEND to "
				"throw SIGFPE errors which will then halt integration."
			}, FALSE}
	);

	slv_param_bool(p,IDA_PARAM_ATOLVECT
		,(SlvParameterInitBool) { {"atolvect"
				,"Use 'ode_atol' values as specified?",1
				,"If TRUE, values of 'ode_atol' are taken from your model and used "
				" in the integration. If FALSE, a scalar absolute tolerance value"
				" is shared by all variables. See IDA manual, section 5.5.1"
			}, TRUE}
	);

	slv_param_real(p,IDA_PARAM_ATOL
		,(SlvParameterInitReal) { {"atol"
				,"Scalar absolute error tolerance",1
				,"Value of the scalar absolute error tolerance. See also 'atolvect'."
				" See IDA manual, sections 5.5.1 and 5.5.2 'Advice on choice and use of tolerances'"
			}, 1e-5, 0, 1e10}
	);

	slv_param_real(p,IDA_PARAM_RTOL
		,(SlvParameterInitReal) { {"rtol"
				,"Scalar relative error tolerance",1
				,"Value of the scalar relative error tolerance. (Note that for IDA,"
				" it's not possible to set per-variable relative tolerances as it is"
				" with LSODE)."
				" See IDA manual, section 5.5.2 'Advice on choice and use of tolerances'"
			}, 1e-4, 0, 1}
	);

	slv_param_char(p,IDA_PARAM_LINSOLVER
		,(SlvParameterInitChar) { {"linsolver"
				,"Linear solver",1
				,"See IDA manual, section 5.5.3. Choose 'ASCEND' to use the linsolqr"
				" direct linear solver bundled with ASCEND, 'DENSE' to use the dense"
				" solver bundled with IDA, KLU for optional sparse direct solving (requires autodiff),"
				" or AUTO to select KLU when available with autodiff, at least 64 unknowns"
				" and at most 10% structural density, otherwise DENSE,"
				" or one of the Krylov solvers SPGMR, SPBCG"
				" or SPTFQMR (which still need preconditioners to be implemented"
				" before they can be very useful."
			}, "AUTO"}, (char *[]) {"AUTO","ASCEND","DENSE","KLU","BAND","SPGMR","SPBCG","SPTFQMR",NULL}
	);

	slv_param_int(p,IDA_PARAM_MAXL
		,(SlvParameterInitInt) { {"maxl"
				,"Maximum Krylov dimension",0
				,"The maximum dimension of Krylov space used by the linear solver"
				" (for SPGMR, SPBCG, SPTFQMR) with IDA. See IDA manual section 5.5."
				" The default of 0 results in IDA using its internal default, which"
				" is currently a value of 5."
			}, 0, 0, 20}
	);

	slv_param_int(p,IDA_PARAM_MAXORD
		,(SlvParameterInitInt) { {"maxord"
				,"Maximum order of linear multistep method",0
				,"The maximum order of the linear multistep method with IDA. See"
				" IDA manual p 38."
			}, 5, 1, 5}
	);

	slv_param_bool(p,IDA_PARAM_GSMODIFIED
		,(SlvParameterInitBool) { {"gsmodified"
				,"Gram-Schmidt Orthogonalisation Scheme", 2
				,"TRUE = GS_MODIFIED, FALSE = GS_CLASSICAL. See IDA manual section"
				" 5.5.6.6. Only applies when linsolve=SPGMR is selected."
			}, TRUE}
	);

	slv_param_int(p,IDA_PARAM_MAXNCF
		,(SlvParameterInitInt) { {"maxncf"
				,"Max nonlinear solver convergence failures per step", 2
				,"Maximum number of allowable nonlinear solver convergence failures"
				" on one step. See IDA manual section 5.5.6.1."
			}, 10,0,1000}
	);

	slv_param_char(p,IDA_PARAM_PREC
		,(SlvParameterInitChar) { {"prec"
				,"Preconditioner",1
				,"See IDA manual, section section 5.6.8."
			},"NONE"}, (char *[]) {"NONE","JACOBI","DIAG",NULL}
	);

	slv_param_int(p,IDA_PARAM_ZENO_NCYCLES
		,(SlvParameterInitInt) { {"zeno_ncycles"
				,"Boundary events in window before stopping",2
				,"Stop integration if at least this many boundary-triggered"
				" reconfiguration events occur within 'zeno_duration'."
			}, 20, 0, 1000000}
	);

	slv_param_real(p,IDA_PARAM_ZENO_DURATION
		,(SlvParameterInitReal) { {"zeno_duration"
				,"Event accumulation time window",2
				,"Window in independent-variable units used with"
				" 'zeno_ncycles' to detect rapidly accumulating boundary events."
			}, 1e-4, 0.0, 1e20}
	);

	slv_param_bool(p,IDA_PARAM_DIAGNOSTICS
		,(SlvParameterInitBool) { {"diagnostics"
				,"Print IDA preflight diagnostics?",2
				,"Emit a concise structural and DAE-partitioning report during"
				" IDA analyse() before time integration begins."
			}, FALSE}
	);

	asc_assert(p->num_parms == IDA_PARAMS_SIZE);

	MSG("Created %d params", p->num_parms);

	return 0;
}

static int ida_prepare_event_window(IntegratorSystem *integ){
	IntegratorIdaData *enginedata = integrator_ida_enginedata(integ);
	int ncycles = SLV_PARAM_INT(&(integ->params), IDA_PARAM_ZENO_NCYCLES);

	if(ncycles <= 1){
		if(enginedata->event_times != NULL){
			ASC_FREE(enginedata->event_times);
			enginedata->event_times = NULL;
		}
		enginedata->event_times_cap = 0;
		enginedata->event_times_count = 0;
		enginedata->event_times_next = 0;
		return 0;
	}

	if(enginedata->event_times_cap != ncycles || enginedata->event_times == NULL){
		if(enginedata->event_times != NULL){
			ASC_FREE(enginedata->event_times);
		}
		enginedata->event_times = ASC_NEW_ARRAY(realtype, ncycles);
		if(enginedata->event_times == NULL){
			ERROR_REPORTER_HERE(ASC_PROG_ERR,
				"Unable to allocate IDA event accumulation buffer");
			enginedata->event_times_cap = 0;
			return 1;
		}
		enginedata->event_times_cap = ncycles;
	}

	enginedata->event_times_count = 0;
	enginedata->event_times_next = 0;
	return 0;
}

static int ida_check_event_accumulation(IntegratorSystem *integ, realtype event_time){
	IntegratorIdaData *enginedata = integrator_ida_enginedata(integ);
	int ncycles = SLV_PARAM_INT(&(integ->params), IDA_PARAM_ZENO_NCYCLES);
	realtype duration = SLV_PARAM_REAL(&(integ->params), IDA_PARAM_ZENO_DURATION);
	realtype oldest_time;

	if(ncycles <= 1 || duration <= 0.0){
		return 0;
	}
	if(enginedata->event_times == NULL || enginedata->event_times_cap != ncycles){
		if(ida_prepare_event_window(integ) != 0){
			return 1;
		}
	}

	if(enginedata->event_times_count < enginedata->event_times_cap){
		enginedata->event_times[enginedata->event_times_count++] = event_time;
		enginedata->event_times_next = enginedata->event_times_count % enginedata->event_times_cap;
		if(enginedata->event_times_count < enginedata->event_times_cap){
			return 0;
		}
	}else{
		enginedata->event_times[enginedata->event_times_next] = event_time;
		enginedata->event_times_next = (enginedata->event_times_next + 1) % enginedata->event_times_cap;
	}

	oldest_time = enginedata->event_times[enginedata->event_times_next];
	if(event_time - oldest_time <= duration){
		ERROR_REPORTER_HERE(ASC_USER_ERROR,
			"Event accumulation detected near t = %.8g: %d boundary events occurred within %.8g time units",
			event_time, ncycles, duration);
		return 1;
	}
	return 0;
}

/*******************************************
 * SOLVE SETUP FUNCTIONS
 *******************************************/

/* Counters are emitted before IDAReInit resets them, including IC work. */
static void ida_report_stats(IntegratorSystem *integ, void *mem, const char *phase){
	long steps=0, residuals=0, setups=0, jac=0, nonlinear=0, failures=0, errfails=0;
	if(!mem || !SLV_PARAM_BOOL(&integ->params, IDA_PARAM_STATS)) return;
	if(IDAGetNumSteps(mem, &steps) != IDA_SUCCESS) return;
	IDAGetNumResEvals(mem, &residuals);
	IDAGetNumLinSolvSetups(mem, &setups);
	if(((IntegratorIdaData *)integ->enginedata)->linear_solver) IDAGetNumJacEvals(mem, &jac);
	IDAGetNumNonlinSolvIters(mem, &nonlinear);
	IDAGetNumNonlinSolvConvFails(mem, &failures);
	IDAGetNumErrTestFails(mem, &errfails);
	fprintf(stderr, "IDA stats phase=%s t=%.17g steps=%ld residuals=%ld setups=%ld jacobians=%ld nonlinear=%ld convergence_failures=%ld error_failures=%ld\n",
		phase, integrator_get_t(integ), steps, residuals, setups, jac, nonlinear, failures, errfails);
#ifdef ASC_IDA_KLU
	IntegratorIdaData *d = integ->enginedata;
	if(d->sparse && d->linear_solver){
		sun_klu_numeric *numeric = SUNLinSol_KLUGetNumeric(d->linear_solver);
		sun_klu_common *common = SUNLinSol_KLUGetCommon(d->linear_solver);
		if(numeric) fprintf(stderr, "IDA KLU factors phase=%s L_nnz=%lld U_nnz=%lld offdiag_nnz=%lld blocks=%lld peak_bytes=%zu\n",
			phase, (long long)numeric->lnz, (long long)numeric->unz,
			(long long)numeric->nzoff, (long long)numeric->nblocks, common->mempeak);
	}
#endif
}

int ida_load_rellist(IntegratorSystem *integ) {
	IntegratorIdaData *enginedata;
	struct rel_relation **rels;
	int i, j, n_solverrels, n_active_rels;

	enginedata = integrator_ida_enginedata(integ);

	n_solverrels = slv_get_num_solvers_rels(integ->system);
	n_active_rels = slv_count_solvers_rels(integ->system, &integrator_ida_rel);
	rels = slv_get_solvers_rel_list(integ->system);

	if (enginedata->rellist != NULL) {
		ASC_FREE(enginedata->rellist);
		enginedata->rellist = NULL;
	}

	enginedata->rellist
			= ASC_NEW_ARRAY(struct rel_relation *, n_active_rels);

#ifdef SOLVE_DEBUG
	MSG("rels matchbits:  0x%x",integrator_ida_rel.matchbits);
	MSG("rels matchvalue: 0x%x",integrator_ida_rel.matchvalue);

	MSG("Number of relations: %d",n_solverrels);
	MSG("Number of active relations: %d",n_active_rels);
	MSG("Number of dependent vars: %d",integ->n_y);
	MSG("Number of boundaries: %d",enginedata->nbnds);
#endif


	j = 0;
	for (i = 0; i < n_solverrels; ++i) {
		if (rel_apply_filter(rels[i], &integrator_ida_rel)) {
#ifdef SOLVE_DEBUG
			relname = rel_make_name(integ->system, rels[i]);
			MSG("rel '%s': 0x%x", relname, rel_flags(rels[i]));
			ASC_FREE(relname);
#endif
			enginedata->rellist[j++] = rels[i];
		}
	}

	asc_assert(j == n_active_rels);
	enginedata->nrels = n_active_rels;

	if (enginedata->nrels != integ->n_y) {
		ERROR_REPORTER_HERE(ASC_USER_ERROR
				,"Integration problem is not square (%d active rels, %d vars)"
				,n_active_rels, integ->n_y
		);
		return 1; /* failure */
	}

	return 0;
}

/*
 * Retrieve initial values from the system
 */
int ida_retrieve_IVs(IntegratorSystem *integ, realtype t0, N_Vector y0,
		N_Vector yp0) {

#ifdef SOLVE_DEBUG
	char *varname;
	char diffname[100];
	int i;
	MSG("RETRIEVING INITIAL VALUES:");
	MSG("t0 = %f",t0);
#endif

	integrator_get_y(integ, NV_DATA_S(y0));
	integrator_get_ydot(integ, NV_DATA_S(yp0));

#ifdef SOLVE_DEBUG
	fprintf(stderr, "index\t%25s\t%25s\n", "y", "ydot");
	for (i = 0; i < integ->n_y; ++i) {
		varname = var_make_name(integ->system, integ->y[i]);
		fprintf(stderr, "%d\t%15s=%10f\t", i, varname, NV_Ith_S(y0,i));

		if (integ->ydot[i]) {
			ASC_FREE(varname);
			varname = var_make_name(integ->system, integ->ydot[i]);
			fprintf(stderr, "%15s=%10f\t\n", varname, NV_Ith_S(yp0,i));
		} else {
			snprintf(diffname,sizeof(diffname),"diff(%s)",varname);
			fprintf(stderr,"%15s=%10f\t\n",diffname,NV_Ith_S(yp0,i));
		}
		ASC_FREE(varname);
	}
#endif

	return 0;
}

static int ida_refresh_bnd_cond_states(IntegratorSystem *integ, int **states, int *nstates){
	IntegratorIdaData *enginedata;
	int nbnds, i;

	if(integ == NULL || states == NULL || nstates == NULL){
		return 1;
	}

	enginedata = integrator_ida_enginedata(integ);
	nbnds = enginedata != NULL ? enginedata->nbnds : 0;

	if(nbnds <= 0){
		if(*states != NULL){
			ASC_FREE(*states);
			*states = NULL;
		}
		*nstates = 0;
		return 0;
	}

	if(*states == NULL || *nstates != nbnds){
		if(*states != NULL){
			ASC_FREE(*states);
		}
		*states = ASC_NEW_ARRAY_CLEAR(int, nbnds);
		if(*states == NULL){
			*nstates = 0;
			return 1;
		}
		*nstates = nbnds;
	}

	for(i = 0; i < nbnds; ++i){
		struct bnd_boundary *bnd = enginedata->bndlist[i];
		(*states)[i] = bnd_ida_crossed(bnd) ? bnd_ida_value(bnd)
			: bndman_calc_satisfied(bnd);
	}

	return 0;
}

/*
 * Assign internal memory for the appropriate sundials version and error
 * tolerance parameter settings.
 */
int ida_malloc(IntegratorSystem *integ, void *ida_mem, realtype t0,
		N_Vector y0, N_Vector yp0) {
	int flag;
	N_Vector abstolvect;
	realtype reltol, abstol;

	/* relative error tolerance */
	reltol = SLV_PARAM_REAL(&(integ->params),IDA_PARAM_RTOL);
	MSG("rtol = %8.2e",reltol);


#if SUNDIALS_VERSION_MAJOR >= 5
	flag = IDAInit(ida_mem, &integrator_ida_fex, t0, y0 ,yp0);
#endif

	if (flag == IDA_MEM_NULL) {
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"ida_mem is NULL");
		return 2;
	} else if (flag == IDA_MEM_FAIL) {
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"Unable to allocate memory (IDAInit)");
		return 3;
	} else if (flag == IDA_ILL_INPUT) {
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"Invalid input to IDAInit");
		return 4;
	}

#if SUNDIALS_VERSION_MAJOR >= 5
	MSG("Assigning tolerances...");
	/* assign tolerances */
	if(SLV_PARAM_BOOL(&(integ->params),IDA_PARAM_ATOLVECT)) {
		MSG("using vector of atol values");
#if SUNDIALS_VERSION_MAJOR >= 6
		{
			IntegratorIdaData *enginedata = integrator_ida_enginedata(integ);
			abstolvect = N_VNew_Serial(integ->n_y, enginedata->sunctx);
		}
#else
		abstolvect = N_VNew_Serial(integ->n_y);
#endif
		if(!abstolvect) return 3;
		integrator_get_atol(integ,NV_DATA_S(abstolvect));
		flag = IDASVtolerances(ida_mem, reltol, abstolvect);
		N_VDestroy_Serial(abstolvect);
	} else {
		/* scalar tolerances */
		abstol = SLV_PARAM_REAL(&(integ->params),IDA_PARAM_ATOL);
		MSG("using scalar atol value = %8.2e",abstol);
		flag = IDASStolerances(ida_mem, reltol, abstol);
	}
#endif

	return flag;
}

/*
 * Set parameter inputs for step size, the linear solver module and preconditioner
 */
int ida_set_optional_inputs(IntegratorSystem *integ, void *ida_mem, N_Vector y0) {
	int flag;
	const char *linsolver;
	const char *selection_reason = "explicit";
	size_t structural_nnz = SIZE_MAX;
	char *pname = NULL;
	int maxl;
	const IntegratorIdaPrec *prec = NULL;

	IntegratorIdaData *enginedata = integ->enginedata;

#if SUNDIALS_VERSION_MAJOR >= 7
	/* IDASetErrHandlerFn was removed in SUNDIALS 7; use default context-based handling. */
#elif SUNDIALS_VERSION_MAJOR >= 5
	if((flag = IDASetErrHandlerFn(ida_mem, &integrator_ida_error, (void *) integ)) != IDA_SUCCESS) return flag;
#endif
#if SUNDIALS_VERSION_MAJOR >= 5
	if((flag = IDASetUserData(ida_mem, (void *)integ)) != IDA_SUCCESS) return flag;
#endif
	if((flag = IDASetMaxStep(ida_mem, integrator_get_maxstep(integ))) != IDA_SUCCESS) return flag;
	if((flag = IDASetInitStep(ida_mem, integrator_get_stepzero(integ))) != IDA_SUCCESS) return flag;
	if((flag = IDASetMaxNumSteps(ida_mem, integrator_get_maxsubsteps(integ))) != IDA_SUCCESS) return flag;
	if (integrator_get_minstep(integ) > 0 && !enginedata->warned_minstep_ignored) {
		ERROR_REPORTER_HERE(ASC_PROG_NOTE,"IDA does not support minstep (ignored)\n");
		enginedata->warned_minstep_ignored = 1;
	}

	MSG("MAXNCF = %d",SLV_PARAM_INT(&integ->params,IDA_PARAM_MAXNCF));
	if((flag = IDASetMaxConvFails(ida_mem, SLV_PARAM_INT(&integ->params,IDA_PARAM_MAXNCF))) != IDA_SUCCESS) return flag;

	MSG("MAXORD = %d",SLV_PARAM_INT(&integ->params,IDA_PARAM_MAXORD));
	if((flag = IDASetMaxOrd(ida_mem, SLV_PARAM_INT(&integ->params,IDA_PARAM_MAXORD))) != IDA_SUCCESS) return flag;

	/* there's no capability for setting *minimum* step size in IDA */

	if (enginedata->pfree) {
		(enginedata->pfree)(enginedata);
	}
#if SUNDIALS_VERSION_MAJOR >= 5
	if (enginedata->linear_solver != NULL) {
		SUNLinSolFree(enginedata->linear_solver);
		enginedata->linear_solver = NULL;
	}
	if (enginedata->matrix != NULL) {
		SUNMatDestroy(enginedata->matrix);
		enginedata->matrix = NULL;
	}
#endif

	ida_sparse_free(enginedata);

	/* attach linear solver module, using the default value of maxl */
	linsolver = SLV_PARAM_CHAR(&(integ->params),IDA_PARAM_LINSOLVER);
	MSG("ASSIGNING LINEAR SOLVER '%s'",linsolver);
	if(strcmp(linsolver, "AUTO") == 0){
		if(ida_auto_select(integ, SLV_PARAM_BOOL(&integ->params, IDA_PARAM_AUTODIFF), &linsolver, &selection_reason, &structural_nnz)) return 5;
	}
	if (strcmp(linsolver, "ASCEND") == 0) {
		ERROR_REPORTER_HERE(ASC_PROG_WARNING
			,"The experimental ASCEND direct linear solver is unavailable with SUNDIALS %d; using DENSE instead"
			,SUNDIALS_VERSION_MAJOR
		);
		linsolver = "DENSE";
		selection_reason = "compatibility-fallback";
	}

	if (strcmp(linsolver, "KLU") == 0) {
#ifndef ASC_IDA_KLU
		ERROR_REPORTER_HERE(ASC_USER_ERROR, "IDA KLU was requested but this build has no KLU support");
		return 5;
#else
		if(!SLV_PARAM_BOOL(&(integ->params), IDA_PARAM_AUTODIFF)){
			ERROR_REPORTER_HERE(ASC_USER_ERROR, "IDA KLU requires autodiff=true");
			return 5;
		}
		if(ida_sparse_build(integ)) return 5;
# if SUNDIALS_VERSION_MAJOR >= 6
		enginedata->linear_solver = SUNLinSol_KLU(y0, enginedata->matrix, enginedata->sunctx);
# else
		enginedata->linear_solver = SUNLinSol_KLU(y0, enginedata->matrix);
# endif
		if(!enginedata->linear_solver) return 5;
		enginedata->linear_solver->ops->setup = ida_klu_setup;
		flag = IDASetLinearSolver(ida_mem, enginedata->linear_solver, enginedata->matrix);
		if(flag != IDALS_SUCCESS) return 5;
		flag = IDASetJacFn(ida_mem, ida_sparse_jac);
		if(flag != IDALS_SUCCESS) return 6;
		enginedata->flagfntype = "IDAKLU";
		enginedata->flagfn = &IDAGetLastLinFlag;
		enginedata->flagnamefn = &IDAGetLinReturnFlagName;
#endif
	} else if (strcmp(linsolver, "DENSE") == 0) {
		MSG("DENSE DIRECT SOLVER, size = %d",integ->n_y);
#if SUNDIALS_VERSION_MAJOR >= 6
		enginedata->matrix = SUNDenseMatrix(integ->n_y, integ->n_y, enginedata->sunctx);
		if(!enginedata->matrix) return 5;
		enginedata->linear_solver = SUNLinSol_Dense(y0, enginedata->matrix, enginedata->sunctx);
#else
		enginedata->matrix = SUNDenseMatrix(integ->n_y, integ->n_y);
		if(!enginedata->matrix) return 5;
		enginedata->linear_solver = SUNLinSol_Dense(y0, enginedata->matrix);
#endif
		if (enginedata->matrix == NULL) {
			ERROR_REPORTER_HERE(ASC_PROG_ERR,"Failed to allocate SUNMatrix for IDA");
			return 5;
		}
		if (enginedata->linear_solver == NULL) {
			ERROR_REPORTER_HERE(ASC_PROG_ERR,"Failed to allocate dense SUNLinearSolver for IDA");
			return 5;
		}
		flag = IDASetLinearSolver(ida_mem, enginedata->linear_solver, enginedata->matrix);
		if (flag != IDALS_SUCCESS) {
			ERROR_REPORTER_HERE(ASC_PROG_ERR,"Failed to attach dense linear solver to IDA");
			return 5;
		}

		if (SLV_PARAM_BOOL(&(integ->params),IDA_PARAM_AUTODIFF)) {
			MSG("USING AUTODIFF");
			flag = IDASetJacFn(ida_mem, &integrator_ida_djex);
			if (flag != IDALS_SUCCESS) {
				ERROR_REPORTER_HERE(ASC_PROG_ERR,"Failed IDASetJacFn");
				return 6;
			}
		} else {
			MSG("USING NUMERICAL DIFF");
		}

		enginedata->flagfntype = "IDADENSE";
		enginedata->flagfn = &IDAGetLastLinFlag;
		enginedata->flagnamefn = &IDAGetLinReturnFlagName;
	} else {
		/* remaining methods are all SPILS */
		MSG("IDA SPILS");

		maxl = SLV_PARAM_INT(&(integ->params),IDA_PARAM_MAXL);
		MSG("maxl = %d",maxl);

		/* what preconditioner? */
		pname = SLV_PARAM_CHAR(&(integ->params),IDA_PARAM_PREC);
		if (strcmp(pname, "NONE") == 0) {
			prec = NULL;
		} else if (strcmp(pname, "JACOBI") == 0 || strcmp(pname, "DIAG") == 0) {
			prec = &prec_jacobi;
		} else {
			ERROR_REPORTER_HERE(ASC_PROG_ERR,"Invalid preconditioner choice '%s'",pname);
			return 7;
		}

		/* which SPILS linear solver? */
		if (strcmp(linsolver, "SPGMR") == 0) {
			MSG("IDA SPGMR");
#if SUNDIALS_VERSION_MAJOR >= 6
			enginedata->linear_solver = SUNLinSol_SPGMR(y0, prec ? SUN_PREC_LEFT : SUN_PREC_NONE, maxl, enginedata->sunctx);
#else
			enginedata->linear_solver = SUNLinSol_SPGMR(y0, prec ? SUN_PREC_LEFT : SUN_PREC_NONE, maxl);
#endif
			flag = enginedata->linear_solver == NULL ? IDALS_MEM_FAIL : IDASetLinearSolver(ida_mem, enginedata->linear_solver, NULL);
		} else if (strcmp(linsolver, "SPBCG") == 0) {
			MSG("IDA SPBCG");
#if SUNDIALS_VERSION_MAJOR >= 6
			enginedata->linear_solver = SUNLinSol_SPBCGS(y0, prec ? SUN_PREC_LEFT : SUN_PREC_NONE, maxl, enginedata->sunctx);
#else
			enginedata->linear_solver = SUNLinSol_SPBCGS(y0, prec ? SUN_PREC_LEFT : SUN_PREC_NONE, maxl);
#endif
			flag = enginedata->linear_solver == NULL ? IDALS_MEM_FAIL : IDASetLinearSolver(ida_mem, enginedata->linear_solver, NULL);
		} else if (strcmp(linsolver, "SPTFQMR") == 0) {
			MSG("IDA SPTFQMR");
#if SUNDIALS_VERSION_MAJOR >= 6
			enginedata->linear_solver = SUNLinSol_SPTFQMR(y0, prec ? SUN_PREC_LEFT : SUN_PREC_NONE, maxl, enginedata->sunctx);
#else
			enginedata->linear_solver = SUNLinSol_SPTFQMR(y0, prec ? SUN_PREC_LEFT : SUN_PREC_NONE, maxl);
#endif
			flag = enginedata->linear_solver == NULL ? IDALS_MEM_FAIL : IDASetLinearSolver(ida_mem, enginedata->linear_solver, NULL);
		} else {
			ERROR_REPORTER_HERE(ASC_PROG_ERR,"Unknown IDA linear solver choice '%s'",linsolver);
			return 8;
		}

		if (prec) {
			/* assign the preconditioner to the linear solver */
			(prec->pcreate)(integ);
			IDASetPreconditioner(ida_mem,prec->psetup,prec->psolve);
			MSG("PRECONDITIONER = %s",pname);
		} else {
			MSG("No preconditioner");
		}

		enginedata->flagfntype = "IDASPILS";
		enginedata->flagfn = &IDAGetLastLinFlag;
		enginedata->flagnamefn = &IDAGetLinReturnFlagName;
		if (flag == IDALS_MEM_NULL) {
			ERROR_REPORTER_HERE(ASC_PROG_ERR,"ida_mem is NULL");
			return 9;
		} else if (flag == IDALS_MEM_FAIL) {
			ERROR_REPORTER_HERE(ASC_PROG_ERR,"Unable to allocate IDA linear solver");
			return 9;
		}


		/* assign the J*v function */
		if (SLV_PARAM_BOOL(&(integ->params),IDA_PARAM_AUTODIFF)) {
			MSG("USING AUTODIFF");
			flag = IDASetJacTimes(ida_mem, NULL, &integrator_ida_jvex);
			if (flag < 0) {
				ERROR_REPORTER_HERE(ASC_PROG_ERR,"ida_mem is NULL");
				return 10;
			}
		} else {
			MSG("USING NUMERICAL DIFF");
		}

		if (strcmp(linsolver, "SPGMR") == 0) {
			/* select Gram-Schmidt orthogonalisation */
			if (SLV_PARAM_BOOL(&(integ->params),IDA_PARAM_GSMODIFIED)) {
				MSG("USING MODIFIED GS");
				flag = SUNLinSol_SPGMRSetGSType(enginedata->linear_solver, SUN_MODIFIED_GS);
				if (flag != SUNLS_SUCCESS) {
					ERROR_REPORTER_HERE(ASC_PROG_ERR,"Failed to set GS_MODIFIED");
					return 11;
				}
			} else {
				MSG("USING CLASSICAL GS");
				flag = SUNLinSol_SPGMRSetGSType(enginedata->linear_solver, SUN_CLASSICAL_GS);
				if (flag != SUNLS_SUCCESS) {
					ERROR_REPORTER_HERE(ASC_PROG_ERR,"Failed to set GS_MODIFIED");
					return 11;
				}
			}
		}
	}

	/* set linear solver optional inputs...
	 ...nothing here at the moment...
	 */

	if(strcmp(SLV_PARAM_CHAR(&integ->params, IDA_PARAM_LINSOLVER), "AUTO") == 0){
		if(structural_nnz != SIZE_MAX){
			ERROR_REPORTER_HERE(ASC_PROG_NOTE,
				"IDA AUTO selected %s: %d unknowns (minimum 64), structural density %.6g%% %s 10%% (%zu entries)\n",
				strcmp(linsolver, "KLU") == 0 ? "sparse (KLU)" : "dense (DENSE)",
				integ->n_y, 100.0 * (double)structural_nnz / integ->n_y / integ->n_y,
				strcmp(linsolver, "KLU") == 0 ? "at most" : "exceeds", structural_nnz);
		}else{
			const char *why = strcmp(selection_reason, "no-klu") == 0 ? "KLU support is not available in this build"
				: strcmp(selection_reason, "finite-difference") == 0 ? "autodiff is disabled; KLU requires autodiff"
				: "system size is below the 64-unknown threshold";
			ERROR_REPORTER_HERE(ASC_PROG_NOTE, "IDA AUTO selected dense (DENSE): %s (%d unknowns)\n", why, integ->n_y);
		}
	}
	if(SLV_PARAM_BOOL(&integ->params, IDA_PARAM_STATS)){
		long long nnz = structural_nnz == SIZE_MAX ? -1 : (long long)structural_nnz;
#ifdef ASC_IDA_KLU
		if(strcmp(linsolver, "KLU") == 0) nnz = (long long)SM_NNZ_S(enginedata->matrix);
#endif
		fprintf(stderr, "IDA solver requested=%s selected=%s n=%d nnz=%lld density=%.6g reason=%s\n",
			SLV_PARAM_CHAR(&integ->params, IDA_PARAM_LINSOLVER), linsolver, integ->n_y, nnz,
			nnz < 0 ? -1.0 : (double)nnz / integ->n_y / integ->n_y, selection_reason);
	}
	return 0;
} /* ida_set_optional_inputs */

/**
 * Calculate initial conditions using IDACalcIC
 */

int ida_setup_IC(IntegratorSystem *integ, void *ida_mem,
		realtype tout1, realtype t0, N_Vector y0, N_Vector yp0) {
	int i, flag = 0;
	long int flag1;
	int icopt; /* initial conditions strategy */
	N_Vector id;

	IntegratorIdaData *enginedata = integ->enginedata;

#ifdef SOLVE_DEBUG
	char *varname;
#endif

	icopt = 0;
	if (strcmp(SLV_PARAM_CHAR(&integ->params,IDA_PARAM_CALCIC), "Y") == 0) {
		MSG("Solving initial conditions using values of yddot");
		icopt = IDA_Y_INIT;
		asc_assert(icopt!=0);
	} else if (strcmp(SLV_PARAM_CHAR(&integ->params,IDA_PARAM_CALCIC), "YA_YDP")
			== 0) {
		MSG("Solving initial conditions using values of yd");
		icopt = IDA_YA_YDP_INIT;
		asc_assert(icopt!=0);
#if SUNDIALS_VERSION_MAJOR >= 6
		id = N_VNew_Serial(integ->n_y, enginedata->sunctx);
#else
		id = N_VNew_Serial(integ->n_y);
#endif
		if(!id) return 1;
		for (i = 0; i < integ->n_y; ++i) {
			if (integ->ydot[i] == NULL) {
				NV_Ith_S(id, i) = 0.0;
#ifdef SOLVE_DEBUG
				varname = var_make_name(integ->system, integ->y[i]);
				MSG("y[%d] = '%s' is pure algebraic",i,varname);
				ASC_FREE(varname);
#endif
			} else {
#ifdef SOLVE_DEBUG
				MSG("y[%d] is differential",i);
#endif
				NV_Ith_S(id, i) = 1.0;
			}
		}
		flag = IDASetId(ida_mem, id);
		N_VDestroy_Serial(id);
		if(flag != IDA_SUCCESS) return flag;
	} else if (strcmp(SLV_PARAM_CHAR(&integ->params,IDA_PARAM_CALCIC), "NONE")
			== 0) {
		ERROR_REPORTER_HERE(ASC_PROG_WARNING,"Not solving initial conditions: check current residuals");
	} else {
		ERROR_REPORTER_HERE(ASC_USER_ERROR,"Invalid 'iccalc' value: check solver parameters.");
	}

	if (icopt) {

		MSG("SOLVING INITIAL CONDITIONS IDACalcIC (tout1 = %f)", tout1);

#ifdef ASC_SIGNAL_TRAPS
		/* catch SIGFPE if desired to */
		if (enginedata->safeeval) {
			MSG("SETTING TO IGNORE SIGFPE...");
			Asc_SignalHandlerPush(SIGFPE, SIG_DFL);
		} else {
# ifdef FEX_DEBUG
			MSG("SETTING TO CATCH SIGFPE...");
# endif
			Asc_SignalHandlerPushDefault(SIGFPE);
		}
		if (setjmp(g_fpe_env) == 0) {
#endif

# if SUNDIALS_VERSION_MAJOR >= 5
			flag = IDACalcIC(ida_mem, icopt, tout1);/* new API from v2.3  */
# endif
			/* check flags and output status */
			switch (flag) {
			case IDA_SUCCESS:
				MSG("Initial conditions solved OK");
				break;

			case IDA_LSETUP_FAIL:
			case IDA_LINIT_FAIL:
			case IDA_LSOLVE_FAIL:
			case IDA_NO_RECOVERY:
				flag1 = -999;
				flag = (enginedata->flagfn)(ida_mem, &flag1);
				if (flag) {
					ERROR_REPORTER_HERE(ASC_PROG_ERR
							,"Unable to retrieve error code from %s (err %d)"
							,enginedata->flagfntype,flag
					);
					flag = 12; goto ic_cleanup;
				}
				ERROR_REPORTER_HERE(ASC_PROG_ERR
						,"%s returned flag '%s' (value = %d)"
						,enginedata->flagfntype,(enginedata->flagnamefn)(flag1),flag1
				);
				flag = 12; goto ic_cleanup;

			default:
				ERROR_REPORTER_HERE(ASC_PROG_ERR,"Failed to solve initial condition (IDACalcIC)");
				flag = 12; goto ic_cleanup;
			}
# if SUNDIALS_VERSION_MAJOR >= 5
			flag = IDAGetConsistentIC(ida_mem, y0, yp0);
			if(flag != IDA_SUCCESS){
				ERROR_REPORTER_HERE(ASC_PROG_ERR,"Failed to retrieve consistent initial conditions");
				flag = 14; goto ic_cleanup;
			}
			integrator_set_y(integ, NV_DATA_S(y0));
			integrator_set_ydot(integ, NV_DATA_S(yp0));
			ida_report_stats(integ, ida_mem, "consistency");
#  ifdef ASC_IDA_USE_IDAS
			if(enginedata->sens && ida_sens_get_ic(integ, ida_mem)){
				flag = 14; goto ic_cleanup;
			}
#  endif
			flag = IDAReInit(ida_mem, t0, y0, yp0);
			if(flag != IDA_SUCCESS){
				ERROR_REPORTER_HERE(ASC_PROG_ERR,"Failed to reinitialise IDA with consistent initial conditions");
				flag = 15; goto ic_cleanup;
			}
#  ifdef ASC_IDA_USE_IDAS
			if(enginedata->sens && ida_sens_restart(integ, ida_mem)){
				flag = 15; goto ic_cleanup;
			}
#  endif
# endif
	#ifdef ASC_SIGNAL_TRAPS
		} else {
			ERROR_REPORTER_HERE(ASC_PROG_ERR,"Floating point error while solving initial conditions");
			flag = 13; goto ic_cleanup;
		}

	ic_cleanup:
		if (enginedata->safeeval) {
			Asc_SignalHandlerPop(SIGFPE, SIG_DFL);
		} else {
			MSG("pop...");
			Asc_SignalHandlerPopDefault(SIGFPE);
			MSG("...pop");
		}
#else
	ic_cleanup:
#endif
		if(flag != IDA_SUCCESS) return flag;
	}/* icopt */

	return 0;
} /* ida_setup_IC */


int ida_root_init(IntegratorSystem *integ, void *ida_mem) {
	IntegratorIdaData *enginedata = integ->enginedata;

#if SUNDIALS_VERSION_MAJOR >= 5
	/* A selector transition can remove the last active direct guard. */
	return IDARootInit(ida_mem, enginedata->nroots,
			enginedata->nroots ? &integrator_ida_rootfn : NULL);
#else
	return 0;
#endif

}

/**
 * Allocate memory and prepare for integration.
 *
 * @param t	the first point at which a solution is desired. Required by IdaCalcIC
 *
 * @return 0 on success
 */
int ida_prepare_integrator(IntegratorSystem *integ, void *ida_mem,
		realtype tout1) {
	realtype t0;
	N_Vector y0, yp0;

	y0 	= ida_bnd_new_zero_NV(integ, integ->n_y);
	yp0 = ida_bnd_new_zero_NV(integ, integ->n_y);

	int i, flag = 1;
	if(!y0 || !yp0) goto cleanup;
	MSG("Values of the derivatives present in the model");
	for(i=0; i < integ->n_y; i++) {
		if(integ->ydot[i]){
			MSG("ydot[%d]= %g", i, var_value(integ->ydot[i]));
		}
	}

	t0 = integrator_get_t(integ);
	ida_retrieve_IVs(integ, t0, y0, yp0);

#ifdef IDA_BND_DEBUG
	MSG("Retrieved IVs before IDACalcIC: y0");
	N_VPrint_Serial(y0);
	MSG("Retrieved IVs before IDACalcIC: yp0");
	N_VPrint_Serial(yp0);
#endif

	/* allocate internal memory  */
	flag = ida_malloc(integ, ida_mem, t0, y0, yp0);
	if(flag) goto cleanup;
	((IntegratorIdaData *)integ->enginedata)->allocated_n = integ->n_y;

	/* set optional inputs... */
	flag = ida_set_optional_inputs(integ, ida_mem, y0);
	if(flag) goto cleanup;

#ifdef ASC_IDA_USE_IDAS
	if(integrator_ida_enginedata(integ)->sens){
		flag = ida_sens_start(integ, ida_mem, y0);
		if(flag) goto cleanup;
	}
#endif
	/* calculate initial conditions */
	flag = ida_setup_IC(integ, ida_mem, tout1, t0, y0, yp0);
	if(flag) goto cleanup;

	/* specify ROOT-FINDING problem (if necessary) */
	flag = ida_root_init(integ, ida_mem);
	if(flag) goto cleanup;

cleanup:
	if(y0) N_VDestroy_Serial(y0);
	if(yp0) N_VDestroy_Serial(yp0);
	return flag;
}

/**
 * Reinitialise IDA after boundary-crossing. We assume that IDAInit has been called.
 * Works with Sundials 2.4.0.
 *
 * @param t	the first point at which a solution is desired. Required by IdaCalcIC
 *
 * @return 0 on success
 */
int ida_reinit_integrator(IntegratorSystem *integ, void *ida_mem,
		realtype tout1) {
	realtype t0;
	N_Vector y0, yp0;

	if(((IntegratorIdaData *)integ->enginedata)->allocated_n != integ->n_y){
		ERROR_REPORTER_HERE(ASC_USER_ERROR, "IDA cannot restart after a change in system dimension; recreate the integrator");
		return 1;
	}
	int flag = 1;
	y0 	= ida_bnd_new_zero_NV(integ, integ->n_y);
	yp0 = ida_bnd_new_zero_NV(integ, integ->n_y);

	if(!y0 || !yp0) goto cleanup;
	t0 = integrator_get_t(integ);
	ida_retrieve_IVs(integ, t0, y0, yp0);


	ida_report_stats(integ, ida_mem, "before-event-restart");
	flag = IDAReInit(ida_mem, t0, y0, yp0);
	if (flag!=IDA_SUCCESS) {
		ERROR_REPORTER_HERE(ASC_PROG_ERR, "Reinitialisation failed.");
		goto cleanup;
	}

	flag = ida_set_optional_inputs(integ, ida_mem, y0);
	if(flag != 0) goto cleanup;

	/* calculate initial conditions */
	flag = ida_setup_IC(integ, ida_mem, tout1, t0, y0, yp0);
	if(flag != 0) goto cleanup;

#ifdef ASC_IDA_USE_IDAS
	if(integrator_ida_enginedata(integ)->sens && ida_sens_project_event(integ)){
		flag = 1;
		goto cleanup;
	}
#endif
	flag = ida_root_init(integ, ida_mem);

cleanup:
	if(y0) N_VDestroy_Serial(y0);
	if(yp0) N_VDestroy_Serial(yp0);
	return flag;
}

	/*-------------------------------------------------------------
	 MAIN IDA SOLVER ROUTINE, see IDA manual, sec 5.4, p. 27 ff.
	 */

/* Advance until a root or the first step covering the next report. Set up
 * interrupt handling once for this stretch, outside reporter callbacks.
 * The report time is only a return condition, never an IDA step target. */
static int ida_advance(void *mem, realtype end, realtype report, realtype *t,
		N_Vector y, N_Vector yp, int limit, int automatic_start){
	int flag;
	/* The horizon can be far beyond the fastest transient. In particular
	 * the X49 algebraic variables need more than IDA's ten reductions
	 * when the initial step is estimated over the whole run. Give IDA
	 * room to reduce h without changing the error weights or a user h0. */
	if(automatic_start && IDASetMaxErrTestFails(mem, 20) != IDA_SUCCESS) return IDA_ILL_INPUT;
#ifdef ASC_SIGNAL_TRAPS
	Asc_SignalHandlerPushDefault(SIGINT);
	if(setjmp(g_int_env) != 0){
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"Caught interrupt");
		flag = -555;
	}else
#endif
	{
		for(long steps = 1; ; ++steps){
			flag = IDASolve(mem, end, t, y, yp, IDA_ONE_STEP);
			if(steps == 1 && automatic_start && IDASetMaxErrTestFails(mem, 10) != IDA_SUCCESS){
				flag = IDA_ILL_INPUT;
				break;
			}
			if(flag != IDA_SUCCESS || *t >= report) break;
			if(limit > 0 && steps >= limit){
				flag = IDA_TOO_MUCH_WORK;
				break;
			}
		}
	}
#ifdef ASC_SIGNAL_TRAPS
	Asc_SignalHandlerPopDefault(SIGINT);
#endif
	return flag;
}

static void ida_install_state(IntegratorSystem *integ, realtype t, N_Vector y, N_Vector yp){
	integrator_set_t(integ, t);
	integrator_set_y(integ, NV_DATA_S(y));
	integrator_set_ydot(integ, NV_DATA_S(yp));
}

/* One step may cover many reports. Interpolate before IDA advances again
 * or an event destroys the old history. Never round a future sample back
 * across a root, even when the two times are very close. */
static int ida_emit_interpolated_samples(IntegratorSystem *integ, void *mem,
		unsigned long start, unsigned long finish, unsigned long *next,
		realtype reached, N_Vector y, N_Vector yp){
	while(*next <= finish){
		realtype t = samplelist_get(integ->samples, *next);
		if(t > reached) break;
		if(IDAGetDky(mem, t, 0, y) != IDA_SUCCESS || IDAGetDky(mem, t, 1, yp) != IDA_SUCCESS){
			ERROR_REPORTER_HERE(ASC_PROG_ERR,"Failed to interpolate IDA state at t = %g", t);
			return 1;
		}
		/* Capture outputs from the same installed state as the reporter, even
		   when one accepted IDA step spans several requested samples. */
		ida_install_state(integ, t, y, yp);
#ifdef ASC_IDA_USE_IDAS
		if(integrator_ida_enginedata(integ)->sens && ida_sens_sample(integ, mem, *next - start, t)){
			return 1;
		}
#endif
		integ->currentstep = *next - start;
		ida_hybrid_trace(integ, "before_final_output", t);
		integrator_output_write(integ);
		integrator_output_write_obs(integ);
		++*next;
	}
	return 0;
}

/* The model contains the returned root state on entry. Keep event
 * microstates separate from the ordinal of the requested samples. */
static int ida_handle_root(IntegratorSystem *integ, void *mem, realtype t, realtype end,
		int **states, int *nstates){
	IntegratorIdaData *data = integrator_ida_enginedata(integ);
	int *roots = ASC_NEW_ARRAY_CLEAR(int, data->nroots);
	IntegratorReinitHooks hooks = {0};
	int reconfigure = 0, status = 1;
	/* A root can coincide with the last report. IDACalcIC still needs a
	 * distinct future time to initialise the settled state in that case. */
	realtype hint = fmax(end, t + fmax(1e-4, 1000 * DBL_EPSILON * fabs(t)));
	if(!roots){
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"Unable to allocate root information");
		return 1;
	}
	if(IDAGetRootInfo(mem, roots) != IDA_SUCCESS){
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"Unable to fetch boundary-crossing info");
		goto cleanup;
	}
#ifdef ASC_IDA_USE_IDAS
	if(data->sens){
		if(ida_sens_enter(integ, mem, t, roots)) goto cleanup;
		hooks.before_action = ida_sens_reset;
		hooks.check_guard = ida_sens_check_direct_guard;
	}
#endif
#ifdef SOLVE_DEBUG
	for(int i = 0; i < data->nbnds; ++i){
		if(roots[i]){
			char *name = bnd_make_name(integ->system, data->bndlist[i]);
			ERROR_REPORTER_HERE(ASC_PROG_WARNING, "Boundary '%s' crossed%s",
					name, roots[i] > 0 ? " (increasing)" : " (decreasing)");
			ASC_FREE(name);
		}
	}
#endif
	/* Read the old direct-guard indices before analysis can replace them. */
	for(int i = data->nbnds; i < data->nroots; ++i){
		if(!roots[i]) continue;
		if(!hooks.crossings){
			hooks.crossings = ASC_NEW_ARRAY(IntegratorGuardCrossing, data->nguardroots);
			if(!hooks.crossings) goto cleanup;
		}
		int j = i - data->nbnds;
		IntegratorGuardCrossing *crossing = &hooks.crossings[hooks.n_crossings++];
		crossing->action = data->guardroots[j];
		crossing->direction = roots[i];
		if(integrator_eval_direct_guard_root(crossing->action->guard, data->guardcontexts[j],
				&crossing->residual)) goto cleanup;
		reconfigure = 1;
	}
	if(data->nbnds){
		int changed = ida_cross_boundary(integ, roots, *states);
		if(changed < 0) goto cleanup;
		reconfigure |= changed;
	}
	if(reconfigure){
		if(ida_check_event_accumulation(integ, t)) goto cleanup;
#ifdef ASC_IDA_USE_IDAS
		/* Intermediate consistency solves use the primal system alone. */
		if(data->sens && IDASensToggleOff(mem) != IDA_SUCCESS) goto cleanup;
#endif
		integrator_output_write(integ);
		integrator_output_write_obs(integ);
		ida_hybrid_trace(integ, "before_event_iterate", t);
		if(ida_bnd_event_iterate(integ, mem, hint, &hooks)) goto cleanup;
		integrator_set_t(integ, t);
		integrator_output_write(integ);
		integrator_output_write_obs(integ);
		ida_hybrid_trace(integ, "after_event_iterate", t);

		/* Reinitialisation rejects changes to the vector dimension. */
		if(ida_reinit_integrator(integ, mem, hint)) goto cleanup;
		if(t < end && IDASetStopTime(mem, end) != IDA_SUCCESS) goto cleanup;
		integrator_output_write(integ);
		integrator_output_write_obs(integ);
		ida_bnd_update_crossings(integ);
		if(ida_refresh_bnd_cond_states(integ, states, nstates)) goto cleanup;
		if(t < end) ida_hybrid_trace(integ, "before_resumed_idasolve", t);
	}
#ifdef ASC_IDA_USE_IDAS
	if(data->sens && ida_sens_leave(integ, mem, reconfigure)) goto cleanup;
#endif
	status = 0;
cleanup:
	ida_bnd_clear_crossings(integ);
	ASC_FREE(hooks.crossings);
	ASC_FREE(roots);
	return status;
}

/**
 Main IDA solver routine. We can assume that the integrator_ida_analyse
 function will already have been run.

 The presence of 'start_index' and 'finish_index' is a hangover from the
 Tcl/Tk GUI. We would like to get rid of them eventually.

 @return 0 on success */
static int integrator_ida_solve(IntegratorSystem *integ,
		unsigned long start_index, unsigned long finish_index) {
	void *ida_mem = NULL;
	unsigned long next = start_index + 1;
	realtype tret, previous_time = integrator_get_t(integ);
	realtype end = samplelist_get(integ->samples, finish_index);
	N_Vector yret = NULL, ypret = NULL, yout = NULL, ypout = NULL;
	IntegratorIdaData *enginedata = integrator_ida_enginedata(integ);
	int *bnd_cond_states = NULL, n_bnd_cond_states = 0;
	int statuscode = 0, reporting = 0, starting = 1;
	/* IDASetMaxNumSteps applies to a single IDASolve call. In ONE_STEP
	 * mode only an explicit positive budget should limit calls between
	 * reports. Stiff transients can take more than 500 accepted steps. */
	const int limit = integrator_get_maxsubsteps(integ);

	integ->currentstep = 0;
	for(unsigned long i = next; i <= finish_index; ++i){
		realtype t = samplelist_get(integ->samples, i);
		if(!isfinite(previous_time) || !isfinite(t) || t <= previous_time){
			ERROR_REPORTER_HERE(ASC_USER_ERROR,"IDA sample times must be finite and increasing");
			return 1;
		}
		previous_time = t;
	}
	enginedata->safeeval = SLV_PARAM_BOOL(&(integ->params),IDA_PARAM_SAFEEVAL);
	MSG("safeeval = %d",enginedata->safeeval);
	if(ida_prepare_event_window(integ) != 0){
		statuscode = 1;
		goto ida_cleanup;
	}

#ifdef SOLVE_DEBUG
	integrator_ida_debug(integ, stderr);
#endif

	/* Initialise boundary condition states if appropriate. Reconfigure if necessary */
	if (enginedata->nbnds) {
		if(ida_refresh_bnd_cond_states(integ, &bnd_cond_states, &n_bnd_cond_states) != 0){
			statuscode = 1;
			goto ida_cleanup;
		}
		statuscode = ida_setup_lrslv(integ);
		if(statuscode) goto ida_cleanup;
	}
	if(ida_refresh_event_roots(integ) != 0){
		statuscode = 1;
		goto ida_cleanup;
	}
	if(ida_refresh_bnd_cond_states(integ, &bnd_cond_states, &n_bnd_cond_states) != 0){
		statuscode = 1;
		goto ida_cleanup;
	}

	/* store reference to list of relations (in enginedata) */
	statuscode = ida_load_rellist(integ);
	if(statuscode) goto ida_cleanup;

	/* create IDA object */
#if SUNDIALS_VERSION_MAJOR >= 6
	ida_mem = IDACreate(enginedata->sunctx);
#else
	ida_mem = IDACreate();
#endif

	/* The integration horizon sets the IC time scale and the initial step
	 * estimate. Neither should depend on the first requested report. */
	if(!ida_mem){ statuscode = 1; goto ida_cleanup; }
	statuscode = ida_prepare_integrator(integ, ida_mem, end);
	if(statuscode) goto ida_cleanup;
	if(IDASetStopTime(ida_mem, end) != IDA_SUCCESS){
		statuscode = 1;
		goto ida_cleanup;
	}
#ifdef ASC_IDA_USE_IDAS
	if(enginedata->sens && (ida_sens_sample(integ, ida_mem, 0, integrator_get_t(integ))
			|| ida_sens_check_guards(integ, ida_mem, IDA_SENS_START))){
		statuscode = 1;
		goto ida_cleanup;
	}
#endif

	yret = ida_bnd_new_zero_NV(integ, integ->n_y);
	ypret = ida_bnd_new_zero_NV(integ, integ->n_y);
	yout = ida_bnd_new_zero_NV(integ, integ->n_y);
	ypout = ida_bnd_new_zero_NV(integ, integ->n_y);
	if(!yret || !ypret || !yout || !ypout){ statuscode = 1; goto ida_cleanup; }

	integrator_output_init(integ);
	reporting = 1;
	integrator_output_write(integ);
	integrator_output_write_obs(integ);

	while(next <= finish_index){
		realtype report = samplelist_get(integ->samples, next);
		int flag = ida_advance(ida_mem, end, report, &tret, yret, ypret, limit,
				starting && integrator_get_stepzero(integ) == 0);
		starting = flag == IDA_ROOT_RETURN;
		if(flag == IDA_TOO_MUCH_WORK){
			ERROR_REPORTER_HERE(ASC_USER_ERROR,
					"IDA reached the substep limit (%d) before t = %g. Check tolerances and maximum substeps",
					limit, report);
			statuscode = 1;
			goto ida_cleanup;
		}
		if(flag != IDA_SUCCESS && flag != IDA_TSTOP_RETURN && flag != IDA_ROOT_RETURN){
			ERROR_REPORTER_HERE(ASC_PROG_ERR,"IDASolve failed before t = %g (error %d)", report, flag);
			statuscode = flag < -500 ? -flag : 14;
			goto ida_cleanup;
		}
		statuscode = ida_emit_interpolated_samples(integ, ida_mem, start_index, finish_index,
				&next, tret, yout, ypout);
		if(statuscode) goto ida_cleanup;
		/* Interpolation and root callbacks can both leave a trial state
		 * in ASCEND. Restore the accepted state before any event work. */
		ida_install_state(integ, tret, yret, ypret);
		if(flag == IDA_ROOT_RETURN){
			statuscode = ida_handle_root(integ, ida_mem, tret, end, &bnd_cond_states, &n_bnd_cond_states);
			if(statuscode) goto ida_cleanup;
		}else if(flag == IDA_TSTOP_RETURN && next <= finish_index){
			ERROR_REPORTER_HERE(ASC_PROG_ERR,"IDA stopped before reporting the final time %g", end);
			statuscode = 1;
			goto ida_cleanup;
		}
	}

#ifdef ASC_IDA_USE_IDAS
	if(enginedata->sens && ida_sens_check_guards(integ, ida_mem, IDA_SENS_END)) statuscode = 1;
#endif
ida_cleanup:
	if(enginedata->allocated_n) ida_report_stats(integ, ida_mem, "finish");
	if(reporting) integrator_output_close(integ);

	/* get optional outputs */
#ifdef STATS_DEBUG
	IntegratorIdaStats stats;
	if (IDA_SUCCESS == integrator_ida_stats(ida_mem, &stats)) {
		integrator_ida_write_stats(&stats);
	} else {
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"Unable to fetch stats!?!?");
	}
#endif


	/* free solution memory */
	if(yret) N_VDestroy_Serial(yret);
	if(ypret) N_VDestroy_Serial(ypret);
	if(yout) N_VDestroy_Serial(yout);
	if(ypout) N_VDestroy_Serial(ypout);

	/* free bnd states if appropriate */
	if(bnd_cond_states) ASC_FREE(bnd_cond_states);

	/* free solver memory */
	IDAFree(&ida_mem);
	if(enginedata->linear_solver){
		SUNLinSolFree(enginedata->linear_solver);
		enginedata->linear_solver = NULL;
	}
	if(enginedata->matrix){
		SUNMatDestroy(enginedata->matrix);
		enginedata->matrix = NULL;
	}
	ida_sparse_free(enginedata);
	enginedata->allocated_n = 0;
	return statuscode;
}

/*----------------------------------------------
 STATS
 */

/**
 A simple wrapper to the IDAGetIntegratorStats function. Returns all the
 status in a struct instead of separately.

 @return IDA_SUCCESS on success.
 */
#ifdef STATS_DEBUG
static int integrator_ida_stats(void *ida_mem, IntegratorIdaStats *s) {

	return IDAGetIntegratorStats(ida_mem, &s->nsteps, &s->nrevals, &s->nlinsetups
			,&s->netfails, &s->qlast, &s->qcur, &s->hinused
			,&s->hlast, &s->hcur, &s->tcur
	);
}
#endif

/* vim: set ts=4: */
