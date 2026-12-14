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
*//** @file
	Implementation of non-GUI-specific parts of the Integration Interface.

	Here we are integrating a model with independent variable t for a specified
	set of timesteps, and and observing the values of certain of the
	independent variables.

	You can specify the values of the time steps that you want via the
	'samplelist' interface.

	You can have your results reported however you like using the
	'IntegratorReporter' interface.

	There's nothing here yet to explicitly support DAEs -- that's the next task.

	(old annotation:)
	The following functions fetch and set parts with names specific to
	the type definitions in ivp.lib, the ASCEND initial value problem
	model file. They are for use by any ivp solver interface.
	All names are given at the scope of ivp.

*//*
	by John Pye, May 2006.

	Derived from tcltk/.../Integrators.h (with heavy editing).
	Removed all global variables and created a 'IntegratorReporter' interface
	for reporting results of integration to whatever interface you're using.
*/

#ifndef ASC_INTEGRATOR_H
#define ASC_INTEGRATOR_H

/**	@addtogroup integrator Integrator
	@{
*/

#include <ascend/general/platform.h>
#include <ascend/general/ascMalloc.h>
#include <ascend/general/list.h>
#include <ascend/general/dstring.h>

#include <ascend/compiler/compiler.h>
#include <ascend/compiler/instance_enum.h>
#include <ascend/compiler/symtab.h>
#include <ascend/compiler/parentchild.h>
#include <ascend/compiler/instquery.h>
#include <ascend/compiler/atomvalue.h>
#include <ascend/compiler/value_type.h>

#include <ascend/linear/mtx.h>

#include <ascend/system/slv_client.h>
#include <stddef.h>

#include "samplelist.h"
#include "pantelides.h"

/*---------------------------*/

// Integrator engines are discovered at runtime via package loading, so keep
// the engine IDs stable regardless of which plugins were built.
#define IDA_OPTIONAL S I(IDA,integrator_ida_internals)

#ifdef ASC_WTH_DOPRI5
# define DOPRI5_OPTIONAL S I(DOPRI5,integrator_dopri5_internals)
#else
# define DOPRI5_OPTIONAL
#endif

/* Integrator packages are loaded dynamically at runtime. */
#define INTEG_LIST \
	I(LSODE       ,integrator_lsode_internals) \
	IDA_OPTIONAL \
	DOPRI5_OPTIONAL \
	S I(AWW       ,integrator_aww_internals)

/**
	Struct containin the list of supported integrators
*/
typedef enum{
#define I(N,P) INTEG_##N
#define S ,
	INTEG_LIST
#undef I
#undef S
	,INTEG_UNKNOWN /* must be last in the list*/
} IntegratorEngine;


typedef struct IntegratorLookupStruct{
	IntegratorEngine id;
	const char *name;
} IntegratorLookup;

/*------------------------
  abstraction of the integrator output interface
*/
struct IntegratorSystemStruct;

/**
	Initialisation. This hook allows initialisation of the GUI or reporting
	mechanism to be performed when integration begins
*/
typedef int IntegratorOutputInitFn(struct IntegratorSystemStruct *);

/** Status report. This hook allows raw data to be output as integration
	proceeds, or for a GUI to perform status updates. An integrator should check
	the return status on this one, as this is the suggested way to perform
	GUI interruption of the integrator.

	@return 1 on success, 0 on user interrupt
*/
typedef int IntegratorOutputWriteFn(struct IntegratorSystemStruct *);

/**
	Observation reporting. This hook should be implemented to record
	observations in a way that can be presented to the use, recorded in a
	file, etc.
*/
typedef int IntegratorOutputWriteObsFn(struct IntegratorSystemStruct *);

/**
	Finalisation. This hook can be used to terminate recording of observations,
	close files, terminate GUI status reporting, etc.
*/
typedef int IntegratorOutputCloseFn(struct IntegratorSystemStruct *);

ASC_DLLSPEC int integrator_eval_direct_guard_root(const struct Expr *expr,
	struct Instance *context, double *residual);
ASC_DLLSPEC int integrator_direct_guard_rootable(const struct Expr *expr);

