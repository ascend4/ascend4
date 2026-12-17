#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>

#include <ascend/general/env.h>
#include <ascend/general/ospath.h>
#include <ascend/general/list.h>
#include <ascend/general/ltmatrix.h>

#include <ascend/general/platform.h>
#include <ascend/utilities/ascDynaLoad.h>
#include <ascend/utilities/ascEnvVar.h>
#include <ascend/utilities/config.h>
#include <ascend/utilities/error.h>

#include <ascend/compiler/ascCompiler.h>
#include <ascend/compiler/module.h>
#include <ascend/compiler/parser.h>
#include <ascend/compiler/library.h>
#include <ascend/compiler/symtab.h>
#include <ascend/compiler/simlist.h>
#include <ascend/compiler/instquery.h>
#include <ascend/compiler/parentchild.h>
#include <ascend/compiler/atomvalue.h>
#include <ascend/compiler/relation_io.h>
#include <ascend/compiler/reverse_ad.h>
#include <ascend/compiler/relation_util.h>
#include <ascend/compiler/mathinst.h>
#include <ascend/compiler/watchpt.h>
#include <ascend/compiler/initialize.h>
#include <ascend/compiler/rel_blackbox.h>
#include <ascend/compiler/name.h>
#include <ascend/compiler/visitinst.h>
#include <ascend/compiler/functype.h>
#include <ascend/compiler/safe.h>
#include <ascend/compiler/qlfdid.h>
#include <ascend/compiler/instance_io.h>

#include <ascend/compiler/slvreq.h>

#include <ascend/system/system.h>
#include <ascend/system/slv_client.h>
#include <ascend/solver/solver.h>
#include <ascend/system/slv_server.h>

#include <test/common.h>



typedef struct SlvReqC_struct{
	struct Instance *siminst;
	slv_system_t sys;
	slv_status_t last_status;
	int last_solve_result;
	int last_slv_solve_return;
	int solve_calls;
} SlvReqC;

typedef struct TestAscFpropsRxnData_struct{
	int ns;
	void *pkg;
	char *algorithm;
	char *source;
	char **names;
} TestAscFpropsRxnData;

typedef int (*AscFpropsRxnEqmDebugFreshCompareFn)(const void *, double, double,
		const double *, double *);

static SlvReqSetSolverFn slvreq_c_set_solver;
static SlvReqSetOptionFn slvreq_c_set_option;
static SlvReqDoSolveFn slvreq_c_do_solve;

/*
	This function actually does the job of setting the solver in our little
	'test' simulation environment.
*/
int slvreq_c_set_solver(const char *solvername, void *user_data){
	SlvReqC *S = (SlvReqC *)user_data;
	int index = slv_lookup_client(solvername);
	if(index == -1){
		CONSOLE_DEBUG("Failed to locate solver '%s'",solvername);
		return 1;
	}

	if(S->sys == NULL){
		CONSOLE_DEBUG("Building system...");
		S->sys = system_build(GetSimulationRoot(S->siminst));
	}

	if(slv_select_solver(S->sys,index) == -1){
		CONSOLE_DEBUG("Failed to select solver '%s' (solver was found, though)",solvername);
		return 2;
	}
	CONSOLE_DEBUG("Assigned solver '%s'...",solvername);
	return 0;
}

/*
	This function actually does the job of setting solver options in our little
	'test' simulation environment.
*/
int slvreq_c_set_option(const char *optionname, struct value_t *val, void *user_data){
	SlvReqC *S = (SlvReqC *)user_data;
	slv_parameters_t pp;
	if(S->sys == NULL){
		/* no solver has been assigned so the system isn't built*/
		return SLVREQ_OPTIONS_UNAVAILABLE;
	}
	slv_get_parameters(S->sys, &pp);
	/* look for the parameter by name */
	int i, index = -1;
	for(i=0;i<pp.num_parms;++i){
		if(strcmp(pp.parms[i].name,optionname)==0){
			index = i;
		}
	}
	if(index == -1){
		/* not found */
		return SLVREQ_INVALID_OPTION_NAME;
	}
	/* parameter has been found */
	switch(SLV_PARAM_TYPE(&pp,index)){
	case int_parm:
		if(ValueKind(*val)!=integer_value){
			CONSOLE_DEBUG("Wrong parameter type: expecting integer type");
			return SLVREQ_WRONG_OPTION_VALUE_TYPE;
		}
		CONSOLE_DEBUG("Setting %s = %ld...",optionname, IntegerValue(*val));
		SLV_PARAM_INT(&pp,index) = IntegerValue(*val);
		break;
	case bool_parm:
		if(ValueKind(*val)!=boolean_value){
			CONSOLE_DEBUG("Wrong parameter type: expecting boolean type");
			return SLVREQ_WRONG_OPTION_VALUE_TYPE;
		}
		CONSOLE_DEBUG("Setting %s = %s...",optionname, BooleanValue(*val)?"TRUE":"FALSE");
		SLV_PARAM_BOOL(&pp,index) = BooleanValue(*val);
		break;
	case real_parm:
		if(ValueKind(*val)!=real_value){
			CONSOLE_DEBUG("Wrong parameter type: expecting real type");
			return SLVREQ_WRONG_OPTION_VALUE_TYPE;
		}
		CONSOLE_DEBUG("Setting %s = %f...",optionname, RealValue(*val));
		SLV_PARAM_REAL(&pp,index) = RealValue(*val);
		break;
	case char_parm:
		if(ValueKind(*val)!=symbol_value){
			CONSOLE_DEBUG("Wrong parameter type: expecting string (i.e. symbol) type");
			return SLVREQ_WRONG_OPTION_VALUE_TYPE;
		}
		CONSOLE_DEBUG("Setting %s = '%s'...",optionname, SCP(SymbolValue(*val)));
		slv_set_char_parameter(&(SLV_PARAM_CHAR(&pp,index)),SCP(SymbolValue(*val)));
		break;
	}

	slv_set_parameters(S->sys, &pp);

	return 0;
}

