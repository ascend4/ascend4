/*	ASCEND modelling environment
	Copyright (C) 2007 Carnegie Mellon University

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
	Unit test functions for blackbox parsing/loading/evaluating.
*/
#include <math.h>
#include <string.h>

#include <ascend/general/env.h>
#include <ascend/general/platform.h>
#include <ascend/utilities/ascEnvVar.h>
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
#include <ascend/compiler/pending.h>
#include <ascend/compiler/initialize.h>
#include <ascend/compiler/mathinst.h>
#include <ascend/compiler/relation_util.h>
#include <ascend/compiler/rel_blackbox.h> // needed for leak test

#include <ascend/compiler/packages.h>
#include <ascend/system/system.h>
#include <ascend/system/slv_client.h>
#include <ascend/solver/solver.h>
#include <ascend/system/slv_server.h>

#include <test/common.h>
#include <test/assertimpl.h>

static struct Instance *load_model(const char *name,int should_have_error){
	Asc_CompilerInit(1);
	Asc_PutEnv(ASC_ENV_LIBRARY "=models");

	/* load the file */
	char path[PATH_MAX];
	strcpy((char *)path,"test/blackbox/");
	strncat(path, name, PATH_MAX - strlen(path));
	strncat(path, ".a4c", PATH_MAX - strlen(path));
	int openmodulestatus;
	Asc_OpenModule(path,&openmodulestatus);
	CU_ASSERT(openmodulestatus == 0);

	/* parse it */

	error_reporter_tree_start();

	CU_ASSERT(zz_parse() == 0);

	CONSOLE_DEBUG("Parse completed");

	/* instantiate it */
	struct Instance *sim = SimsCreateInstance(AddSymbol(name), AddSymbol("sim1"), e_normal, NULL);
	if(error_reporter_tree_has_error()){
		if(!should_have_error){
			CU_FAIL("Unexpected failure in SimsCreateInstance");
		}
	}else{
		if(should_have_error){
			CU_FAIL("No error found although expected in SimsCreateInstance");
		}
	}
	error_reporter_tree_end();
	return sim;
}

static void test_parsefail1(void){
	struct Instance *sim = load_model("parsefail1",1);
	if(sim)sim_destroy(sim);
	Asc_CompilerDestroy();
}

static void test_parsefail2(void){
	struct Instance *sim = load_model("parsefail2",1);
	if(sim)sim_destroy(sim);
	Asc_CompilerDestroy();
}

static void test_parsefail3(void){
	struct Instance *sim = load_model("parsefail3",1);
	if(sim)sim_destroy(sim);
	Asc_CompilerDestroy();
}

static void test_parsefail4(void){
	struct Instance *sim = load_model("parsefail4",1);
	if(sim)sim_destroy(sim);
	Asc_CompilerDestroy();
}