/** Supply directions for a real atom and, for pre(...), its snapshot value. */
typedef int IntegratorEventSeedFn(void *data, const struct Instance *inst,
    int pre, double *value, int n, double *directions);
/** Evaluate a real action or a signed direct comparison (left minus right).
    If n > 0, propagate n directions. Optionally return the sum of magnitudes
    of the contributions to the last direction for a cancellation check. */
ASC_DLLSPEC int integrator_eval_event_expr(const struct Expr *expr,
    struct Instance *context, double *value, IntegratorEventSeedFn *seed,
    void *data, int n, double *directions, double *last_scale);

/**
	This struct allows arbitrary functions to be used for the reporting
	of integrator progress.
*/
typedef struct IntegratorReporterStruct{
	IntegratorOutputInitFn *init;
	IntegratorOutputWriteFn *write;
	IntegratorOutputWriteObsFn *write_obs;
	IntegratorOutputCloseFn *close;
} IntegratorReporter;

/*------------------------------------*/
/* INTEGRATOR INTERNALS - define the routines that consitute a specific integrator */

/* forward decl */
struct IntegratorSystemStruct;

typedef void IntegratorCreateFn(struct IntegratorSystemStruct *blsys);
/**< Integrators must provide a routine here that allocates the necessary
	data structures.
*/

typedef int IntegratorParamsDefaultFn(struct IntegratorSystemStruct *blsys);
/**<
	Integrators must provide a function like this that can be used to retrieve
	the default set of parameters.
*/

typedef int IntegratorAnalyseFn(struct IntegratorSystemStruct *blsys);
/**<
	Integrators must provide a function like this that will perform system
	analysis such as identifying derivative and algebraic variables.
*/

typedef int IntegratorSolveFn(struct IntegratorSystemStruct *blsys
		, unsigned long start_index, unsigned long finish_index);
/**<
	Integrators must provide a function like this that actually runs the
	integration.

	@return 0 on success.
*/

typedef int IntegratorInitialiseFn(struct IntegratorSystemStruct *blsys);
/**<
	Optional engine-owned startup hook to solve any initialization problem
	before time stepping begins.
*/

typedef int IntegratorWriteMatrixFn(const struct IntegratorSystemStruct *blsys, FILE *fp, const char *type);
/**<
	Write Matrix. This method allows the user to request output of 'a matrix'
	from the integrator to a file. The type of output can be requested using
	the type parameter. Check the implementation details of the specific
	integrator.

	@param type type of matrix to be output. For IDA, use 'y' or 'ydot'. NULL
	will give the default (eg dy/dx for LSODE)
	@param fp file to which output will be sent (still need to close the file)
*/

typedef int IntegratorDebugFn(const struct IntegratorSystemStruct *blsys, FILE *fp);
/**<
	Write debug info. This will output free text to the specified file.
	The intention is that this text would be read over by a developer to check
	that the integrator is doing what is intended. We add it here so that
	debugging features can accessed from the GUI if desired.
	@return 0 on successful output.
*/

typedef void IntegratorFreeFn(void *enginedata);
/**<
	Integrators must provide a function like this that frees internal
	data that they have allocated in their 'enginedata' structure.
*/

typedef int IntegratorGetVersionFn(char *buf, size_t buflen);
/**<
	Optional version-reporting hook for integrator engines.
*/

typedef struct IntegratorInternalsStruct{
	IntegratorCreateFn *createfn;
	IntegratorParamsDefaultFn *paramsdefaultfn;
	IntegratorAnalyseFn *analysefn;
	IntegratorInitialiseFn *initialisefn;
	IntegratorSolveFn *solvefn;
	IntegratorWriteMatrixFn *writematrixfn; /* this is a general file-reporting mechanism actually */
	IntegratorDebugFn *debugfn;
	IntegratorFreeFn *freefn;
	IntegratorEngine engine;
	const char *name;
} IntegratorInternals;

/** Ordered, borrowed instance lists for one forward sensitivity solve.
    The first columns are fixed real parameters. The remaining columns are
    independently prescribed initial values of differential states. Outputs
    may be active states, algebraic variables or real event memory. */
typedef struct IntegratorSensitivityRequest{
  int n_parameters, n_initial, n_outputs;
  struct Instance *const *parameters;
  struct Instance *const *initial_states;
  struct Instance *const *outputs;
} IntegratorSensitivityRequest;