/*
	This function actually does the job of running solver in our little
	'test' simulation environment, and reporting the result.
*/
int slvreq_c_do_solve(struct Instance *instance, void *user_data){
	SlvReqC *S = (SlvReqC *)user_data;
	int res;
	++S->solve_calls;
	if(S->sys==NULL){
		S->last_solve_result = SLVREQ_NO_SOLVER_SELECTED;
		S->last_slv_solve_return = 0;
		memset(&S->last_status, 0, sizeof(S->last_status));
		return SLVREQ_NO_SOLVER_SELECTED;
	}

	res = slv_presolve(S->sys);
	if(res){
		S->last_solve_result = SLVREQ_PRESOLVE_FAIL;
		S->last_slv_solve_return = 0;
		slv_get_status(S->sys, &S->last_status);
		return SLVREQ_PRESOLVE_FAIL;
	}

	slv_status_t status;

	slv_get_status(S->sys, &status);
	if(status.ready_to_solve){
		res = slv_solve(S->sys);
		if(res){
			CONSOLE_DEBUG("slv_solve returned %d",res);
		}
	}
	S->last_slv_solve_return = res;

	slv_get_status(S->sys, &status);
	S->last_status = status;
	if(status.ok){
		CONSOLE_DEBUG("Solver completed OK");
		S->last_solve_result = 0;
		return 0;
	}

	if(status.diverged)CONSOLE_DEBUG("Solver diverged");
	if(status.inconsistent)CONSOLE_DEBUG("System is inconsistent");
	if(status.iteration_limit_exceeded)CONSOLE_DEBUG("Solver exceeded iteration limit");
	if(status.calc_ok == 0)CONSOLE_DEBUG("Solver had residual calculation errors");
	if(status.over_defined)CONSOLE_DEBUG("Solver system is over-defined");
	if(status.under_defined)CONSOLE_DEBUG("Solver system is under-defined");
	if(status.time_limit_exceeded)CONSOLE_DEBUG("Solver exceeded time limit");

	S->last_solve_result = SLVREQ_SOLVE_FAIL;
	return SLVREQ_SOLVE_FAIL;
}

static struct Instance *child_by_name(struct Instance *inst, const char *name){
	struct Instance *child = ChildByChar(inst, AddSymbol(name));
	CU_ASSERT_FATAL(child != NULL);
	return child;
}

static enum Proc_enum run_method(struct Instance *siminst, const char *method){
	struct Name *name = CreateIdName(AddSymbol(method));
	return Initialize(GetSimulationRoot(siminst), name, "sim1", ASCERR, WP_STOPONERR, NULL, NULL);
}

static struct BlackBoxCache *find_blackbox_cache_for_output(struct Instance *var, const char *funcname){
	unsigned long i, nrels;
	if(!var || !funcname){
		return NULL;
	}
	nrels = RelationsCount(var);
	for(i = 1; i <= nrels; ++i){
		struct Instance *relinst = RelationsForAtom(var, i);
		enum Expr_enum reltype = e_undefined;
		CONST struct relation *rel;
		struct BlackBoxCache *cache;
		const char *name;
		if(!relinst || GetInstanceRelationType(relinst) != e_blackbox){
			continue;
		}
		rel = GetInstanceRelation(relinst, &reltype);
		if(!rel || reltype != e_blackbox){
			continue;
		}
		cache = RelationBlackBoxCache(rel);
		if(!cache || !cache->efunc){
			continue;
		}
		name = ExternalFuncName(cache->efunc);
		if(name && 0 == strcmp(name, funcname)){
			return cache;
		}
	}
	return NULL;
}

static AscFpropsRxnEqmDebugFreshCompareFn g_rxn_eqm_debug_fresh_compare = NULL;
static char *g_rxn_eqm_debug_fresh_compare_libpath = NULL;

static AscFpropsRxnEqmDebugFreshCompareFn load_rxn_eqm_debug_fresh_compare(void){
	char *libpath;

	if(g_rxn_eqm_debug_fresh_compare != NULL){
		return g_rxn_eqm_debug_fresh_compare;
	}

	libpath = SearchArchiveLibraryPath("johnpye/fprops/fprops_ascend", "models", ASC_ENV_LIBRARY);
	CU_ASSERT_FATAL(libpath != NULL);
	CU_ASSERT_FATAL(0 == Asc_DynamicLoad(libpath, NULL));
	g_rxn_eqm_debug_fresh_compare = (AscFpropsRxnEqmDebugFreshCompareFn)Asc_DynamicFunction(
		libpath, "asc_fprops_rxn_eqm_debug_fresh_compare"
	);
	CU_ASSERT_FATAL(g_rxn_eqm_debug_fresh_compare != NULL);
	g_rxn_eqm_debug_fresh_compare_libpath = libpath;
	return g_rxn_eqm_debug_fresh_compare;
}

static void unload_rxn_eqm_debug_fresh_compare(void){
	if(g_rxn_eqm_debug_fresh_compare_libpath != NULL){
		CU_ASSERT(0 == Asc_DynamicUnLoad(g_rxn_eqm_debug_fresh_compare_libpath));
		ASC_FREE(g_rxn_eqm_debug_fresh_compare_libpath);
		g_rxn_eqm_debug_fresh_compare_libpath = NULL;
		g_rxn_eqm_debug_fresh_compare = NULL;
	}
}

static double nox_air_demo_flow_by_name(const char *name){
	if(!name){
		return NAN;
	}
	if(0 == strcmp(name, "nitrogen")) return 0.7805063939184;
	if(0 == strcmp(name, "oxygen")) return 0.2093705103096;
	if(0 == strcmp(name, "argon")) return 0.009695855772;
	if(0 == strcmp(name, "water")) return 0.015;
	if(0 == strcmp(name, "carbondioxide")) return 0.00042724;
	if(0 == strcmp(name, "nitric_oxide")) return 0.0;
	if(0 == strcmp(name, "nitrogen_dioxide")) return 0.0;
	if(0 == strcmp(name, "carbonmonoxide")) return 0.0;
	if(0 == strcmp(name, "hydrogen")) return 0.0;
	return NAN;
}

