/* Unit tests for relation compilation: simple equality */

#include <stdio.h>
#include <string.h>

#include <ascend/general/env.h>
#include <ascend/general/platform.h>
#include <ascend/utilities/ascEnvVar.h>
#include <ascend/utilities/error.h>

#include <ascend/compiler/ascCompiler.h>
#include <ascend/compiler/module.h>
#include <ascend/compiler/parser.h>
#include <ascend/compiler/symtab.h>
#include <ascend/compiler/simlist.h>
#include <ascend/compiler/instquery.h>
#include <ascend/compiler/parentchild.h>
#include <ascend/compiler/mathinst.h>
#include <ascend/compiler/atomvalue.h>
#include <ascend/compiler/relation.h>
#include <ascend/compiler/relation_util.h>
#include <ascend/compiler/relation_io.h>
#include <ascend/compiler/initialize.h>

#include <test/common.h>
#include <test/assertimpl.h>

//#define TEST_RELATION_DEBUG

#ifdef TEST_RELATION_DEBUG
# define MSG CONSOLE_DEBUG
#else
# define MSG(ARGS...) ((void)0)
#endif

static struct Instance *load_model_file(const char *path, const char *modname){
    int status;
    struct module_t *m;

    Asc_CompilerInit(1);
    Asc_PutEnv(ASC_ENV_LIBRARY "=models");
    m = Asc_OpenModule(path, &status);
    CU_ASSERT(status == 0);
    CU_ASSERT(m != NULL);

    CU_ASSERT(0 == zz_parse());
    struct Instance *sim = SimsCreateInstance(AddSymbol(modname),
                                              AddSymbol("sim1"),
                                              e_normal,
                                              NULL);
    CU_ASSERT_FATAL(sim != NULL);
    return sim;
}

static struct Instance *load_model(const char *modname){
    char path[256];
    snprintf(path, sizeof(path), "test/compiler/%s.a4c", modname);
    return load_model_file(path, modname);
}

static void test_simple_eq(void){
	struct Instance *sim = load_model("simple_eq");
	struct Instance *root = GetSimulationRoot(sim);
	struct Instance *eq1 = ChildByChar(root, AddSymbol("eq1"));
	CU_ASSERT_FATAL(eq1 != NULL);

	const struct relation *rel = GetInstanceRelationOnly(eq1);
	CU_ASSERT_FATAL(rel != NULL);

	/* operator, variable count */
	CU_ASSERT(RelationRelop(rel) == e_equal);
	CU_ASSERT(NumberVariables(rel) == 2);

	/* variables a, b */
	struct Instance *a_inst = ChildByChar(root, AddSymbol("a"));
	struct Instance *b_inst = ChildByChar(root, AddSymbol("b"));
	CU_ASSERT(RelationVariable(rel, 1) == a_inst);
	CU_ASSERT(RelationVariable(rel, 2) == b_inst);

	/* token lengths: LHS "2 a * 3 b * +" -> 7, RHS "7" -> 1 */
	CU_ASSERT(RelationLength(rel, 1) == 7);
	CU_ASSERT(RelationLength(rel, 0) == 1);

	/* inspect first few tokens on LHS */
	{
		const struct relation_term *t;
		t = RelationTerm(rel, 1, 1); /* 2 */
		CU_ASSERT(RelationTermType(t) == e_int);
		CU_ASSERT(I_TERM(t)->ivalue == 2);

		t = RelationTerm(rel, 2, 1); /* a */
		CU_ASSERT(RelationTermType(t) == e_var);
		CU_ASSERT(V_TERM(t)->varnum == 1);

		t = RelationTerm(rel, 3, 1); /* * */
		CU_ASSERT(RelationTermType(t) == e_times);
	}

	sim_destroy(sim);
	Asc_CompilerDestroy();
}