/** An applied REINIT or SWITCH TO, in execution order. */
typedef struct IntegratorSensitivityAction{
  char *target;
  int iteration; /**< Zero-based action batch at this event time. */
} IntegratorSensitivityAction;

/** One isolated crossing. Matrices have the same row and column order as
    the samples. Limits compare at fixed time, event matrices follow the
    moving root. All arrays and copied root and action names belong to
    the result. */
typedef struct IntegratorSensitivityEvent{
  char *name;
  int direction; /**< Sign of the crossing of the signed residual. */
  double time, rate; /**< Event time and incoming total time derivative of the guard. */
  double *dt; /**< One event time derivative per input. */
  double *limit_before, *limit_after;
  double *event_before, *event_after;
  int n_actions;
  IntegratorSensitivityAction *actions;
  int ambiguous_sample; /**< No common fixed-time derivative at this crossing. */
  double *outputs_before, *outputs_after; /**< Incoming and settled values in request order. */
} IntegratorSensitivityEvent;

/** Each requested sample has its output values and an n_outputs by n_inputs
    row-major Jacobian, all in ASCEND base units. The first sample follows
    consistent initialization. At an ambiguous sample only the Jacobian
    contains NaNs. Use the corresponding event limits in that case.
    No model or engine pointers are retained. */
typedef struct IntegratorSensitivityResult{
  unsigned long n_samples;
  int n_inputs, n_outputs;
  double *times;
  double *values; /**< values[(sample * n_outputs + output) * n_inputs + input] */
  int *sample_events; /**< Zero-based event index, or -1 away from a root. */
  int n_events;
  IntegratorSensitivityEvent *events;
  double *input_values; /**< Fixed inputs followed by prescribed starting values. */
  double *output_values; /**< output_values[sample * n_outputs + output] */
} IntegratorSensitivityResult;

typedef int IntegratorSolveForwardFn(struct IntegratorSystemStruct *, long, long,
    const IntegratorSensitivityRequest *, IntegratorSensitivityResult *);

/*------------------------------------*/
/**
	Initial Value Problem description struct. Anyone making a copy of
	the y, ydot, or obs pointers who plans to free that pointer later
	should increment the reference count for that pointer so if blsys
	is destroyed later we don't end up double freeing it. Note this
	scheme will only work for the first copy and could be eliminated
	if we decoupled blsode from lsode as we will once things restabilize.

	JP: adding to this structure the instance being solved, the engine
	that we're solving it with, and a struct containing the output function ptrs
*/
struct IntegratorSystemStruct{
  struct Instance *instance;  /**< not sure if this one is really necessary... -- JP */ /*DS: it is necessary to know the model where the integration takes place in case the LINK syntax is used because we need to access the model LINK tables */
  slv_system_t system;        /**< the system that we're integrating in ASCEND */
  IntegratorEngine engine;    /**< enum containing the ID of the integrator engine we're using. Should go away -- fully replaced by 'internals' */
  const IntegratorInternals *internals;/**< pointers to the various functions belonging to this integrator */
  IntegratorReporter *reporter;/**< functions for reporting integration results */
  SampleList *samples;        /**< pointer to the list of samples. we *don't own* this **/
  void *enginedata;           /**< space where the integrator engine can store stuff */
  void *clientdata;           /**< any stuff that the GUI/CLI needs to associate with this (eg pointer to C++ object) */

  slv_parameters_t params;   /**< structure containing parameters applicable to this Integrator */

  int nstates;                /**< was a local global in integrator.c, moved it here. */
  int nderivs;                /**< ditto, as for nstates */

  /* temporaries for build. these elements will be NULL to clients */
  struct gl_list_t *indepvars;/**< all apparent independent vars */
  struct gl_list_t *dynvars;  /**< all state and deriv instances plus indices */
  struct gl_list_t *obslist;  /**< observation instance plus indices */
  struct gl_list_t *states;   /**< ordered list of state variables and indices*/
  struct gl_list_t *derivs;   /**< ordered list of derivative (ydot) insts */