static void fill_nox_air_demo_inputs(const TestAscFpropsRxnData *rxn, double T, double *inputs){
	int i;
	CU_ASSERT_FATAL(inputs != NULL);
	CU_ASSERT_FATAL(rxn != NULL);
	CU_ASSERT_FATAL(rxn->ns == 9);
	CU_ASSERT_FATAL(rxn->names != NULL);
	inputs[0] = T;
	inputs[1] = 101325.0;
	for(i = 0; i < rxn->ns; ++i){
		double ni = nox_air_demo_flow_by_name(rxn->names[i]);
		CU_ASSERT_FATAL(isfinite(ni));
		inputs[2 + i] = ni;
	}
}

static int find_species_index(const TestAscFpropsRxnData *rxn, const char *name){
	int i;
	if(!rxn || !name || !rxn->names){
		return -1;
	}
	for(i = 0; i < rxn->ns; ++i){
		if(rxn->names[i] && 0 == strcmp(rxn->names[i], name)){
			return i;
		}
	}
	return -1;
}

static void fill_nan_array(double *values, int n){
	int i;
	if(!values || n <= 0){
		return;
	}
	for(i = 0; i < n; ++i){
		values[i] = NAN;
	}
}

static void destroy_test_simulation(SlvReqC *S){
	if(!S){
		return;
	}
	CONSOLE_DEBUG("Destroying system...");
	if(S->sys){
		system_destroy(S->sys);
		S->sys = NULL;
	}
	system_free_reused_mem();
	CONSOLE_DEBUG("Destroy solver engines");
	solver_destroy_engines();
	CONSOLE_DEBUG("Destroying instance tree");
	if(S->siminst){
		sim_destroy(S->siminst);
		S->siminst = NULL;
	}
	Asc_CompilerDestroy();
}

static void load_fprops_model(const char *modelfile, const char *modelname, SlvReqC *S){
	int status;

	memset(S, 0, sizeof(*S));
	Asc_CompilerInit(1);
	Asc_PutEnv(ASC_ENV_LIBRARY "=models");
	Asc_PutEnv(ASC_ENV_SOLVERS "=solvers/qrslv");

	Asc_OpenModule(modelfile,&status);
	CU_ASSERT_FATAL(status == 0);
	CU_ASSERT_FATAL(0 == zz_parse());
	CU_ASSERT_FATAL(FindType(AddSymbol(modelname))!=NULL);

	S->siminst = SimsCreateInstance(AddSymbol(modelname), AddSymbol("sim1"), e_normal, NULL);
	CU_ASSERT_FATAL(S->siminst!=NULL);

	{
		SlvReqHooks hooks = {
			.set_solver_fn = &slvreq_c_set_solver,
			.set_option_fn = &slvreq_c_set_option,
			.do_solve_fn = &slvreq_c_do_solve,
			.user_data = S
		};
		slvreq_assign_hooks(S->siminst, &hooks);
	}
}

/* Exercise the registered callbacks in the same order as the compiler.
 * A numerical fallback would pass the model solve, so check the analytic
 * status here as well as each Jacobian entry. */
static void check_property_jacobian(struct BlackBoxCache *cache, double *x){
	CU_ASSERT_PTR_NOT_NULL_FATAL(cache);
	ExtBBoxFunc *value = cache->efunc->u.black.value;
	ExtBBoxFunc *deriv = cache->efunc->u.black.deriv;
	CU_ASSERT_PTR_NOT_NULL_FATAL(deriv);
	int n = cache->inputsLen, m = cache->outputsLen;
	CU_ASSERT_FATAL(n > 0 && n <= 7 && m > 0 && m <= 4);
	double base[4], plus[4], minus[4], jac[28];
	cache->interp.task = bb_func_eval;
	CU_ASSERT_EQUAL_FATAL(value(&cache->interp,n,m,x,base,NULL),0);
	cache->interp.task = bb_deriv_eval;
	CU_ASSERT_EQUAL_FATAL(deriv(&cache->interp,n,m,x,base,jac),0);
	cache->interp.task = bb_func_eval;
	for(int j = 0; j < n; ++j){
		double saved = x[j], step = fabs(saved)*1e-5;
		CU_ASSERT_FATAL(step > 0);
		x[j] = saved+step;
		CU_ASSERT_EQUAL_FATAL(value(&cache->interp,n,m,x,plus,NULL),0);
		x[j] = saved-step;
		CU_ASSERT_EQUAL_FATAL(value(&cache->interp,n,m,x,minus,NULL),0);
		x[j] = saved;
		for(int i = 0; i < m; ++i){
			double central = (plus[i]-minus[i])/(2*step);
			CU_ASSERT_DOUBLE_EQUAL(jac[i*n+j],central,1e-5*fabs(central)+1e-16);
		}
	}
}