static void test_relation2(void){
	struct Instance *sim = load_model("relation2");
	struct Instance *root = GetSimulationRoot(sim);
	const char *eqn = "eq1";
	struct Instance *eq1 = ChildByChar(root, AddSymbol(eqn));
	CU_ASSERT_FATAL(eq1 != NULL);

	char *pf = WriteRelationPostfixString(eq1,root);
	MSG("Relation %s: %s",eqn,pf);
	ASC_FREE(pf);
	
	const struct relation *rel = GetInstanceRelationOnly(eq1);
	CU_ASSERT_FATAL(rel != NULL);

	/* operator, variable count */
	CU_ASSERT(RelationRelop(rel) == e_equal);

	MSG("num vars = %ld",NumberVariables(rel));
	CU_ASSERT(NumberVariables(rel) == 1);
	struct Instance *a_inst = ChildByChar(root, AddSymbol("a"));
	CU_ASSERT(RelationVariable(rel, 1) == a_inst);

	CU_ASSERT(RelationLength(rel, 1) == 1); // LHS
	CU_ASSERT(RelationLength(rel, 0) == 1); // RHS

	const struct relation_term *t;
	t = RelationTerm(rel, 1, 1); /* a */
	CU_ASSERT(RelationTermType(t) == e_var);
	CU_ASSERT(V_TERM(t)->varnum == 1);

	t = RelationTerm(rel, 1, 0); /* * */
	CU_ASSERT(RelationTermType(t) == e_int);
	CU_ASSERT(I_TERM(t)->ivalue == 5);

	sim_destroy(sim);
	Asc_CompilerDestroy();
}

static void test_relation3(void){
	struct Instance *sim = load_model("relation3");
	struct Instance *root = GetSimulationRoot(sim);
	const char *eqn = "eq1";
	struct Instance *eq1 = ChildByChar(root, AddSymbol(eqn));
	CU_ASSERT_FATAL(eq1 != NULL);

	char *pf = WriteRelationPostfixString(eq1,root);
	MSG("Relation %s: %s",eqn,pf);
	ASC_FREE(pf);
	
	const struct relation *rel = GetInstanceRelationOnly(eq1);
	CU_ASSERT_FATAL(rel != NULL);

	/* operator, variable count */
	CU_ASSERT(RelationRelop(rel) == e_equal);

	MSG("num vars = %ld",NumberVariables(rel));
	CU_ASSERT(NumberVariables(rel) == 4);
	struct Instance *S_inst = ChildByChar(root, AddSymbol("S"));
	CU_ASSERT(RelationVariable(rel, 1) == S_inst);
	CU_ASSERT(RelationLength(rel, 1) == 1); // S
	CU_ASSERT(RelationLength(rel, 0) == 5); // x1 x2 + x3 +

	// more testing

	sim_destroy(sim);
	Asc_CompilerDestroy();
}

static void test_relation4(void){
	struct Instance *sim = load_model("relation4");
	struct Instance *root = GetSimulationRoot(sim);
	const char *eqn = "eq1";
	struct Instance *eq1 = ChildByChar(root, AddSymbol(eqn));
	CU_ASSERT_FATAL(eq1 != NULL);

	char *pf = WriteRelationPostfixString(eq1,root);
	MSG("Relation %s: %s",eqn,pf);
	ASC_FREE(pf);
	
	const struct relation *rel = GetInstanceRelationOnly(eq1);
	CU_ASSERT_FATAL(rel != NULL);
	MSG("length of LHS = %ld, RHS = %ld",RelationLength(rel,1),RelationLength(rel,0));

	/* operator, variable count */
	CU_ASSERT(RelationRelop(rel) == e_equal);

	MSG("num vars = %ld",NumberVariables(rel));
	CU_ASSERT(NumberVariables(rel) == 4);
	struct Instance *S_inst = ChildByChar(root, AddSymbol("S"));
	CU_ASSERT(RelationVariable(rel, 1) == S_inst);
	CU_ASSERT(RelationLength(rel, 1) == 1); // LHS: S
	CU_ASSERT(RelationLength(rel, 0) == 5); // RHS: x1 x2 * x3 *

	// more testing

	sim_destroy(sim);
	Asc_CompilerDestroy();
}