  /* persistent, these elements are valid to C clients. */
  struct var_variable *x;     /**< independent variable */
  struct var_variable **y;    /**< array form of states */
  struct var_variable **ydot; /**< array form of derivatives */
  struct var_variable **obs;  /**< array form of observed variables */
  struct Instance **observed_instances; /**< explicit typed observed instances */
  int *y_id;                  /**< array form of y/ydot user indices, for DAEs we use negatives here for derivative vars */
  int *obs_id;                /**< array form of obs user indices */
  int n_y;
  int n_ydot;
  int n_obs;
  int n_observed_instances;
  int n_diffeqs;              /**< number of differential equations (used by idaanalyse) */
  int currentstep;            /**< current step number (also @see integrator_getnsamples) */
  int initial_mode_prepared;  /**< one-shot INITIAL startup solve has been handled */

  /** @TODO move the following to the 'params' structure? Or maybe better not to? */
  int maxsubsteps;            /**< most steps between mesh poins */
  double stepzero;            /**< initial step length, SI units. */
  double minstep;             /**< shortest step length, SI units. */
  double maxstep;             /**< longest step length, SI units. */
  IntegratorSolveForwardFn *solve_forward; /**< optional engine capability */
};

typedef struct IntegratorSystemStruct IntegratorSystem;

/*------------------------------------------------------------------------------
  PUBLIC INTERFACE (for use by the GUI/CLI)]
*/

ASC_DLLSPEC IntegratorSystem *integrator_new(slv_system_t sys, struct Instance *inst);

ASC_DLLSPEC int integrator_analyse(IntegratorSystem *blsys);

/**
	These routines will hopefully be sharable by different Integrator engines.
	The idea is that if we change from the 'ode_id' and 'ode_type' syntax,
	the only place in the Integrator code that would be affected is here.
	However for the moment, we allow Integrators to specify how they would
	like to analyse the system, and for that, we export these routines so that
	they can be referred to in lsode.h, ida.h, etc.
*/
ASC_DLLSPEC int integrator_analyse_ode(IntegratorSystem *blsys);
ASC_DLLSPEC int integrator_analyse_dae(IntegratorSystem *blsys);
/**< see integrator_analyse_ode */

ASC_DLLSPEC int integrator_solve(IntegratorSystem *blsys, long i0, long i1);
/**<
	Takes the type of integrator and sets up the global variables into the
	current integration instance.

	@return 0 on success, else error
*/

ASC_DLLSPEC int integrator_has_forward_sensitivities(const IntegratorSystem *sys);
/** Integrate once, with normal reporting, and return the requested sampled
    Jacobians. Requires an analysed system. Returns NULL on error, including
    an unsupported engine. Release a successful result with the function below. */
ASC_DLLSPEC IntegratorSensitivityResult *integrator_solve_forward(
    IntegratorSystem *sys, long i0, long i1, const IntegratorSensitivityRequest *request);
ASC_DLLSPEC void integrator_free_sensitivities(IntegratorSensitivityResult *result);

ASC_DLLSPEC int integrator_write_matrix(const IntegratorSystem *blsys
		, FILE *fp, const char *type
);
/**<
	Output 'the matrix' for the present integrator to file handle indicated.
	What this will be depends on which integrator you are using.
*/

ASC_DLLSPEC int integrator_debug(const IntegratorSystem *blsys, FILE *fp);
/**<
	Output debug info for the present integrator to file handle indicated.
	What this will be depends on which integrator you are using.
*/

ASC_DLLSPEC int integrator_apply_reinits(IntegratorSystem *blsys);
ASC_DLLSPEC int integrator_apply_reinits_tracked(IntegratorSystem *blsys,
	struct gl_list_t *applied_reinits);
/** Called before each applied action. The RHS is NULL for non-real targets.
    A nonzero return aborts the event. */
typedef int IntegratorReinitFn(IntegratorSystem *sys, struct Instance *target,
    struct Instance *context, const struct Expr *rhs);
/** Check a direct comparison when it is evaluated, after earlier actions
    in this batch. A nonzero return aborts the event. */
typedef int IntegratorGuardCheckFn(IntegratorSystem *sys, struct Instance *context,
    const struct Expr *guard);