static void test_property_jacobians(void){
	const char *file = "test/fprops/fprops_test_base.a4c";
	SlvReqC S;
	load_fprops_model(file,"co2_jacobians",&S);
	struct Instance *root = GetSimulationRoot(S.siminst);
	struct Instance *T = child_by_name(root,"T");
	double ph[] = {7.4e6,330898.468};
	double vT[] = {0.0041093802,310};
	double Trho[] = {310,243.35};
	check_property_jacobian(find_blackbox_cache_for_output(child_by_name(root,"p_check"),"fprops_p_Trho"),Trho);
	check_property_jacobian(find_blackbox_cache_for_output(T,"fprops_Tvsx_ph"),ph);
	check_property_jacobian(find_blackbox_cache_for_output(child_by_name(root,"p"),"fprops_phsx_vT"),vT);
	destroy_test_simulation(&S);

	load_fprops_model(file,"stream_state_test_sodium_h",&S);
	T = child_by_name(GetSimulationRoot(S.siminst),"T");
	double sodium[] = {5e5,1020000.};
	check_property_jacobian(find_blackbox_cache_for_output(T,"fprops_Tvsx_ph"),sodium);
	check_property_jacobian(find_blackbox_cache_for_output(T,"fprops_Tvsx_h_incomp"),sodium+1);
	destroy_test_simulation(&S);

	load_fprops_model(file,"stream_state_test",&S);
	T = child_by_name(GetSimulationRoot(S.siminst),"T");
	struct BlackBoxCache *cache = find_blackbox_cache_for_output(T,"fprops_Tvsx_ph");
	CU_ASSERT_PTR_NOT_NULL_FATAL(cache);
	double wet[] = {1e6,2e6}, y[4], jac[8];
	cache->interp.task = bb_func_eval;
	CU_ASSERT_EQUAL_FATAL(cache->efunc->u.black.value(&cache->interp,2,4,wet,y,NULL),0);
	CU_ASSERT(y[3] > 0 && y[3] < 1);
	cache->interp.task = bb_deriv_eval;
	CU_ASSERT_EQUAL(cache->efunc->u.black.deriv(&cache->interp,2,4,wet,y,jac),ASC_BBOX_DERIV_FD);
	destroy_test_simulation(&S);
}

static void test_heatex_slices(void){
	SlvReqC S;
	load_fprops_model("test/fprops/heatex_check.a4c","heatex_check",&S);
	struct Instance *pinch = child_by_name(GetSimulationRoot(S.siminst),"pinch");
	struct BlackBoxCache *cache = find_blackbox_cache_for_output(pinch,"heatex_DT_phmphmQ");
	CU_ASSERT_PTR_NOT_NULL_FATAL(cache);
	ExtBBoxFunc *value = cache->efunc->u.black.value;
	cache->interp.task = bb_func_eval;
	double x[] = {1e5,4e5,1,1e5,1e6,1,1e5}, base, result;
	CU_ASSERT_EQUAL_FATAL(value(&cache->interp,7,1,x,&base,NULL),0);
	CU_ASSERT(isfinite(base) && base > 0);
	/* The cold stream can fail only after several valid slices. */
	const double bad[] = {0,2.4e6,0,0,-1e8,0,NAN};
	for(int i=0; i<7; ++i){
		double saved = x[i];
		x[i] = bad[i];
		result = -123;
		CU_ASSERT_NOT_EQUAL(value(&cache->interp,7,1,x,&result,NULL),0);
		CU_ASSERT_EQUAL(result,-123);
		x[i] = saved;
	}
	CU_ASSERT_EQUAL(value(&cache->interp,7,1,x,&result,NULL),0);
	CU_ASSERT_EQUAL(result,base);
	check_property_jacobian(cache,x);
	/* With zero duty all slices tie. A previous value must never supply
	 * a stale active slice for this point. */
	x[6] = 0;
	double jac[7];
	cache->interp.task = bb_deriv_eval;
	CU_ASSERT_EQUAL(cache->efunc->u.black.deriv(&cache->interp,7,1,x,&result,jac),ASC_BBOX_DERIV_FD);
	cache->interp.task = bb_func_eval;
	CU_ASSERT_EQUAL(value(&cache->interp,7,1,x,&result,NULL),0);
	cache->interp.task = bb_deriv_eval;
	CU_ASSERT_EQUAL(cache->efunc->u.black.deriv(&cache->interp,7,1,x,&result,jac),ASC_BBOX_DERIV_FD);
	destroy_test_simulation(&S);
}

static void test_property_cache_retry(void){
	static const struct {
		const char *model, *function;
		int n;
		double p, h;
	} cases[] = {
		{"stream_state_test_co2", "fprops_Tvsx_ph", 2, 1e6, 350000.0},
		{"stream_state_test_sodium_h", "fprops_Tvsx_ph", 2, 5e5, 1020000.0},
		{"stream_state_test_sodium_h", "fprops_Tvsx_h_incomp", 1, 0, 1020000.0}
	};
	for(unsigned i = 0; i < sizeof(cases)/sizeof(cases[0]); ++i){
		SlvReqC S;
		load_fprops_model("test/fprops/fprops_test_base.a4c",cases[i].model,&S);
		struct Instance *root = GetSimulationRoot(S.siminst);
		struct BlackBoxCache *cache = find_blackbox_cache_for_output(child_by_name(root,"T"),cases[i].function);
		CU_ASSERT_PTR_NOT_NULL_FATAL(cache);
		ExtBBoxFunc *value = cache->efunc->u.black.value;
		int n = cache->inputsLen;
		CU_ASSERT_FATAL(n == cases[i].n && cache->outputsLen == 4);
		double inputs[2] = {cases[i].p,0};
		inputs[n-1] = cases[i].h;
		double original[4], outputs[4];
		cache->interp.task = bb_func_eval;
		/* Call the function directly so the compiler cache can't hide a
		 * stale result in the property callback itself. */
		CU_ASSERT_EQUAL(value(&cache->interp,n,4,inputs,original,NULL),0);
		inputs[n-1] = -1e8;
		for(int k = 0; k < 2; ++k){
			CU_ASSERT_NOT_EQUAL(value(&cache->interp,n,4,inputs,outputs,NULL),0);
		}
		inputs[n-1] = cases[i].h;
		CU_ASSERT_EQUAL(value(&cache->interp,n,4,inputs,outputs,NULL),0);
		for(int k = 0; k < 4; ++k)CU_ASSERT_DOUBLE_EQUAL(outputs[k],original[k],1e-8);
		destroy_test_simulation(&S);
	}
}