static void test_hessian_vector(void){
	struct Instance *sim = load_model("relation4");
	struct Instance *eq = ChildByChar(GetSimulationRoot(sim),AddSymbol("eq1"));
	CU_ASSERT_PTR_NOT_NULL_FATAL(eq);
	const struct relation *r = GetInstanceRelationOnly(eq);
	CU_ASSERT_FATAL(r && NumberVariables(r) == 4);
	/* S - x1*x2*x3 has zero diagonal and mixed partials -x3, -x2, -x1. */
	const double point[] = {0.,2.,3.,5.};
	const double direction[] = {7.,2.,-1.,0.5};
	const double expected[] = {0.,3.5,-11.,-4.};
	const double zero[4] = {0};
	for(int i = 0; i < 4; ++i)SetRealAtomValue(RelationVariable(r,i+1),point[i],0);
	for(int safe = 0; safe < 2; ++safe){
		double residual, product[4];
		enum safe_err err = safe_ok;
		enum safe_err *status = safe ? &err : NULL;
		Element *tape = safe ? RelationEvaluateResidualGradientRevSafe(r,&residual,NULL,1,status)
			: RelationEvaluateResidualGradientRev(r,&residual,NULL,1);
		CU_ASSERT_PTR_NOT_NULL_FATAL(tape);
		CU_ASSERT_EQUAL(RelationEvaluateHessianVector(r,tape,direction,product,status),0);
		for(int i = 0; i < 4; ++i)CU_ASSERT_DOUBLE_EQUAL(product[i],expected[i],1e-12);
		/* A second seed must clear the previous directional derivatives. */
		CU_ASSERT_EQUAL(RelationEvaluateHessianVector(r,tape,zero,product,status),0);
		for(int i = 0; i < 4; ++i)CU_ASSERT_EQUAL(product[i],0.);
		CU_ASSERT_EQUAL(err,safe_ok);
		CU_ASSERT_NOT_EQUAL(RelationEvaluateHessianVector(r,tape,NULL,product,status),0);
		CU_ASSERT_NOT_EQUAL(RelationEvaluateHessianVector(r,NULL,direction,product,status),0);
		RelationFreeADTape(tape);
	}
	sim_destroy(sim);
	Asc_CompilerDestroy();
}