typedef struct IntegratorGuardCrossing{
  const struct when_reinit *action;
  int direction;
  double residual;
} IntegratorGuardCrossing;
typedef struct IntegratorReinitHooks{
  IntegratorReinitFn *before_action;
  IntegratorGuardCheckFn *check_guard;
  int n_crossings;
  IntegratorGuardCrossing *crossings;
} IntegratorReinitHooks;
ASC_DLLSPEC int integrator_apply_reinits_with_hooks(IntegratorSystem *sys,
    struct gl_list_t *applied_reinits, const IntegratorReinitHooks *hooks);
/**<
	Apply active REINIT actions after event/WHEN reconfiguration and before
	the engine performs any consistent restart calculations.

	@return number of REINIT actions applied, or `-1` on error.
*/

ASC_DLLSPEC void integrator_free(IntegratorSystem *blsys);
/**<
	Deallocates any memory used and sets all integration global points to NULL.
*/

ASC_DLLSPEC const struct gl_list_t *integrator_get_engines();
/**<
	Return a {INTEG_UNKNOWN,NULL} terminated list of integrator currently
	available. At present this is determined at compile time but will be
	changed to being determined at load time if necessary.
*/

ASC_DLLSPEC void integrator_free_engines();
/**<
	Destroy integrator engines, hopefully unloading any shared libraries
	that aren't needed. FIXME probably needs to be reimplemented to
	store pointers in a shared context object somewhere.
*/

ASC_DLLSPEC int integrator_set_engine(IntegratorSystem *blsys, const char *name);
/**<
	Sets the engine for this integrator. Checks that the integrator can be used
	on the given system.

	@return 0 on success,
		1 if unknown engine,
		2 if invalid engine (not suitable for this present problem)
*/

ASC_DLLSPEC const IntegratorInternals *integrator_get_engine(const IntegratorSystem *blsys);
/**<
	Returns the engine 'internals' structure in use in this IntegratorSystem, or
	NULL if none is in use.
*/

ASC_DLLSPEC int integrator_params_get(const IntegratorSystem *blsys, slv_parameters_t *parameters);
/**<
	Copies the current set of Integrator parameters into the indicated parameter set, 'parameters'.

	@TODO test these, not sure if the memory copy stuff is right or not.

	@return 0 on success
*/

ASC_DLLSPEC int integrator_params_set(IntegratorSystem *blsys, const slv_parameters_t *parameters);
/**<
	Copies the the given parameter set into the Integrator's data structure,
	which immediately makes the new values available to the integrator engine.

	@TODO test these, not sure if the memory copy stuff is right or not.

	@return 0 on success
*/

ASC_DLLSPEC int integrator_set_reporter(IntegratorSystem *blsys
	, IntegratorReporter *r);
/**<
	Use this function from your interface to tell the integrator how it needs
	to make its output. You need to pass in a struct containing the required
	function pointers. (We will wrap IntegratorReporter and access it from
	Python, eventually)

	@returns 1, but doesn't test anything for correctness.
*/

ASC_DLLSPEC int integrator_find_indep_var(IntegratorSystem *blsys);
/**<
	Attempt to locate the independent variable. It will be stored in the blsys
	structure if found.
	@return 0 if found, non-zero on error.
*/

ASC_DLLSPEC int integrator_checkstatus(slv_status_t status);
/**<
	Takes a status and checks for convergence, and prints status info if the
	system is not converged.
	@return 0 if status says system has converged, non-zero otherwise.
*/

ASC_DLLSPEC void integrator_set_samples(IntegratorSystem *blsys, SampleList *samples);
/**<
	Sets values of time samples to the values given (ns of them) and
	keeps both the dim pointer and vector given. The vector and dimp
	given may be freed by calling this again, but xsamples owns
	them until then. If called with ns<1 or values==NULL, will free any
	previously captured values/dimp. If called with dimp==NULL, will
	assume WildDimension. Don't call this with a dimp we can't free later.
	Return is 1 if for some reason we can't set as expected, 0 otherwise.
*/

ASC_DLLSPEC void integrator_set_stepzero(IntegratorSystem *blsys, double);
ASC_DLLSPEC double integrator_get_stepzero(IntegratorSystem *blsys);
/**<
	Returns the length of the initial step user specified,
	or 0.0 if none was set.
*/