/**
	check that blackbox load and solves correctly
*/
static void load_solve_test(const char *filenamestem, const char *modelname){
	int status;

	/* load the file */
	char modelpath[PATH_MAX];
	strcpy((char *)modelpath,"test/blackbox/");
	strncat(modelpath, filenamestem, PATH_MAX - strlen(modelpath));
	strncat(modelpath, ".a4c", PATH_MAX - strlen(modelpath));
	
	/* load, parse/compile, instantiate, initialise, solve, self-test, destroy */
	Asc_CompilerInit(0);
	CU_TEST(0 == Asc_PutEnv(ASC_ENV_LIBRARY "=models"));
	CU_TEST(0 == Asc_PutEnv(ASC_ENV_SOLVERS "=solvers/qrslv"));
	CU_TEST(0 == package_load("qrslv",NULL));
	int qrslv_index = slv_lookup_client("QRSlv");
	CU_ASSERT_FATAL(qrslv_index != -1);
	Asc_OpenModule(modelpath,&status);
	CU_ASSERT(status == 0);
	CU_ASSERT(0 == zz_parse());
	if(modelname==NULL)modelname = filenamestem;
	CU_ASSERT(FindType(AddSymbol(modelname))!=NULL);
	struct Instance *siminst = SimsCreateInstance(AddSymbol(modelname), AddSymbol("sim1"), e_normal, NULL);
	CU_ASSERT_FATAL(siminst!=NULL);
	struct Name *name = CreateIdName(AddSymbol("on_load"));
	enum Proc_enum pe = Initialize(GetSimulationRoot(siminst),name,"sim1", ASCERR, WP_STOPONERR, NULL, NULL);
	CU_ASSERT(pe==Proc_all_ok);
	slv_system_t sys = system_build(GetSimulationRoot(siminst));
	CU_ASSERT_FATAL(sys != NULL);
	CU_ASSERT_FATAL(slv_select_solver(sys,qrslv_index));
	CU_ASSERT_FATAL(0 == slv_presolve(sys));
	slv_status_t status1;
	slv_get_status(sys, &status1);
	CU_ASSERT_FATAL(status1.ready_to_solve);
	slv_solve(sys);
	slv_get_status(sys, &status1);
	CU_ASSERT(status1.ok);
	if(sys)system_destroy(sys);
	system_free_reused_mem();
	name = CreateIdName(AddSymbol("self_test"));
	pe = Initialize(GetSimulationRoot(siminst),name,"sim1", ASCERR, WP_STOPONERR, NULL, NULL);
	CU_ASSERT(pe==Proc_all_ok);
	solver_destroy_engines();
	sim_destroy(siminst);
	Asc_CompilerDestroy();
}

static void test_pass1(void){
	load_solve_test("pass","pass1");
}

static void test_pass2(void){
	load_solve_test("pass","pass2");
}

static void test_pass3(void){
	load_solve_test("pass3","pass3");
}

static void test_pass5(void){
	load_solve_test("pass5","pass5");
}

static void test_pass6(void){
	load_solve_test("pass5","pass6");
}

static void test_pass7(void){
	load_solve_test("passmerge","pass7");
}

static void test_pass8(void){
	load_solve_test("passmerge","pass8");
}

static void test_pass9(void){
	load_solve_test("passmerge","pass9");
}

static void test_pass10(void){
	load_solve_test("passmerge","pass10");
}

static void test_pass11(void){
	load_solve_test("passmerge","pass11");
}

static void test_pass12(void){
	load_solve_test("passmerge","pass12");
}

/*
static void test_pass13(void){
	load_solve_test("passmerge","pass13");
}*/

static void test_pass14(void){
	load_solve_test("passmerge","pass14");
}

static void test_pass20(void){
	load_solve_test("passarray","pass20");
}

static void test_pass22(void){
	load_solve_test("passarray","pass22");
}

static void test_pass23(void){
	load_solve_test("passarray","pass23");
}

static void test_pass24(void){
	load_solve_test("passarray","pass24");
}

/* A three-output callback for bbox3. Exercise a failed value, a failed
 * Jacobian and a domain boundary without depending on a property package. */
static int value_calls, derivative_calls;
static int test_values(struct BBoxInterp *interp, int n, int m, double *x, double *y, double *jac){
	CU_ASSERT(interp->task == bb_func_eval && n == 3 && m == 3);
	++value_calls;
	if(x[0] < 0.0 || x[0] > 5e7 || x[2] > 0.0)return 1;
	y[0] = 1e9 + 2e-4*x[0];
	y[1] = x[1]*x[1];
	y[2] = x[0] == 7.0 ? NAN : 2*x[2];
	/* A value callback can also write to the supplied Jacobian. */
	memset(jac,0,n*m*sizeof(double));
	return 0;
}