static void test_nox_air_debug_single_point(double T, int expect_success){
	static const char *modelfile = "johnpye/fprops/reactive_equil_nox_air_demo.a4c";
	static const char *modelname = "reactive_equil_nox_air_debug";
	SlvReqC S;
	struct Instance *root;
	enum Proc_enum pe;
	int bbox_before = BlackBoxCacheAlive();

	load_fprops_model(modelfile, modelname, &S);
	root = GetSimulationRoot(S.siminst);
	CU_ASSERT_FATAL(root != NULL);

	pe = run_method(S.siminst, "default_self");
	CU_ASSERT_FATAL(pe == Proc_all_ok);
	SetRealAtomValue(child_by_name(root, "T_reactor"), T, 0);
	pe = run_method(S.siminst, "solve_case");

	fprintf(stderr,
		"NOx ASCEND characterization: T=%.0f pe=%d solve_calls=%d ok=%u ready=%u calc_ok=%u div=%u iterlim=%u over=%u under=%u\n",
		T, (int)pe, S.solve_calls, S.last_status.ok, S.last_status.ready_to_solve,
		S.last_status.calc_ok, S.last_status.diverged, S.last_status.iteration_limit_exceeded,
		S.last_status.over_defined, S.last_status.under_defined);

	if(expect_success){
		CU_ASSERT(pe == Proc_all_ok);
		CU_ASSERT_EQUAL(S.last_solve_result, 0);
		CU_ASSERT_TRUE(S.last_status.ok);
		CU_ASSERT_TRUE(S.last_status.calc_ok);
	}else{
		CU_ASSERT_NOT_EQUAL(S.last_solve_result, 0);
		CU_ASSERT_FALSE(S.last_status.ok);
	}

	destroy_test_simulation(&S);
	CU_ASSERT_EQUAL(BlackBoxCacheAlive(), bbox_before);
}

static void test_nox_air_debug_1100K(void){
	test_nox_air_debug_single_point(1100.0, 1);
}

static void test_nox_air_debug_lowT_fresh_characterization(void){
	static const double temps[] = {700.0, 650.0, 300.0};
	static const int expect_success[] = {1, 1, 1};
	size_t i;
	for(i = 0; i < sizeof(temps) / sizeof(temps[0]); ++i){
		test_nox_air_debug_single_point(temps[i], expect_success[i]);
	}
}

static void test_nox_air_debug_reuse_descending_pathology(void){
	static const char *modelfile = "johnpye/fprops/reactive_equil_nox_air_demo.a4c";
	static const char *modelname = "reactive_equil_nox_air_debug";
	static const double temps[] = {1100.0, 1000.0, 900.0, 800.0, 700.0, 650.0};
	SlvReqC S;
	struct Instance *root;
	struct Instance *T_reactor;
	struct Instance *NO2_out;
	enum Proc_enum pe;
	double no2_1100 = NAN;
	double no2_650 = NAN;
	int solve_ret_650 = 0;
	size_t i;

	load_fprops_model(modelfile, modelname, &S);
	root = GetSimulationRoot(S.siminst);
	CU_ASSERT_FATAL(root != NULL);
	T_reactor = child_by_name(root, "T_reactor");
	NO2_out = child_by_name(root, "NO2_out");

	pe = run_method(S.siminst, "default_self");
	CU_ASSERT_FATAL(pe == Proc_all_ok);

	for(i = 0; i < sizeof(temps) / sizeof(temps[0]); ++i){
		SetRealAtomValue(T_reactor, temps[i], 0);
		pe = run_method(S.siminst, "solve_case");
		fprintf(stderr,
			"NOx ASCEND reuse characterization: T=%.0f pe=%d solve_calls=%d ok=%u calc_ok=%u div=%u no2=%.17g\n",
			temps[i], (int)pe, S.solve_calls, S.last_status.ok, S.last_status.calc_ok,
			S.last_status.diverged, RealAtomValue(NO2_out));
		if(temps[i] == 1100.0){
			no2_1100 = RealAtomValue(NO2_out);
		}
		if(temps[i] == 650.0){
			no2_650 = RealAtomValue(NO2_out);
			solve_ret_650 = S.last_slv_solve_return;
		}
	}

	CU_ASSERT_TRUE(isfinite(no2_1100));
	CU_ASSERT_TRUE(isfinite(no2_650));
	CU_ASSERT_TRUE(no2_1100 < 1e-3);
	CU_ASSERT_TRUE(no2_650 < no2_1100);
	CU_ASSERT_TRUE(no2_650 < 1e-5);
	CU_ASSERT_EQUAL(solve_ret_650, 0);

	destroy_test_simulation(&S);
}