ASC_DLLSPEC void integrator_set_minstep(IntegratorSystem *blsys, double);
ASC_DLLSPEC double integrator_get_minstep(IntegratorSystem *blsys);
/**<
	Returns the length of the longest allowable step.
	or 0.0 if none was set by user.
*/

ASC_DLLSPEC void integrator_set_maxstep(IntegratorSystem *blsys, double);
ASC_DLLSPEC double integrator_get_maxstep(IntegratorSystem *blsys);
/**<
	Returns the length of the shortest allowable step.
	or 0.0 if none was set by user.
*/

ASC_DLLSPEC void integrator_set_maxsubsteps(IntegratorSystem *blsys, int);
ASC_DLLSPEC int integrator_get_maxsubsteps(IntegratorSystem *blsys);
/**<
	Returns the most internal steps allowed between
	two time samples,  or 0 if none was set by user.
*/

ASC_DLLSPEC long integrator_getnsamples(IntegratorSystem *blsys);
/**<
	Returns the number of values currently stored in xsamples.
*/

ASC_DLLSPEC long integrator_getcurrentstep(IntegratorSystem *blsys);
/**<
	Returns the current step number (blsys->currentstep). Should be reset to
	zero inside your solver's integrator_*_solve method.
*/

ASC_DLLSPEC double integrator_getsample(IntegratorSystem *blsys, long i);
/**<	The following functions fetch and set parts with names specific to
	the type definitions in ivp.lib, the ASCEND initial value problem
	model file. They are for use by any ivp solver interface.
	All names are given at the scope of ivp.

	Returns the value stored in xsamples[i].  Will whine if
	if xsample[i] does not exist.   No, there is no way to get
	back the pointer to the xsamples vector.
*/

ASC_DLLSPEC void integrator_setsample(IntegratorSystem *blsys, long i, double val);
/**<
	Sets the value stored in xsamples[i] to val.  Will whine if
	if xsample[i] does not exist.   No, there is no way to get
	back the pointer to the xsamples vector.
*/

extern const dim_type *integrator_getsampledim(IntegratorSystem *blsys);
/**<
	Returns a pointer to the dimensionality of the samples currently
	stored, or NULL if none are stored. Do not free this pointer: we
	own it.
*/

/*------------------------------------------------------------------------------
  BACKEND INTERFACE (for use by the integrator engine)
*/

/* Problem size parameters. */

/* Parts of type definition derivatives refinements. */

ASC_DLLSPEC double integrator_get_t(IntegratorSystem *blsys);
/**<
	Gets value of the independent variable value from the ASCEND model
	(retrieves the value from the ASCEND compiler's instance hierarchy)
*/

ASC_DLLSPEC void integrator_set_t(IntegratorSystem *blsys, double value);
/**<
	Sets value of the independent variable in the model (inserts the value in
	the correct place in the compiler's instance hierarchy via the var_variable
	API).
*/

ASC_DLLSPEC double *integrator_get_y(IntegratorSystem *blsys, double *vector);
/**<
	Gets the value of vector 'y' from the model (what 'y' is depends on your
	particular integrator).

	If vector given is NULL, allocates vector, which the caller then owns.
	Vector, if given, should be IntegGet_d_neq()+1 long.
*/

ASC_DLLSPEC void integrator_set_y(IntegratorSystem *blsys, double *vector);
/**<
	Sets d.y[] to values in vector.
*/

ASC_DLLSPEC double *integrator_get_ydot(IntegratorSystem *blsys, double *vector);
/**<
	Returns the vector ydot (derivatives of the 'states')

	If vector given is NULL, allocates vector, which the caller then owns.
	Vector, if given, should be IntegGet_d_neq()+1 long.
*/

ASC_DLLSPEC void integrator_set_ydot(IntegratorSystem *blsys, double *vector);
/**<
	Sets d.dydx[] to values in vector.
*/

ASC_DLLSPEC double *integrator_get_observations(IntegratorSystem *blsys, double *vector);
/**<
	Returns the vector d.obs.
	Vector should be of sufficient length (g_intginst_d_n_obs+1).
	If NULL is given a vector is allocated and is the caller's
	responsibility to deallocate.
*/