static void test_safe_trig_ad(void){
	/* For y = f(x) the residual is y - f(x). Its gradient is (1, -f')
	   and the only nonzero Hessian entry is -f'' in the x direction. */
	const double a = sqrt(3.), h = log(3.);
	const struct {
		const char *equation;
		double x, value, d1, d2;
	} cases[] = {
		{"sinEqn",     -F_PI/6, -0.5,       a/2,       0.5},
		{"cosEqn",      F_PI/6,  a/2,      -0.5,      -a/2},
		{"tanEqn",     -F_PI/4, -1.,        2.,       -4.},
		{"arcsinEqn",    0.5,    F_PI/6,    2/a,       4/(3*a)},
		{"arccosEqn",   -0.5,    2*F_PI/3, -2/a,       4/(3*a)},
		{"arctanEqn",   -0.5,   -atan(0.5), 4./5,     16./25},
		{"sinhEqn",      h,      4./3,      5./3,      4./3},
		{"coshEqn",     -h,      5./3,     -4./3,      5./3},
		{"tanhEqn",      h,      4./5,      9./25,   -72./125},
		{"arcsinhEqn",  -4./3,  -h,         3./5,     36./125},
		{"arccoshEqn",   5./3,   h,         3./4,    -45./64},
		{"arctanhEqn",  -0.5,   -h/2,       4./3,    -16./9}
	};
	struct Instance *sim = load_model_file("test/testTrig.a4c", "testTrig");
	struct Instance *root = GetSimulationRoot(sim);
	/* With variables ordered (y, x), this direction gives H*v = (0, 3*f'').
	   The unequal components expose a swapped index or a missing sign. */
	const double direction[] = {2., -3.};
	for(size_t i = 0; i < sizeof(cases)/sizeof(*cases); ++i){
		struct Instance *eq = ChildByChar(root, AddSymbol(cases[i].equation));
		CU_ASSERT_PTR_NOT_NULL_FATAL(eq);
		const struct relation *r = GetInstanceRelationOnly(eq);
		CU_ASSERT_FATAL(r && NumberVariables(r) == 2);
		SetRealAtomValue(RelationVariable(r,1),0.,0);
		SetRealAtomValue(RelationVariable(r,2),cases[i].x,0);

		double residual, grad[2], row[2], product[2];
		CU_ASSERT_EQUAL(RelationCalcResidGradSafe(eq,&residual,grad),safe_ok);
		CU_ASSERT_DOUBLE_EQUAL(residual,-cases[i].value,1e-12);
		CU_ASSERT_EQUAL(grad[0],1.);
		CU_ASSERT_DOUBLE_EQUAL(grad[1],-cases[i].d1,1e-12);
		CU_ASSERT_EQUAL(RelationCalcSecondDerivSafe(eq,row,1),safe_ok);
		CU_ASSERT_EQUAL(row[0],0.);
		CU_ASSERT_DOUBLE_EQUAL(row[1],-cases[i].d2,1e-12);

		for(int safe = 0; safe < 2; ++safe){
			enum safe_err err = safe_ok;
			Element *tape = safe ? RelationEvaluateResidualGradientRevSafe(r,&residual,grad,1,&err)
				: RelationEvaluateResidualGradientRev(r,&residual,grad,1);
			CU_ASSERT_PTR_NOT_NULL_FATAL(tape);
			CU_ASSERT_EQUAL(err,safe_ok);
			CU_ASSERT_DOUBLE_EQUAL(residual,-cases[i].value,1e-12);
			CU_ASSERT_EQUAL(grad[0],1.);
			CU_ASSERT_DOUBLE_EQUAL(grad[1],-cases[i].d1,1e-12);
			CU_ASSERT_EQUAL(RelationEvaluateHessianVector(r,tape,direction,product,safe ? &err : NULL),0);
			CU_ASSERT_EQUAL(err,safe_ok);
			CU_ASSERT_EQUAL(product[0],0.);
			CU_ASSERT_DOUBLE_EQUAL(product[1],-direction[1]*cases[i].d2,1e-12);
			RelationFreeADTape(tape);
		}
	}
	sim_destroy(sim);
	Asc_CompilerDestroy();
}