static void test_nox_air_debug_reuse_descending_to_300K(void){
	static const char *modelfile = "johnpye/fprops/reactive_equil_nox_air_demo.a4c";
	static const char *modelname = "reactive_equil_nox_air_debug";
	static const double temps[] = {1100.0, 1000.0, 900.0, 800.0, 700.0, 650.0, 600.0, 500.0, 400.0, 300.0};
	SlvReqC S;
	struct Instance *root;
	struct Instance *T_reactor;
	struct Instance *NO_out;
	struct Instance *NO2_out;
	struct Instance *CO_out;
	struct Instance *H2_out;
	enum Proc_enum pe;
	size_t i;
	double no2_prev = HUGE_VAL;

	load_fprops_model(modelfile, modelname, &S);
	root = GetSimulationRoot(S.siminst);
	CU_ASSERT_FATAL(root != NULL);
	T_reactor = child_by_name(root, "T_reactor");
	NO_out = child_by_name(root, "NO_out");
	NO2_out = child_by_name(root, "NO2_out");
	CO_out = child_by_name(root, "CO_out");
	H2_out = child_by_name(root, "H2_out");

	pe = run_method(S.siminst, "default_self");
	CU_ASSERT_FATAL(pe == Proc_all_ok);

	for(i = 0; i < sizeof(temps) / sizeof(temps[0]); ++i){
		double no = NAN;
		double no2 = NAN;
		double co = NAN;
		double h2 = NAN;
		SetRealAtomValue(T_reactor, temps[i], 0);
		pe = run_method(S.siminst, "solve_case");
		no = RealAtomValue(NO_out);
		no2 = RealAtomValue(NO2_out);
		co = RealAtomValue(CO_out);
		h2 = RealAtomValue(H2_out);
		fprintf(stderr,
			"NOx ASCEND reuse to 300K: T=%.0f pe=%d solve_calls=%d solve_ret=%d ok=%u calc_ok=%u "
			"NO=%.17g NO2=%.17g CO=%.17g H2=%.17g\n",
			temps[i], (int)pe, S.solve_calls, S.last_slv_solve_return,
			S.last_status.ok, S.last_status.calc_ok, no, no2, co, h2);
		CU_ASSERT_EQUAL(S.last_slv_solve_return, 0);
		CU_ASSERT_TRUE(S.last_status.ok);
		CU_ASSERT_TRUE(S.last_status.calc_ok);
		CU_ASSERT_TRUE(isfinite(no));
		CU_ASSERT_TRUE(isfinite(no2));
		CU_ASSERT_TRUE(isfinite(co));
		CU_ASSERT_TRUE(isfinite(h2));
		CU_ASSERT_TRUE(no >= 0.0);
		CU_ASSERT_TRUE(no2 >= 0.0);
		CU_ASSERT_TRUE(co >= 0.0);
		CU_ASSERT_TRUE(h2 >= 0.0);
		CU_ASSERT_TRUE(no2 <= no2_prev + 1e-12);
		if(temps[i] == 500.0){
			CU_ASSERT_TRUE(no2 < 5e-8);
		}
		if(temps[i] == 400.0){
			CU_ASSERT_TRUE(no2 < 1e-8);
		}
		if(temps[i] == 300.0){
			CU_ASSERT_TRUE(no2 < 1e-9);
		}
		no2_prev = no2;
	}

	destroy_test_simulation(&S);
	unload_rxn_eqm_debug_fresh_compare();
}

static void test_nox_air_debug_direct_eval_vs_solver_650K(void){
	static const char *modelfile = "johnpye/fprops/reactive_equil_nox_air_demo.a4c";
	static const char *modelname = "reactive_equil_nox_air_debug";
	SlvReqC S;
	struct Instance *root;
	struct Instance *NO_out;
	struct BlackBoxCache *cache;
	TestAscFpropsRxnData *rxn;
	AscFpropsRxnEqmDebugFreshCompareFn fresh_compare;
	ExtBBoxFunc *valuefn;
	double inputs[11];
	double outputs_direct[9];
	double outputs_fresh[9];
	int status_bbox_predefault;
	int status_fresh_predefault;
	int status_bbox_before;
	int status_fresh_before;
	enum Request_type old_task;
	enum Proc_enum pe;
	int status_bbox_after;
	int status_fresh_after;
	int idx_co;
	int idx_no;
	int idx_no2;
	int idx_h2;

	load_fprops_model(modelfile, modelname, &S);
	root = GetSimulationRoot(S.siminst);
	CU_ASSERT_FATAL(root != NULL);
	NO_out = child_by_name(root, "NO_out");

	pe = run_method(S.siminst, "default_self");
	CU_ASSERT_FATAL(pe == Proc_all_ok);

	cache = find_blackbox_cache_for_output(NO_out, "fprops_rxn_eqm_TPn");
	CU_ASSERT_FATAL(cache != NULL);
	CU_ASSERT_FATAL(cache->efunc != NULL);
	rxn = (TestAscFpropsRxnData *)cache->interp.user_data;
	CU_ASSERT_FATAL(rxn != NULL);
	fresh_compare = load_rxn_eqm_debug_fresh_compare();
	valuefn = cache->efunc->u.black.value;
	CU_ASSERT_FATAL(valuefn != NULL);
	idx_co = find_species_index(rxn, "carbonmonoxide");
	idx_no = find_species_index(rxn, "nitric_oxide");
	idx_no2 = find_species_index(rxn, "nitrogen_dioxide");
	idx_h2 = find_species_index(rxn, "hydrogen");
	CU_ASSERT_FATAL(idx_co >= 0);
	CU_ASSERT_FATAL(idx_no >= 0);
	CU_ASSERT_FATAL(idx_no2 >= 0);
	CU_ASSERT_FATAL(idx_h2 >= 0);

	fill_nox_air_demo_inputs(rxn, 650.0, inputs);
	fill_nan_array(outputs_direct, 9);
	fill_nan_array(outputs_fresh, 9);
	old_task = cache->interp.task;
	cache->interp.task = bb_func_eval;
	status_bbox_predefault = valuefn(&cache->interp, 11, 9, inputs, outputs_direct, NULL);
	cache->interp.task = old_task;
	status_fresh_predefault = fresh_compare(cache->interp.user_data, 650.0, 101325.0, &inputs[2], outputs_fresh);

	fprintf(stderr,
		"NOx ASCEND pre-default characterization: bbox_predefault=%d fresh_predefault=%d "
		"NO2=%.17g fresh_NO2=%.17g CO=%.17g fresh_CO=%.17g\n",
		status_bbox_predefault, status_fresh_predefault,
		outputs_direct[idx_no2], outputs_fresh[idx_no2],
		outputs_direct[idx_co], outputs_fresh[idx_co]);

	fill_nan_array(outputs_direct, 9);
	fill_nan_array(outputs_fresh, 9);
	old_task = cache->interp.task;
	cache->interp.task = bb_func_eval;
	status_bbox_before = valuefn(&cache->interp, 11, 9, inputs, outputs_direct, NULL);
	cache->interp.task = old_task;
	status_fresh_before = fresh_compare(cache->interp.user_data, 650.0, 101325.0, &inputs[2], outputs_fresh);

	fprintf(stderr,
		"NOx ASCEND direct-eval characterization: bbox_before=%d fresh_before=%d "
		"NO=%.17g NO2=%.17g CO=%.17g H2=%.17g fresh_NO=%.17g fresh_NO2=%.17g fresh_CO=%.17g fresh_H2=%.17g\n",
		status_bbox_before, status_fresh_before,
		outputs_direct[idx_no], outputs_direct[idx_no2], outputs_direct[idx_co], outputs_direct[idx_h2],
		outputs_fresh[idx_no], outputs_fresh[idx_no2], outputs_fresh[idx_co], outputs_fresh[idx_h2]);

	CU_ASSERT_EQUAL(status_bbox_before, 0);
	CU_ASSERT_EQUAL(status_fresh_before, 0);
	CU_ASSERT_EQUAL(status_bbox_predefault, status_bbox_before);
	CU_ASSERT_EQUAL(status_fresh_predefault, status_fresh_before);
	CU_ASSERT_TRUE(outputs_direct[idx_no] > 1e-8);
	CU_ASSERT_TRUE(outputs_direct[idx_no2] > 1e-8);
	CU_ASSERT_TRUE(outputs_direct[idx_no2] < 1e-4);
	CU_ASSERT_TRUE(outputs_direct[idx_co] < 1e-12);
	CU_ASSERT_TRUE(outputs_direct[idx_h2] < 1e-12);
	CU_ASSERT_DOUBLE_EQUAL(outputs_fresh[idx_no], outputs_direct[idx_no], 1e-12);
	CU_ASSERT_DOUBLE_EQUAL(outputs_fresh[idx_no2], outputs_direct[idx_no2], 1e-12);
	CU_ASSERT_DOUBLE_EQUAL(outputs_fresh[idx_co], outputs_direct[idx_co], 1e-18);
	CU_ASSERT_DOUBLE_EQUAL(outputs_fresh[idx_h2], outputs_direct[idx_h2], 1e-18);

	SetRealAtomValue(child_by_name(root, "T_reactor"), 650.0, 0);
	pe = run_method(S.siminst, "solve_case");

	fill_nan_array(outputs_direct, 9);
	fill_nan_array(outputs_fresh, 9);
	cache->interp.task = bb_func_eval;
	status_bbox_after = valuefn(&cache->interp, 11, 9, inputs, outputs_direct, NULL);
	cache->interp.task = old_task;
	status_fresh_after = fresh_compare(cache->interp.user_data, 650.0, 101325.0, &inputs[2], outputs_fresh);

	fprintf(stderr,
		"NOx ASCEND direct-eval after solve: pe=%d solve_result=%d ok=%u calc_ok=%u "
		"bbox_after=%d fresh_after=%d NO2=%.17g fresh_NO2=%.17g\n",
		(int)pe, S.last_solve_result, S.last_status.ok, S.last_status.calc_ok,
		status_bbox_after, status_fresh_after, outputs_direct[idx_no2], outputs_fresh[idx_no2]);

	CU_ASSERT_EQUAL(S.last_solve_result, 0);
	CU_ASSERT_TRUE(S.last_status.ok);
	CU_ASSERT_TRUE(S.last_status.calc_ok);
	CU_ASSERT_EQUAL(status_bbox_after, 0);
	CU_ASSERT_EQUAL(status_fresh_after, 0);
	CU_ASSERT_TRUE(outputs_direct[idx_no2] > 1e-8);
	CU_ASSERT_TRUE(outputs_direct[idx_no2] < 1e-4);
	CU_ASSERT_DOUBLE_EQUAL(outputs_fresh[idx_no2], outputs_direct[idx_no2], 1e-12);

	destroy_test_simulation(&S);
	unload_rxn_eqm_debug_fresh_compare();
}