ASC_DLLSPEC struct var_variable *integrator_get_observed_var(IntegratorSystem *blsys, const long i);
/**<
	Returns the var_variable contained in the ith position in the observed variable list.
*/

ASC_DLLSPEC int integrator_set_observed_instances(IntegratorSystem *blsys, struct Instance **instances, int n);
/**<
	Set an explicit typed observation list for the integrator.

	If `instances` is NULL or `n <= 0`, any explicit list is cleared and the
	legacy `obs_id`-derived observation list remains available.
*/

ASC_DLLSPEC int integrator_get_num_observed_instances(IntegratorSystem *blsys);
/**<
	Return the number of explicitly observed items, if present, otherwise the
	number of legacy real-valued observed solver variables.
*/

ASC_DLLSPEC struct Instance *integrator_get_observed_instance(IntegratorSystem *blsys, const long i);
/**<
	Return the ith observed instance from the explicit observed list, or from
	the legacy `obs_id`-derived observation list if no explicit list exists.
*/

ASC_DLLSPEC int integrator_get_observation_value(IntegratorSystem *blsys, const long i, struct value_t *value);
/**<
	Return the current value of the ith observed instance in typed form.

	The caller owns the returned `value_t` contents and must eventually call
	`DestroyValue` on it.
*/

ASC_DLLSPEC struct var_variable *integrator_get_independent_var(IntegratorSystem *blsys);
/**<
	Return a pointer to the variable identified as the independent variable.
*/

ASC_DLLSPEC double *integrator_get_atol(IntegratorSystem *blsys, double *vector);
/**<
	Return abolute tolerance values for the 'ode_atol' values in the MODEL.
*/

/*-------------------------------
  Stuff to facilitate output to the interface
*/

/**
	This call should be used to get the file streams ready, output column
	headings etc.
*/
ASC_DLLSPEC int integrator_output_init(IntegratorSystem *blsys);

/**
	This call should be used to output the immediate integration results from
	a single timestep. For an ODE solver, this means just the 'y' values but
	perhaps not the values of the algebraic varaibles, which must be calculated
	separately. They'll be stored in the Integ_system_t somehow (not yet
	known how)

	@return 1 on success, return 0 on failure (integration will be cancelled)
*/
ASC_DLLSPEC int integrator_output_write(IntegratorSystem *blsys);

/**
	Write out the 'observed values' for the integration. In the case of ODE
	integration, we assume that the values of all the algabraic variables are
	also now calculated.
*/
ASC_DLLSPEC int integrator_output_write_obs(IntegratorSystem *blsys);

/**
	This call will close file stream and perhaps perform some kind of
	user notification or screen update, etc.
*/
ASC_DLLSPEC int integrator_output_close(IntegratorSystem *blsys);

ASC_DLLSPEC int integrator_has_initial_relations(IntegratorSystem *blsys);
/** Solve INITIAL equations on the borrowed system, preserving its identity and
    original solver client. Restore normal inclusion and derivative defaults on
    every exit. Attempted values remain inspectable on failure. Structural
    transitions invalidate retained client matrices: callers must presolve
    before resuming algebraic solving (ODE startup does this automatically).
    Rebuilds integrator analysis after the temporary INITIAL configuration. */
ASC_DLLSPEC int integrator_initialise_with_solver(IntegratorSystem *blsys, int solver_index);
/** Optional hook runs after convergence while the INITIAL equations are
    still active. Normal-mode restoration also runs if the hook fails. */
ASC_DLLSPEC int integrator_initialise_with_hook(IntegratorSystem *blsys, int solver_index,
    IntegratorInitialiseFn *on_converged);
ASC_DLLSPEC int integrator_initialise_ode(IntegratorSystem *blsys);

/*----------------------------------
	DYNAMIC LIST OF INTEGRATORS
*/
ASC_DLLSPEC int integrator_register(const IntegratorInternals *integ);
ASC_DLLSPEC int integrator_register_version(const char *integrator_name, IntegratorGetVersionFn *getversion);
ASC_DLLSPEC int integrator_get_version(const char *integrator_name, char *buf, size_t buflen);

/* @} */

#endif