static int test_derivatives(struct BBoxInterp *interp, int n, int m, double *x, double *y, double *jac){
	CU_ASSERT(interp->task == bb_deriv_eval && n == 3 && m == 3);
	++derivative_calls;
	y[1] = -1000; /* This must not change another row's cached value. */
	if(x[0] == 3.0)return 1;
	if(x[0] == 5e7){
		x[1] = -4; /* fallback must start with the cached inputs */
		return ASC_BBOX_DERIV_FD;
	}
	memset(jac,0,n*m*sizeof(double));
	jac[0] = 2e-4;
	jac[4] = 2*x[1];
	jac[8] = x[0] == 4.0 ? NAN : 2.0;
	return 0;
}

static void test_cache_retry(void){
	struct Instance *sim = load_model("bbox3",0);
	CU_ASSERT_PTR_NOT_NULL_FATAL(sim);
	struct Instance *root = GetSimulationRoot(sim);
	struct Instance *xs = ChildByChar(root,AddSymbol("x"));
	struct Instance *ys = ChildByChar(root,AddSymbol("y"));
	struct Instance *x = InstanceChild(xs,1), *y = InstanceChild(ys,2);
	struct Instance *r1 = RelationsForAtom(InstanceChild(ys,1),1);
	struct Instance *r2 = RelationsForAtom(y,1);
	const struct relation *rel = GetInstanceRelationOnly(r1);
	struct BlackBoxCache *cache = RelationBlackBoxCache(rel);
	CU_ASSERT_FATAL(cache && cache->inputsLen == 3 && cache->outputsLen == 3 && NumberVariables(rel) == 4);
	struct ExternalFunc *saved = cache->efunc;
	struct ExternalFunc local = *saved;
	local.u.black.value = test_values;
	local.u.black.deriv = test_derivatives;
	cache->efunc = &local;
	value_calls = derivative_calls = 0;
	SetRealAtomValue(x,2.0,0);
	SetRealAtomValue(InstanceChild(xs,2),4.0,0);
	SetRealAtomValue(InstanceChild(xs,3),0,0);
	SetRealAtomValue(InstanceChild(ys,1),1e9,0);
	SetRealAtomValue(y,20.0,0);
	double res, grad[4], forward[4];
	CU_ASSERT_EQUAL(RelationCalcResidGrad(r1,&res,forward),0);
	CU_ASSERT_EQUAL(RelationCalcResidGradRev(r1,&res,grad),0);
	for(int i = 0; i < 4; ++i){
		CU_ASSERT_EQUAL(grad[i],forward[i]);
		CU_ASSERT_EQUAL(grad[i],RelationVariable(rel,i+1) == x ? -2e-4 :
			RelationVariable(rel,i+1) == InstanceChild(ys,1) ? 1.0 : 0.0);
	}
	CU_ASSERT_EQUAL(RelationCalcResidGradRevSafe(r2,&res,grad),safe_ok);
	CU_ASSERT_EQUAL(res,4.0);
	SetRealAtomValue(y,21.0,0);
	CU_ASSERT_EQUAL(RelationCalcResidGradRevSafe(r2,&res,grad),safe_ok);
	CU_ASSERT_EQUAL(res,5.0);
	CU_ASSERT_EQUAL(value_calls,1);
	CU_ASSERT_EQUAL(derivative_calls,1);

	/* Errors and nonfinite outputs in any row invalidate the entire call. */
	for(int k = 0; k < 2; ++k){
		SetRealAtomValue(x,k ? 7.0 : -1.0,0);
		CU_ASSERT_NOT_EQUAL(RelationCalcResidGradRev(r1,&res,grad),0);
		CU_ASSERT_EQUAL(RelationCalcResidGradRevSafe(r2,&res,grad),safe_problem);
	}
	CU_ASSERT_EQUAL(value_calls,5);
	CU_ASSERT_EQUAL(derivative_calls,1);
	for(int k = 0; k < 2; ++k){
		SetRealAtomValue(x,k ? 4.0 : 3.0,0);
		CU_ASSERT_EQUAL(RelationCalcResidGradRevSafe(r1,&res,grad),safe_problem);
		CU_ASSERT_NOT_EQUAL(RelationCalcResidGradRev(r2,&res,grad),0);
		CU_ASSERT_EQUAL(res,5.0);
	}
	CU_ASSERT_EQUAL(value_calls,7);
	CU_ASSERT_EQUAL(derivative_calls,5);

	/* Exercise the numerical fallback at a hidden domain boundary (x[1]),
	 * a small input scale (x[2]) and a declared upper bound (x[3]). */
	SetRealAtomValue(x,5e7,0);
	SetRealAtomValue(InstanceChild(xs,2),1e-5,0);
	SetRealAtomValue(ChildByChar(InstanceChild(xs,2),AddSymbol("nominal")),1e-5,0);
	SetRealAtomValue(ChildByChar(InstanceChild(xs,3),AddSymbol("upper_bound")),0,0);
	value_calls = 0;
	CU_ASSERT_EQUAL(RelationCalcResidGradRevSafe(r1,&res,grad),safe_ok);
	CU_ASSERT_DOUBLE_EQUAL(cache->jacobian[0],2e-4,1e-9);
	CU_ASSERT_DOUBLE_EQUAL(cache->jacobian[4],2e-5,2e-11);
	CU_ASSERT_DOUBLE_EQUAL(cache->jacobian[8],2.0,1e-12);
	CU_ASSERT_EQUAL(value_calls,5);
	CU_ASSERT_EQUAL(RelationCalcResidGradRev(r2,&res,grad),0);
	CU_ASSERT_EQUAL(value_calls,5);

	CU_ASSERT_EQUAL(derivative_calls,6);
	/* The lower bound now rules out the only usable direction. */
	local.u.black.deriv = NULL;
	SetRealAtomValue(ChildByChar(x,AddSymbol("lower_bound")),5e7,0);
	SetRealAtomValue(InstanceChild(xs,2),2e-5,0);
	CU_ASSERT_EQUAL(RelationCalcResidGradRevSafe(r1,&res,grad),safe_problem);
	CU_ASSERT_EQUAL(cache->inputsJac[0],5e7);
	CU_ASSERT_EQUAL(cache->interp.task,bb_none);
	CU_ASSERT_NOT_EQUAL(RelationCalcResidGradRev(r1,&res,grad),0);
	SetRealAtomValue(ChildByChar(x,AddSymbol("lower_bound")),0,0);
	CU_ASSERT_EQUAL(RelationCalcResidGradRevSafe(r1,&res,grad),safe_ok);
	CU_ASSERT_DOUBLE_EQUAL(cache->jacobian[0],2e-4,1e-9);
	cache->efunc = saved;
	sim_destroy(sim);
	Asc_CompilerDestroy();
}

/**
   Test that blackbox cache is torn down properly after destroy.
*/
static void test_cache_teardown(void){
	int before = BlackBoxCacheAlive();
	// perform a full load, solve, and teardown of a blackbox model
	load_solve_test("pass","pass1");
	// after full teardown, cache count should be unchanged
	int after = BlackBoxCacheAlive();
	CONSOLE_DEBUG("BlackBoxCacheAlive before=%d after=%d", before, after);
	CU_ASSERT(before == after);
}


/*===========================================================================*/
/* Registration information */

/* the list of tests */

#define TESTS(T) \
	T(parsefail1) \
	T(parsefail2) \
	T(parsefail3) \
	T(parsefail4) \
	T(pass1) \
	T(pass2) \
	T(pass3) \
	T(pass5) \
	T(pass6) \
	T(pass7) \
	T(pass8) \
	T(pass9) \
	T(pass10) \
	T(pass11) \
	T(pass12) \
	T(pass14) \
	T(pass20) \
	T(pass22) \
	T(pass23) \
	T(pass24) \
	T(cache_retry) \
	T(cache_teardown)

REGISTER_TESTS_SIMPLE(compiler_blackbox, TESTS)