static void test_nox_air_debug_direct_eval_vs_solver_300K(void){
	static const char *modelfile = "johnpye/fprops/reactive_equil_nox_air_demo.a4c";
	static const char *modelname = "reactive_equil_nox_air_debug";
	SlvReqC S;
	struct Instance *root;
	struct Instance *NO_out;
	struct BlackBoxCache *cache;
	TestAscFpropsRxnData *rxn;
	AscFpropsRxnEqmDebugFreshCompareFn fresh_compare;
	ExtBBoxFunc *valuefn;
	double inputs[11];
	double outputs_direct[9];
	double outputs_fresh[9];
	int status_bbox_before;
	int status_fresh_before;
	enum Request_type old_task;
	enum Proc_enum pe;
	int status_bbox_after;
	int status_fresh_after;
	int idx_no;
	int idx_no2;

	load_fprops_model(modelfile, modelname, &S);
	root = GetSimulationRoot(S.siminst);
	CU_ASSERT_FATAL(root != NULL);
	NO_out = child_by_name(root, "NO_out");

	pe = run_method(S.siminst, "default_self");
	CU_ASSERT_FATAL(pe == Proc_all_ok);

	cache = find_blackbox_cache_for_output(NO_out, "fprops_rxn_eqm_TPn");
	CU_ASSERT_FATAL(cache != NULL);
	CU_ASSERT_FATAL(cache->efunc != NULL);
	rxn = (TestAscFpropsRxnData *)cache->interp.user_data;
	CU_ASSERT_FATAL(rxn != NULL);
	fresh_compare = load_rxn_eqm_debug_fresh_compare();
	valuefn = cache->efunc->u.black.value;
	CU_ASSERT_FATAL(valuefn != NULL);
	idx_no = find_species_index(rxn, "nitric_oxide");
	idx_no2 = find_species_index(rxn, "nitrogen_dioxide");
	CU_ASSERT_FATAL(idx_no >= 0);
	CU_ASSERT_FATAL(idx_no2 >= 0);

	fill_nox_air_demo_inputs(rxn, 300.0, inputs);
	fill_nan_array(outputs_direct, 9);
	fill_nan_array(outputs_fresh, 9);
	old_task = cache->interp.task;
	cache->interp.task = bb_func_eval;
	status_bbox_before = valuefn(&cache->interp, 11, 9, inputs, outputs_direct, NULL);
	cache->interp.task = old_task;
	status_fresh_before = fresh_compare(cache->interp.user_data, 300.0, 101325.0, &inputs[2], outputs_fresh);

	fprintf(stderr,
		"NOx ASCEND direct-eval 300K characterization: bbox_before=%d fresh_before=%d "
		"NO=%.17g NO2=%.17g fresh_NO=%.17g fresh_NO2=%.17g\n",
		status_bbox_before, status_fresh_before,
		outputs_direct[idx_no], outputs_direct[idx_no2],
		outputs_fresh[idx_no], outputs_fresh[idx_no2]);

	CU_ASSERT_TRUE(status_bbox_before != 0);
	CU_ASSERT_EQUAL(status_bbox_before, status_fresh_before);

	SetRealAtomValue(child_by_name(root, "T_reactor"), 300.0, 0);
	pe = run_method(S.siminst, "solve_case");

	fill_nan_array(outputs_direct, 9);
	fill_nan_array(outputs_fresh, 9);
	cache->interp.task = bb_func_eval;
	status_bbox_after = valuefn(&cache->interp, 11, 9, inputs, outputs_direct, NULL);
	cache->interp.task = old_task;
	status_fresh_after = fresh_compare(cache->interp.user_data, 300.0, 101325.0, &inputs[2], outputs_fresh);

	fprintf(stderr,
		"NOx ASCEND direct-eval 300K after solve: pe=%d solve_result=%d ok=%u calc_ok=%u "
		"bbox_after=%d fresh_after=%d\n",
		(int)pe, S.last_solve_result, S.last_status.ok, S.last_status.calc_ok,
		status_bbox_after, status_fresh_after);

	CU_ASSERT_EQUAL(S.last_solve_result, 0);
	CU_ASSERT_TRUE(S.last_status.ok);
	CU_ASSERT_TRUE(S.last_status.calc_ok);
	CU_ASSERT_TRUE(status_bbox_after != 0);
	CU_ASSERT_EQUAL(status_bbox_after, status_fresh_after);

	destroy_test_simulation(&S);
	unload_rxn_eqm_debug_fresh_compare();
}