static void test_relation5(void){
	struct Instance *sim = load_model("relation5");
	struct Instance *root = GetSimulationRoot(sim);
	
	{
		const char *eqnv[] = {"eq1","eq2","eq3","eq4"};
		const int rvalv[] = {2,1,0,0};
		for(int i=0; i< 4; ++i){ // FIXME add test for eq10
			const char *eqni = eqnv[i];
			struct Instance *eqi = ChildByChar(root, AddSymbol(eqni));
			CU_ASSERT_FATAL(eqi != NULL);
			char *pf = WriteRelationPostfixString(eqi,root);
			MSG("%s: %s",eqni,pf);
			ASC_FREE(pf);
			const struct relation *rel = GetInstanceRelationOnly(eqi);
			CU_ASSERT_FATAL(rel != NULL);
			MSG("%s: length of LHS = %ld, RHS = %ld",eqni, RelationLength(rel,1),RelationLength(rel,0));

			/* operator, variable count */
			CU_ASSERT(RelationRelop(rel) == e_equal);

			MSG("num vars = %ld",NumberVariables(rel));
			CU_ASSERT(NumberVariables(rel) == 1);

			//struct Instance *S_inst = ChildByChar(root, AddSymbol("S"));
			//CU_ASSERT(RelationVariable(rel, 1) == S_inst);
			CU_ASSERT(RelationLength(rel, 1) == 1); // LHS: x[i] where i is whatever
			CU_ASSERT(RelationLength(rel, 0) == 1); // RHS: value

			const struct relation_term *t = RelationTerm(rel, 1, 0);
			MSG("%s: RHS term type = %d",eqni,RelationTermType(t));
			CU_ASSERT(RelationTermType(t) == e_int);
			CU_ASSERT(I_TERM(t)->ivalue == rvalv[i]);
		}
	}
	
	{
		const char *eqnv[] = {"eq5","eq6","eq7","eq8","eq9","eq10","eq11","eq12","eq13"};
		const double rvalv[] = {0,0,0,0,0,F_PI_HALF,0,sinh(-710.),cosh(710.)};
		for(size_t i=0; i<sizeof(eqnv)/sizeof(*eqnv); ++i){
			const char *eqni = eqnv[i];
			struct Instance *eqi = ChildByChar(root, AddSymbol(eqni));
			CU_ASSERT_FATAL(eqi != NULL);
			char *pf = WriteRelationPostfixString(eqi,root);
			MSG("%s: %s",eqni,pf);
			ASC_FREE(pf);
			const struct relation *rel = GetInstanceRelationOnly(eqi);
			CU_ASSERT_FATAL(rel != NULL);
			MSG("%s: length of LHS = %ld, RHS = %ld",eqni, RelationLength(rel,1),RelationLength(rel,0));

			/* operator, variable count */
			CU_ASSERT(RelationRelop(rel) == e_equal);

			MSG("num vars = %ld",NumberVariables(rel));
			CU_ASSERT(NumberVariables(rel) == 1);

			//struct Instance *S_inst = ChildByChar(root, AddSymbol("S"));
			//CU_ASSERT(RelationVariable(rel, 1) == S_inst);
			CU_ASSERT(RelationLength(rel, 1) == 1); // LHS: x[i] where i is whatever
			CU_ASSERT(RelationLength(rel, 0) == 1); // RHS: value

			const struct relation_term *t = RelationTerm(rel, 1, 0);
			MSG("%s: RHS term type = %d",eqni,RelationTermType(t));
			CU_ASSERT(RelationTermType(t) == e_real);
			CU_ASSERT_DOUBLE_EQUAL(R_TERM(t)->value,rvalv[i],1e-14*fabs(rvalv[i]));
		}
	}

	sim_destroy(sim);
	Asc_CompilerDestroy();
}

static void test_relation_sum_var(void){
	struct Instance *sim = load_model("relation_sum_var");
	struct Instance *root = GetSimulationRoot(sim);
	struct Instance *eq1 = ChildByChar(root, AddSymbol("eq1"));
	struct Instance *z_inst = ChildByChar(root, AddSymbol("z"));
	struct Instance *x_inst = ChildByChar(root, AddSymbol("x"));
	const struct relation *rel = NULL;
	unsigned long nvars, i;
	int saw_z = 0, saw_x1 = 0, saw_x2 = 0;

	CU_ASSERT_FATAL(eq1 != NULL);
	CU_ASSERT_FATAL(z_inst != NULL);
	CU_ASSERT_FATAL(x_inst != NULL);

	rel = GetInstanceRelationOnly(eq1);
	CU_ASSERT_FATAL(rel != NULL);

	nvars = NumberVariables(rel);
	CU_ASSERT(nvars == 3);
	for(i = 1; i <= nvars; ++i){
		struct Instance *vi = RelationVariable(rel,i);
		if(vi == z_inst){
			saw_z = 1;
		}else if(vi == InstanceChild(x_inst,1)){
			saw_x1 = 1;
		}else if(vi == InstanceChild(x_inst,2)){
			saw_x2 = 1;
		}
	}
	CU_ASSERT(saw_z);
	CU_ASSERT(saw_x1);
	CU_ASSERT(saw_x2);

	sim_destroy(sim);
	Asc_CompilerDestroy();
}

#define TESTS(T) \
	    T(simple_eq) \
	    T(relation2) \
	    T(relation3) \
	    T(relation4) \
	    T(hessian_vector) \
	    T(safe_trig_ad) \
	    T(relation5) \
	    T(relation_sum_var)

REGISTER_TESTS_SIMPLE(compiler_relation, TESTS)