/*
	Test that the slvreq mechanism works within the C layer
*/
static void test_fprops_model(const char *modelname){
	int status;

	Asc_CompilerInit(1);
	Asc_PutEnv(ASC_ENV_LIBRARY "=models");
	Asc_PutEnv(ASC_ENV_SOLVERS "=solvers/qrslv");
	char *lib = Asc_GetEnv(ASC_ENV_SOLVERS);
	CONSOLE_DEBUG("%s = %s\n",ASC_ENV_SOLVERS,lib);
	ASC_FREE(lib);

	/* load the file */
	Asc_OpenModule("test/fprops/fprops_test_base.a4c",&status);
	CU_ASSERT(status == 0);

	/* parse it */
	CU_ASSERT(0 == zz_parse());

	/* find the model */
	CU_ASSERT(FindType(AddSymbol(modelname))!=NULL);

	/* instantiate it */
	SlvReqC S;
	S.siminst = SimsCreateInstance(AddSymbol(modelname), AddSymbol("sim1"), e_normal, NULL);
	CU_ASSERT_FATAL(S.siminst!=NULL);
#undef TESTFILE

	/* do the solver hooks */
	S.sys = NULL;
	{
		SlvReqHooks hooks = {
			.set_solver_fn = &slvreq_c_set_solver,
			.set_option_fn = &slvreq_c_set_option,
			.do_solve_fn = &slvreq_c_do_solve,
			.user_data = &S
		};
		slvreq_assign_hooks(S.siminst, &hooks);
	}

    CONSOLE_DEBUG("RUNNING ON_LOAD");

	/** Call on_load */
	struct Name *name = CreateIdName(AddSymbol("on_load"));
	enum Proc_enum pe = Initialize(GetSimulationRoot(S.siminst),name,"sim1", ASCERR, WP_STOPONERR, NULL, NULL);
	CU_ASSERT(pe==Proc_all_ok);

	/* assume that this clever model will have already solved and self-tested itself */

	CONSOLE_DEBUG("Destroying system...");
	if(S.sys)system_destroy(S.sys);
	system_free_reused_mem();

	CONSOLE_DEBUG("Destroy solver engines");
	solver_destroy_engines();

	/* destroy all that stuff */
	CONSOLE_DEBUG("Destroying instance tree");
	CU_ASSERT(S.siminst != NULL);
	sim_destroy(S.siminst);

	Asc_CompilerDestroy();
}

/*===========================================================================*/
/* Registration information */


#define TESTS1(T,X) \
	T(stream_state_test) \
	X T(stream_state_test_co2) \
	X T(stream_state_test_toluene) \
	X T(stream_state_test_sodium_h) \
	X T(stream_state_test_sodium_pT) \
	X T(pump_simple_test) \
	X T(sodium_test)

/* need a little function for each model we're testing... */
#define T(N) static void test_##N(void){\
		test_fprops_model(#N);\
	}
#define X
TESTS1(T,X)
#undef T
#undef X

#define X
#define TESTS(T) \
	TESTS1(T,X) \
	X T(property_jacobians) \
	X T(heatex_slices) \
	X T(property_cache_retry) \
	X T(nox_air_debug_1100K) \
	X T(nox_air_debug_lowT_fresh_characterization) \
	X T(nox_air_debug_reuse_descending_pathology) \
	X T(nox_air_debug_reuse_descending_to_300K) \
	X T(nox_air_debug_direct_eval_vs_solver_650K) \
	X T(nox_air_debug_direct_eval_vs_solver_300K)

REGISTER_TESTS_SIMPLE(solver_fprops, TESTS)
#undef X


