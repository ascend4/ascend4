#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <ascend/general/ascMalloc.h>
#include <ascend/general/env.h>
#include <ascend/general/list.h>
#include <ascend/general/ltmatrix.h>
#include <ascend/general/ospath.h>
#include <ascend/general/platform.h>
#include <ascend/utilities/ascEnvVar.h>
#include <ascend/utilities/error.h>

#include <ascend/compiler/ascCompiler.h>
#include <ascend/compiler/derivinst.h>
#include <ascend/compiler/atomvalue.h>
#include <ascend/compiler/exprs.h>
#include <ascend/compiler/functype.h>
#include <ascend/compiler/initialize.h>
#include <ascend/compiler/instance_io.h>
#include <ascend/compiler/instquery.h>
#include <ascend/compiler/library.h>
#include <ascend/compiler/mathinst.h>
#include <ascend/compiler/module.h>
#include <ascend/compiler/name.h>
#include <ascend/compiler/packages.h>
#include <ascend/compiler/parentchild.h>
#include <ascend/compiler/parser.h>
#include <ascend/compiler/qlfdid.h>
#include <ascend/compiler/relation_io.h>
#include <ascend/compiler/relation_util.h>
#include <ascend/compiler/reverse_ad.h>
#include <ascend/compiler/safe.h>
#include <ascend/compiler/simlist.h>
#include <ascend/compiler/slvreq.h>
#include <ascend/compiler/symtab.h>
#include <ascend/compiler/visitinst.h>
#include <ascend/compiler/watchpt.h>

#include <ascend/integrator/integrator.h>
#include <ascend/solver/solver.h>
#include <ascend/system/slv_client.h>
#include <ascend/system/bnd.h>
#include <ascend/system/slv_param.h>
#include <ascend/system/slv_server.h>
#include <ascend/system/slv_stdcalls.h>
#include <ascend/system/system.h>

#include <test/common.h>
#include <test/test_globals.h>

#ifndef PI
# define PI 3.14159265358979
#endif

typedef struct IdaTestSystemStruct{
	struct Instance *siminst;
	slv_system_t sys;
	IntegratorSystem *integ;
} IdaTestSystem;

typedef struct IdaMethodHooksStruct{
	int solver_selected;
	int integrator_selected;
} IdaMethodHooks;

static void ida_maybe_dump_precheck_dae_report(const char *type_name);

static int ida_hook_set_solver(const char *solvername, void *user_data){
	IdaMethodHooks *hooks = (IdaMethodHooks *)user_data;
	if(slv_lookup_client(solvername) == -1){
		return SLVREQ_UNKNOWN_SOLVER;
	}
	hooks->solver_selected = 1;
	return 0;
}

static int ida_hook_set_integrator(const char *integratorname, void *user_data){
	IdaMethodHooks *hooks = (IdaMethodHooks *)user_data;
	/*
		For these C-side METHOD tests, INTEGRATOR just records user intent.
		The real engine availability check happens later via integrator_set_engine().
		Doing eager discovery here makes on_load sensitive to plugin/DLL search-path
		quirks, which is not what these tests are exercising.
	*/
	if(0 == strcmp(integratorname, "IDA") || 0 == strcmp(integratorname, "LSODE")){
		hooks->integrator_selected = 1;
		return 0;
	}
	return SLVREQ_UNKNOWN_INTEGRATOR;
}

static int ida_hook_set_option(const char *optionname, struct value_t *val, void *user_data){
	IdaMethodHooks *hooks = (IdaMethodHooks *)user_data;
	(void)optionname;
	(void)val;
	if(hooks->integrator_selected || hooks->solver_selected){
		return 0;
	}
	return SLVREQ_OPTIONS_UNAVAILABLE;
}

static int ida_hook_do_solve(struct Instance *instance, void *user_data){
	IdaMethodHooks *hooks = (IdaMethodHooks *)user_data;
	(void)instance;
	if(!hooks->solver_selected){
		return SLVREQ_NO_SOLVER_SELECTED;
	}
	return 0;
}

static int ida_hook_do_observe(const SlvReqObserveRequest *request, void *user_data){
	(void)request;
	(void)user_data;
	return 0;
}

static int ida_hook_do_study(const SlvReqStudyRequest *request, void *user_data){
	(void)request;
	(void)user_data;
	return 0;
}

static int ida_hook_do_integrate(const SlvReqIntegrateRequest *request, void *user_data){
	IdaMethodHooks *hooks = (IdaMethodHooks *)user_data;
	(void)request;
	if(!hooks->integrator_selected){
		return SLVREQ_NO_INTEGRATOR_SELECTED;
	}
	return 0;
}

static int ida_hook_delete_system(void *user_data){
	(void)user_data;
	return 0;
}

static void ida_assign_method_hooks(struct Instance *siminst, IdaMethodHooks *hookstate){
	SlvReqHooks hooks = {
		.set_solver_fn = &ida_hook_set_solver,
		.set_integrator_fn = &ida_hook_set_integrator,
		.set_option_fn = &ida_hook_set_option,
		.do_solve_fn = &ida_hook_do_solve,
		.do_observe_fn = &ida_hook_do_observe,
		.do_study_fn = &ida_hook_do_study,
		.do_integrate_fn = &ida_hook_do_integrate,
		.delete_system_fn = &ida_hook_delete_system,
		.user_data = hookstate
	};
	slvreq_assign_hooks(siminst, &hooks);
}

static int test_ida_reporter_init(struct IntegratorSystemStruct *integ) {
	(void)integ;
	return 0;
}

static int test_ida_reporter_write(struct IntegratorSystemStruct *integ) {
	(void)integ;
	return 0;
}

static int test_ida_reporter_writeobs(struct IntegratorSystemStruct *integ) {
	(void)integ;
	return 0;
}

static int test_ida_reporter_close(struct IntegratorSystemStruct *integ) {
	(void)integ;
	return 0;
}

static IntegratorReporter test_ida_reporter = {
	test_ida_reporter_init,
	test_ida_reporter_write,
	test_ida_reporter_writeobs,
	test_ida_reporter_close
};

typedef struct IdaErrorCaptureStruct{
	int error_count;
	char all_error_msgs[4096];
} IdaErrorCapture;

static IdaErrorCapture g_ida_error_capture;

static void ida_error_capture_reset(void){
	memset(&g_ida_error_capture, 0, sizeof(g_ida_error_capture));
}

static int ida_error_capture_cb(ERROR_REPORTER_CALLBACK_ARGS){
	char msg[512];
	va_list args_copy;
	int wrote_default;

	va_copy(args_copy, args);
	vsnprintf(msg, sizeof(msg), fmt, args_copy);
	va_end(args_copy);

	if(sev & ASC_ERR_ERR){
		size_t used = strlen(g_ida_error_capture.all_error_msgs);
		g_ida_error_capture.error_count++;
		if(used + 2 < sizeof(g_ida_error_capture.all_error_msgs)){
			if(used > 0){
				snprintf(
					g_ida_error_capture.all_error_msgs + used,
					sizeof(g_ida_error_capture.all_error_msgs) - used,
					"\n"
				);
				used = strlen(g_ida_error_capture.all_error_msgs);
			}
			snprintf(
				g_ida_error_capture.all_error_msgs + used,
				sizeof(g_ida_error_capture.all_error_msgs) - used,
				"%s",
				msg
			);
		}
	}

	va_copy(args_copy, args);
	wrote_default = error_reporter_default_callback(sev, filename, line, funcname, fmt, args_copy);
	va_end(args_copy);
	return wrote_default;
}

static int ida_find_param(const slv_parameters_t *params, const char *name){
	unsigned long i;
	for(i = 0; i < params->num_parms; ++i){
		if(params->parms[i].name != NULL && 0 == strcmp(params->parms[i].name, name)){
			return (int)i;
		}
	}
	return -1;
}

static void ida_set_char_option(IntegratorSystem *integ, const char *name, const char *value){
	slv_parameters_t params;
	int idx;

	CU_ASSERT_FATAL(0 == integrator_params_get(integ, &params));
	idx = ida_find_param(&params, name);
	CU_ASSERT_FATAL(idx >= 0);
	slv_set_char_parameter(&(SLV_PARAM_CHAR(&params, idx)), value);
	CU_ASSERT_FATAL(0 == integrator_params_set(integ, &params));
}

static SampleList *ida_create_samplelist(double start, double end, int num_steps){
	dim_type d;
	SampleList *samplelist;
	double value, inc;
	int i;

	SetDimFraction(d, D_TIME, CreateFraction(1,1));
	samplelist = samplelist_new(num_steps + 1, &d);
	value = start;
	inc = (end - start) / num_steps;
	for(i = 0; i <= num_steps; ++i){
		samplelist_set(samplelist, i, value);
		value += inc;
	}
	return samplelist;
}

static void ida_cleanup(IdaTestSystem *testsys){
	slv_system_t sys = NULL;
	if(testsys->integ != NULL){
		sys = testsys->integ->system;
		integrator_free(testsys->integ);
		testsys->integ = NULL;
	}else{
		sys = testsys->sys;
	}
	if(sys != NULL){
		system_destroy(sys);
	}
	if(testsys->sys != NULL && testsys->sys != sys){
		system_destroy(testsys->sys);
	}
	testsys->sys = NULL;
	system_free_reused_mem();
	solver_destroy_engines();
	integrator_free_engines();
	if(testsys->siminst != NULL){
		sim_destroy(testsys->siminst);
		testsys->siminst = NULL;
	}
	Asc_CompilerDestroy();
}

static int ida_run_method(struct Instance *root, const char *method){
	struct Name *name = CreateIdName(AddSymbol(method));
	return Initialize(root, name, "sim1", ASCERR, WP_STOPONERR, NULL, NULL);
}

static int ida_test_load(const char *module_path, const char *type_name, int need_lrslv, IdaTestSystem *testsys){
	int status;
	struct Instance *root;
	IdaMethodHooks hookstate;

	memset(testsys, 0, sizeof(*testsys));
	memset(&hookstate, 0, sizeof(hookstate));

	Asc_CompilerInit(1);
	Asc_PutEnv(ASC_ENV_LIBRARY "=models");
	Asc_PutEnv(ASC_ENV_SOLVERS "=solvers/ida" OSPATH_DIV "solvers/lrslv" OSPATH_DIV "solvers/lsode" OSPATH_DIV "solvers/qrslv");

	if(need_lrslv && 0 != package_load("lrslv", NULL)){
		ida_cleanup(testsys);
		CONSOLE_DEBUG("Skipping IDA test: lrslv not available");
		return 1;
	}

	Asc_OpenModule(module_path, &status);
	CU_ASSERT_FATAL(status == 0);
	CU_ASSERT_FATAL(0 == zz_parse());
	CU_ASSERT_FATAL(FindType(AddSymbol(type_name)) != NULL);

	testsys->siminst = SimsCreateInstance(AddSymbol(type_name), AddSymbol("sim1"), e_normal, NULL);
	CU_ASSERT_FATAL(testsys->siminst != NULL);
	ida_assign_method_hooks(testsys->siminst, &hookstate);
	root = GetSimulationRoot(testsys->siminst);
	CU_ASSERT_FATAL(root != NULL);

	CU_ASSERT_FATAL(Proc_all_ok == ida_run_method(root, "on_load"));

	testsys->sys = system_build(root);
	CU_ASSERT_FATAL(testsys->sys != NULL);

	testsys->integ = integrator_new(testsys->sys, root);
	CU_ASSERT_FATAL(testsys->integ != NULL);
	testsys->sys = NULL;

	if(0 != integrator_set_engine(testsys->integ, "IDA")){
		ida_cleanup(testsys);
		CONSOLE_DEBUG("Skipping IDA test: integrator not available");
		return 1;
	}

	/* Exercise the default unless a backend is explicitly requested. */
	const char *linsolver = getenv("ASC_TEST_IDA_LINSOLVER");
	CU_ASSERT_STRING_EQUAL(SLV_PARAM_CHAR(&testsys->integ->params,
		ida_find_param(&testsys->integ->params, "linsolver")), "AUTO");
	if(linsolver) ida_set_char_option(testsys->integ, "linsolver", linsolver);
	ida_set_char_option(testsys->integ, "prec", "NONE");
	return 0;
}

static void ida_expect_system_build_failure(const char *module_path, const char *type_name, int need_lrslv){
	IdaTestSystem testsys;
	int status;
	struct Instance *root;
	IdaMethodHooks hookstate;

	memset(&testsys, 0, sizeof(testsys));
	memset(&hookstate, 0, sizeof(hookstate));

	Asc_CompilerInit(1);
	Asc_PutEnv(ASC_ENV_LIBRARY "=models");
	Asc_PutEnv(ASC_ENV_SOLVERS "=solvers/ida" OSPATH_DIV "solvers/lrslv" OSPATH_DIV "solvers/lsode" OSPATH_DIV "solvers/qrslv");

	if(need_lrslv && 0 != package_load("lrslv", NULL)){
		ida_cleanup(&testsys);
		CONSOLE_DEBUG("Skipping IDA test: lrslv not available");
		return;
	}

	Asc_OpenModule(module_path, &status);
	CU_ASSERT_FATAL(status == 0);
	CU_ASSERT_FATAL(0 == zz_parse());
	CU_ASSERT_FATAL(FindType(AddSymbol(type_name)) != NULL);

	testsys.siminst = SimsCreateInstance(AddSymbol(type_name), AddSymbol("sim1"), e_normal, NULL);
	CU_ASSERT_FATAL(testsys.siminst != NULL);
	ida_assign_method_hooks(testsys.siminst, &hookstate);
	root = GetSimulationRoot(testsys.siminst);
	CU_ASSERT_FATAL(root != NULL);
	CU_ASSERT_FATAL(Proc_all_ok == ida_run_method(root, "on_load"));
	ida_maybe_dump_precheck_dae_report(type_name);

	testsys.sys = system_build(root);
	CU_TEST(testsys.sys == NULL);

	ida_cleanup(&testsys);
}

static void ida_expect_instantiation_error(const char *module_path, const char *type_name, int need_lrslv){
	IdaTestSystem testsys;
	int status;
	int has_error;

	memset(&testsys, 0, sizeof(testsys));

	Asc_CompilerInit(1);
	Asc_PutEnv(ASC_ENV_LIBRARY "=models");
	Asc_PutEnv(ASC_ENV_SOLVERS "=solvers/ida" OSPATH_DIV "solvers/lrslv" OSPATH_DIV "solvers/lsode" OSPATH_DIV "solvers/qrslv");

	if(need_lrslv && 0 != package_load("lrslv", NULL)){
		ida_cleanup(&testsys);
		CONSOLE_DEBUG("Skipping IDA test: lrslv not available");
		return;
	}

	Asc_OpenModule(module_path, &status);
	CU_ASSERT_FATAL(status == 0);
	CU_ASSERT_FATAL(0 == zz_parse());
	CU_ASSERT_FATAL(FindType(AddSymbol(type_name)) != NULL);

	error_reporter_tree_start();
	testsys.siminst = SimsCreateInstance(AddSymbol(type_name), AddSymbol("sim1"), e_normal, NULL);
	has_error = error_reporter_tree_has_error();
	error_reporter_tree_end();
	CU_ASSERT(has_error);

	ida_cleanup(&testsys);
}

static void ida_expect_system_build_error(const char *module_path, const char *type_name, int need_lrslv){
	IdaTestSystem testsys;
	int has_error;

	if(ida_test_load(module_path, type_name, need_lrslv, &testsys)){
		return;
	}

	error_reporter_tree_start();
	testsys.sys = system_build(GetSimulationRoot(testsys.siminst));
	has_error = error_reporter_tree_has_error();
	error_reporter_tree_end();
	CU_ASSERT(has_error);

	ida_cleanup(&testsys);
}

static void ida_configure_runtime(IntegratorSystem *integ, double start, double end, int num_steps){
	SampleList *samplelist = ida_create_samplelist(start, end, num_steps);
	integrator_set_reporter(integ, &test_ida_reporter);
	integrator_set_minstep(integ, 1e-4);
	integrator_set_maxstep(integ, 0.5);
	integrator_set_stepzero(integ, 1e-3);
	integrator_set_maxsubsteps(integ, 1000);
	integrator_set_samples(integ, samplelist);
}

static void ida_free_runtime(IntegratorSystem *integ){
	SampleList *samplelist = integ->samples;
	if(samplelist != NULL){
		samplelist_free(samplelist);
		integrator_set_samples(integ, NULL);
	}
}

static struct Instance *ida_child(struct Instance *root, const char *name){
	struct Instance *child = ChildByChar(root, AddSymbol(name));
	CU_ASSERT_FATAL(child != NULL);
	return child;
}

static struct Instance *ida_array_child(struct Instance *array, unsigned long index){
	struct Instance *child = InstanceChild(array, index);
	CU_ASSERT_FATAL(child != NULL);
	return child;
}

static char *ida_capture_stream(FILE *fp){
	long len;
	char *buf;

	CU_ASSERT_FATAL(0 == fflush(fp));
	CU_ASSERT_FATAL(0 == fseek(fp, 0, SEEK_END));
	len = ftell(fp);
	CU_ASSERT_FATAL(len >= 0);
	buf = malloc((size_t)len + 1);
	CU_ASSERT_FATAL(buf != NULL);
	CU_ASSERT_FATAL(0 == fseek(fp, 0, SEEK_SET));
	if(len > 0){
		CU_ASSERT_FATAL((size_t)len == fread(buf, 1, (size_t)len, fp));
	}
	buf[len] = '\0';
	CU_ASSERT_FATAL(0 == fclose(fp));
	CU_ASSERT_FATAL(buf != NULL);
	return buf;
}

static char *ida_capture_pantelides_report(slv_system_t sys){
	FILE *fp;

	fp = tmpfile();
	CU_ASSERT_FATAL(fp != NULL);
	CU_ASSERT_FATAL(0 == integrator_pantelides_advisory(sys, fp));
	return ida_capture_stream(fp);
}

static char *ida_capture_precheck_dae_report(struct Instance *root){
	FILE *fp;

	CU_ASSERT_FATAL(root != NULL);
	fp = tmpfile();
	CU_ASSERT_FATAL(fp != NULL);
	CU_ASSERT_FATAL(0 == system_debug_precheck_dae(root, fp));
	return ida_capture_stream(fp);
}

static void ida_maybe_dump_precheck_dae_report(const char *type_name){
	const char *opt;
	char *report;
	struct Instance *root;
	struct Instance *siminst;

	opt = getenv("ASC_IDA_DUMP_PRECHECK");
	if(opt == NULL || opt[0] == '\0' || (opt[0] == '0' && opt[1] == '\0')){
		return;
	}

	siminst = SimsCreateInstance(AddSymbol(type_name), AddSymbol("sim_precheck"), e_normal, NULL);
	CU_ASSERT_FATAL(siminst != NULL);
	root = GetSimulationRoot(siminst);
	CU_ASSERT_FATAL(root != NULL);
	CU_ASSERT_FATAL(Proc_all_ok == ida_run_method(root, "on_load"));
	report = ida_capture_precheck_dae_report(root);
	CU_ASSERT_FATAL(report != NULL);
	fprintf(stderr, "\n==== PRECHECK DAE REPORT: %s ====\n%s\n", type_name, report);
	free(report);
	sim_destroy(siminst);
}

static void test_shm(){
	IdaTestSystem testsys;
	struct Instance *root, *ix, *iv;

	if(ida_test_load("test/ida/shm.a4c", "shm", 0, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, PI, 40);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	ix = ida_child(root, "x");
	iv = ida_child(root, "v");
	CU_TEST(fabs(RealAtomValue(ix) + 10.0) < 3e-3);
	CU_TEST(fabs(RealAtomValue(iv)) < 4e-4);

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_boundary(){
	IdaTestSystem testsys;
	struct Instance *root, *iy, *iv;
	slv_parameters_t params;
	int idx;
	double y, v;

	if(ida_test_load("test/ida/leon/bouncingball.a4c", "bouncingball", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_params_get(testsys.integ, &params));
	idx = ida_find_param(&params, "rtol");
	CU_ASSERT_FATAL(idx >= 0);
	SLV_PARAM_REAL(&params, idx) = 1e-9;
	idx = ida_find_param(&params, "atolvect");
	CU_ASSERT_FATAL(idx >= 0);
	SLV_PARAM_BOOL(&params, idx) = FALSE;
	idx = ida_find_param(&params, "atol");
	CU_ASSERT_FATAL(idx >= 0);
	SLV_PARAM_REAL(&params, idx) = 1e-10;
	CU_ASSERT_FATAL(0 == integrator_params_set(testsys.integ, &params));
	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 30.0, 120);
	integrator_set_stepzero(testsys.integ, 0);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	iy = ida_child(root, "y");
	iv = ida_child(root, "v");
	y = RealAtomValue(iy);
	v = RealAtomValue(iv);

	/* Exact free-flight parabolas joined to the damped contact oscillator
	 * (decay 0.5/s, frequency sqrt(99.75)/s) give this state at 30 s.
	 * The ball is still bouncing: the old equilibrium assertion passed
	 * only because the boundary bug left the contact branch active. */
	fprintf(stderr, "bouncingball at 30 s: y=%.15g v=%.15g\n", y, v);
	CU_ASSERT_DOUBLE_EQUAL(y, 10.09871453998119, 5e-4);
	CU_ASSERT_DOUBLE_EQUAL(v, -1.17307793252196, 3e-3);

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_integ1(){
	IdaTestSystem testsys;
	struct Instance *root, *iy, *ix, *it;

	if(ida_test_load("test/ida/integ1.a4c", "integ1", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 10.0, 40);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	iy = ida_child(root, "y");
	ix = ida_child(root, "x");
	it = ida_child(root, "t");

	CU_TEST(fabs(RealAtomValue(it) - 10.0) < 1e-5);
	CU_TEST(fabs(RealAtomValue(ix) - 1.0) < 1e-10);
	CU_TEST(fabs(RealAtomValue(iy) - 10.0) < 1e-5);

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_reinit_reflect(){
	IdaTestSystem testsys;
	struct Instance *root, *itlast;
	int i;

	if(ida_test_load("test/ida/reinit.a4c", "ida_reinit_reflect", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 3.0, 60);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	itlast = ida_child(root, "t_last_event");

	for(i = 0; i < testsys.integ->n_y; ++i){
		CU_TEST(testsys.integ->y[i] == NULL || var_instance(testsys.integ->y[i]) != itlast);
	}

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_reinit_discrete_sawtooth(){
	IdaTestSystem testsys;
	struct Instance *root, *it, *iy, *isample, *iperiod, *itlast;
	int i;

	if(ida_test_load("test/ida/reinit_discrete.a4c", "ida_reinit_discrete_sawtooth", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 4.0, 80);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	it = ida_child(root, "t");
	iy = ida_child(root, "y");
	isample = ida_child(root, "sample");
	iperiod = ida_child(root, "period");
	itlast = ida_child(root, "t_last_event");

	for(i = 0; i < testsys.integ->n_y; ++i){
		CU_TEST(testsys.integ->y[i] == NULL || var_instance(testsys.integ->y[i]) != iperiod);
		CU_TEST(testsys.integ->y[i] == NULL || var_instance(testsys.integ->y[i]) != itlast);
	}

	CU_TEST(fabs(RealAtomValue(it) - 4.0) < 1e-8);
	CU_TEST(fabs(RealAtomValue(iy) - 1.5) < 5e-5);
	CU_TEST(fabs(RealAtomValue(isample) - 1.5) < 5e-5);
	CU_TEST(fabs(RealAtomValue(iperiod) - 2.0) < 5e-5);
	CU_TEST(fabs(RealAtomValue(itlast) - 2.5) < 5e-5);

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_multi_boundary_same_direction(){
	IdaTestSystem testsys;
	struct Instance *root, *it, *iy, *iout1, *iout2, *isw1, *isw2;

	if(ida_test_load("test/ida/multi_boundary.a4c", "ida_multi_boundary_same_direction", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 1.2, 24);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	it = ida_child(root, "t");
	iy = ida_child(root, "y");
	iout1 = ida_child(root, "out1");
	iout2 = ida_child(root, "out2");
	isw1 = ida_child(root, "switch1");
	isw2 = ida_child(root, "switch2");

	CU_TEST(fabs(RealAtomValue(it) - 1.2) < 1e-8);
	CU_TEST(fabs(RealAtomValue(iy) - 1.2) < 5e-5);
	CU_TEST(fabs(RealAtomValue(iout1) - 1.0) < 5e-5);
	CU_TEST(fabs(RealAtomValue(iout2) - 1.0) < 5e-5);
	CU_TEST(GetBooleanAtomValue(isw1));
	CU_TEST(GetBooleanAtomValue(isw2));

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

/*
 * A root at t = tau changes a constant velocity from 1 to 2 m/s (rising
 * condition), or 2 to 1 m/s (falling condition). Strictness cannot affect
 * the integral after crossing. Keep the four single crossings separate:
 * a subsequent event can accidentally repair an earlier stale Boolean.
 * See models/test/ida/event_side.md for exact solutions and reproduction.
 */
static void ida_check_event_side(const char *type_name, int count, int rising,
		int event_limit, int expect_limit){
	IdaTestSystem testsys;
	slv_parameters_t params;
	struct Instance *root, *xs, *ons;
	int idx, solve_res, i;

	if(ida_test_load("test/ida/event_side.a4c", type_name, 1, &testsys)){
		return;
	}

	/* C-side METHOD hooks do not apply OPTION statements. */
	CU_ASSERT_FATAL(0 == integrator_params_get(testsys.integ, &params));
	idx = ida_find_param(&params, "rtol");
	CU_ASSERT_FATAL(idx >= 0);
	SLV_PARAM_REAL(&params, idx) = 1e-9;
	idx = ida_find_param(&params, "atolvect");
	CU_ASSERT_FATAL(idx >= 0);
	SLV_PARAM_BOOL(&params, idx) = TRUE;
	idx = ida_find_param(&params, "zeno_ncycles");
	CU_ASSERT_FATAL(idx >= 0);
	SLV_PARAM_INT(&params, idx) = event_limit;
	idx = ida_find_param(&params, "zeno_duration");
	CU_ASSERT_FATAL(idx >= 0);
	SLV_PARAM_REAL(&params, idx) = 1e-4;
	CU_ASSERT_FATAL(0 == integrator_params_set(testsys.integ, &params));

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 1.0, 10);
	integrator_set_minstep(testsys.integ, 0.0);
	ida_error_capture_reset();
	error_reporter_set_callback(&ida_error_capture_cb);
	solve_res = integrator_solve(testsys.integ, 0,
		samplelist_length(testsys.integ->samples) - 1);
	error_reporter_set_callback(NULL);

	if(expect_limit){
		/* This is a configured guard, not proof of infinitely many events. */
		CU_TEST(solve_res != 0);
		CU_TEST(NULL != strstr(g_ida_error_capture.all_error_msgs,
			"Event accumulation detected"));
	}else{
		CU_TEST(solve_res == 0);
		CU_TEST(g_ida_error_capture.error_count == 0);
		if(solve_res == 0){
			root = GetSimulationRoot(testsys.siminst);
			CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(ida_child(root, "t")), 1.0, 1e-8);
			xs = ida_child(root, "x");
			ons = ida_child(root, "on");
			for(i = 1; i <= count; ++i){
				double tau = 0.1 + i * 1e-7;
				double expected = rising ? 2.0 - tau : 1.0 + tau;
				double actual = RealAtomValue(ida_array_child(xs, i));
				if(fabs(actual - expected) > 1e-8){
					fprintf(stderr, "%s: x[%d](1 s) = %.12g m; expected %.12g m\n",
						type_name, i, actual, expected);
				}
				CU_ASSERT_DOUBLE_EQUAL(actual, expected, 1e-8);
				CU_TEST(!!GetBooleanAtomValue(ida_array_child(ons, i)) == rising);
			}
		}
	}

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_event_side_rising_strict(){
	ida_check_event_side("ida_event_rising_strict", 1, 1, 20, 0);
}

static void test_event_side_rising_inclusive(){
	ida_check_event_side("ida_event_rising_inclusive", 1, 1, 20, 0);
}

static void test_event_side_falling_strict(){
	ida_check_event_side("ida_event_falling_strict", 1, 0, 20, 0);
}

static void test_event_side_falling_inclusive(){
	ida_check_event_side("ida_event_falling_inclusive", 1, 0, 20, 0);
}

static void test_event_side_cluster_limit(){
	ida_check_event_side("ida_event_cluster_strict", 25, 1, 20, 1);
}

static void test_event_side_cluster_strict(){
	ida_check_event_side("ida_event_cluster_strict", 25, 1, 200, 0);
}

static void test_event_side_cluster_inclusive(){
	ida_check_event_side("ida_event_cluster_inclusive", 25, 1, 200, 0);
}


/* Independent nearby roots must not undo a previous crossing. Check both
 * 0.2 s (after the cluster) and 1 s using fresh integrations. IDA uses raw
 * ordered boundaries, independently of the ordinary SATISFIED tolerance.
 * See models/test/ida/close_events.md for this dynamic-mode contract.
 */
static void ida_check_close_event(const char *type_name, int rising,
		double end, int recross){
	IdaTestSystem testsys;
	slv_parameters_t params;
	struct Instance *root, *xs, *ons;
	int idx, res, i;
	const double tolerance = 1e-8;

	if(ida_test_load("test/ida/close_events.a4c", type_name, 1, &testsys)) return;
	CU_ASSERT_FATAL(0 == integrator_params_get(testsys.integ, &params));
	idx = ida_find_param(&params, "rtol");
	CU_ASSERT_FATAL(idx >= 0);
	SLV_PARAM_REAL(&params, idx) = 1e-9;
	idx = ida_find_param(&params, "atolvect");
	CU_ASSERT_FATAL(idx >= 0);
	SLV_PARAM_BOOL(&params, idx) = TRUE;
	idx = ida_find_param(&params, "zeno_ncycles");
	CU_ASSERT_FATAL(idx >= 0);
	SLV_PARAM_INT(&params, idx) = 200;
	idx = ida_find_param(&params, "zeno_duration");
	CU_ASSERT_FATAL(idx >= 0);
	SLV_PARAM_REAL(&params, idx) = 1e-4;
	CU_ASSERT_FATAL(0 == integrator_params_set(testsys.integ, &params));
	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, end, 10);
	integrator_set_minstep(testsys.integ, 0.0);
	if(recross) integrator_set_maxstep(testsys.integ, 0.05);
	ida_error_capture_reset();
	error_reporter_set_callback(&ida_error_capture_cb);
	res = integrator_solve(testsys.integ, 0,
		samplelist_length(testsys.integ->samples) - 1);
	error_reporter_set_callback(NULL);
	CU_TEST(res == 0);
	CU_TEST(g_ida_error_capture.error_count == 0);
	if(res == 0){
		root = GetSimulationRoot(testsys.siminst);
		CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(ida_child(root, "t")), end, 1e-8);
		xs = ida_child(root, "x");
		ons = ida_child(root, "on");
		for(i = 1; i <= 3; ++i){
			double tau = 0.1 + i * 1e-8;
			double span = fmax(0.0, (recross ? fmin(end, 0.8) : end) - tau);
			double expected = rising ? end + span : 2 * end - span;
			double actual = RealAtomValue(ida_array_child(xs, i));
			if(fabs(actual - expected) > tolerance){
				fprintf(stderr, "%s: x[%d](%.2g s) = %.12g m; expected %.12g m\n",
					type_name, i, end, actual, expected);
			}
			CU_ASSERT_DOUBLE_EQUAL(actual, expected, tolerance);
			CU_TEST(!!GetBooleanAtomValue(ida_array_child(ons, i)) == (rising != (recross && end > 0.8)));
		}
	}
	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_close_event_rising_strict(){
	ida_check_close_event("ida_close_rising_strict", 1, 0.2, 0);
	ida_check_close_event("ida_close_rising_strict", 1, 1.0, 0);
}

static void test_close_event_falling_inclusive(){
	ida_check_close_event("ida_close_falling_inclusive", 0, 0.2, 0);
	ida_check_close_event("ida_close_falling_inclusive", 0, 1.0, 0);
}

static void test_close_event_rising_zero_tol(){
	ida_check_close_event("ida_close_rising_strict_zero_tol", 1, 0.2, 0);
	ida_check_close_event("ida_close_rising_strict_zero_tol", 1, 1.0, 0);
}

static void test_close_event_falling_zero_tol(){
	ida_check_close_event("ida_close_falling_inclusive_zero_tol", 0, 0.2, 0);
	ida_check_close_event("ida_close_falling_inclusive_zero_tol", 0, 1.0, 0);
}

static void test_close_event_rising_inclusive(){
	ida_check_close_event("ida_close_rising_inclusive", 1, 1.0, 0);
}

static void test_close_event_falling_strict(){
	ida_check_close_event("ida_close_falling_strict", 0, 1.0, 0);
}

static void test_close_event_recross_rising(){
	ida_check_close_event("ida_close_recross_rising", 1, 0.2, 1);
	ida_check_close_event("ida_close_recross_rising", 1, 0.6, 1);
	ida_check_close_event("ida_close_recross_rising", 1, 1.0, 1);
}

static void test_close_event_recross_falling(){
	ida_check_close_event("ida_close_recross_falling", 0, 0.2, 1);
	ida_check_close_event("ida_close_recross_falling", 0, 0.6, 1);
	ida_check_close_event("ida_close_recross_falling", 0, 1.0, 1);
}

/* Ordinary SATISFIED and CMSlv inversion retain their tolerance semantics;
 * only ordered guards in IDA mode follow their raw root surface. */
static void test_guard_truth_modes(){
	IdaTestSystem testsys;
	slv_parameters_t params;
	slv_status_t status;
	struct Instance *root, *ons;
	slv_system_t sys;
	struct bnd_boundary **bnds;
	int mode, sample, i, idx, nbnds;
	const double values[] = {-5e-7, 0, 5e-7};
	if(ida_test_load("test/ida/close_events.a4c", "ida_guard_truth_modes", 1, &testsys)) return;
	sys = testsys.integ->system;
	root = GetSimulationRoot(testsys.siminst);
	ons = ida_child(root, "on");
	CU_ASSERT_FATAL(slv_select_solver(sys, slv_lookup_client("LRSlv")) >= 0);
	bnds = slv_get_solvers_bnd_list(sys);
	nbnds = slv_get_num_solvers_bnds(sys);
	CU_ASSERT_FATAL(nbnds == 5);
	for(mode = 0; mode < 4; ++mode){
		int withida = mode == 1 || mode == 3;
		int perturb = mode >= 2;
		slv_get_parameters(sys, &params);
		idx = ida_find_param(&params, "withida");
		CU_ASSERT_FATAL(idx >= 0);
		SLV_PARAM_BOOL(&params, idx) = withida;
		idx = ida_find_param(&params, "perturbboundaries");
		CU_ASSERT_FATAL(idx >= 0);
		SLV_PARAM_BOOL(&params, idx) = perturb;
		slv_set_parameters(sys, &params);
		for(i = 0; i < nbnds; ++i) bnd_set_perturb(bnds[i], perturb);
		for(sample = 0; sample < 3; ++sample){
			double g = values[sample];
			int expected[6] = {0, 1, 0, 1, 0, 1};
			if(withida && !perturb){
				expected[0] = g > 0; expected[1] = g >= 0;
				expected[2] = g < 0; expected[3] = g <= 0;
				expected[4] = g != 0;
			}else if(perturb){
				for(i = 0; i < 4; ++i) expected[i] = !expected[i];
				expected[4] = 1; /* NOT(gt) OR NOT(lt) */
				expected[5] = 0;
			}
			SetRealAtomValue(ida_child(root, "g"), g, 0);
			CU_ASSERT_FATAL(0 == slv_presolve(sys));
			slv_solve(sys);
			slv_get_status(sys, &status);
			CU_TEST(status.converged);
			for(i = 0; i < 6; ++i){
				CU_TEST(!!GetBooleanAtomValue(ida_array_child(ons, i+1)) == expected[i]);
			}
		}
	}
	ida_cleanup(&testsys);
}

/* Additional event semantics: simultaneous mixed truth values, opposite
 * crossings of one boundary, and reset/consistency changes to its residual. */
static void ida_check_event_restart(const char *type_name, int kind, int falling){
	IdaTestSystem testsys;
	struct Instance *root;
	slv_parameters_t params;
	int idx, res;
	double end = kind >= 2 ? 0.95 : 1.0;
	double length_scale = kind == 3 ? 1e-10 : 1.0;
	if(ida_test_load("test/ida/event_side.a4c", type_name, 1, &testsys)) return;
	CU_ASSERT_FATAL(0 == integrator_params_get(testsys.integ, &params));
	idx = ida_find_param(&params, "rtol");
	CU_ASSERT_FATAL(idx >= 0);
	SLV_PARAM_REAL(&params, idx) = 1e-9;
	CU_ASSERT_FATAL(0 == integrator_params_set(testsys.integ, &params));
	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0, end, 20);
	integrator_set_minstep(testsys.integ, 0);
	/* Let IDA choose a step consistent with tight DAE tolerances. */
	integrator_set_stepzero(testsys.integ, 0);
	/* Resolve both roots of the non-monotonic time guard. */
	integrator_set_maxstep(testsys.integ, 0.05);
	res = integrator_solve(testsys.integ, 0, 20);
	CU_TEST(res == 0);
	if(res == 0){
		root = GetSimulationRoot(testsys.siminst);
		CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(ida_child(root, "t")), end, 1e-8);
		if(kind == 0){
			struct Instance *xs = ida_child(root, "x"), *ons = ida_child(root, "on");
			int i;
			for(i = 1; i <= 3; ++i){
				CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(ida_array_child(xs, i)),
					i == 2 ? 1.1 : 1.9, 1e-8);
				CU_TEST(!!GetBooleanAtomValue(ida_array_child(ons, i)) == (i != 2));
			}
		}else if(kind == 1){
			CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(ida_child(root, "x")), falling ? 1.8 : 1.2, 1e-8);
			CU_TEST(!!GetBooleanAtomValue(ida_child(root, "on")) == falling);
		}else{
			CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(ida_child(root, "y")), (falling ? 0.25 : 0.15)*length_scale, 1e-8*length_scale);
			CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(ida_child(root, "z")), (falling ? 0.5 : 0.3)*length_scale, 1e-8*length_scale);
			CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(ida_child(root, "count")), 4.0, 1e-8);
			CU_TEST(!GetBooleanAtomValue(ida_child(root, "on")));
		}
	}
	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_event_side_mixed(){
	ida_check_event_restart("ida_event_mixed", 0, 0);
}

static void test_event_side_repeated_gt(){
	ida_check_event_restart("ida_event_repeated_gt", 1, 0);
}

static void test_event_side_repeated_ge(){
	ida_check_event_restart("ida_event_repeated_ge", 1, 0);
}

static void test_event_side_repeated_lt(){
	ida_check_event_restart("ida_event_repeated_lt", 1, 1);
}

static void test_event_side_repeated_le(){
	ida_check_event_restart("ida_event_repeated_le", 1, 1);
}

static void test_event_side_reset_gt(){
	ida_check_event_restart("ida_event_reset_gt", 2, 0);
}

static void test_event_side_reset_ge(){
	ida_check_event_restart("ida_event_reset_ge", 2, 0);
}

static void test_event_side_reset_lt(){
	ida_check_event_restart("ida_event_reset_lt", 2, 1);
}

static void test_event_side_reset_le(){
	ida_check_event_restart("ida_event_reset_le", 2, 1);
}

static void test_event_side_reset_small(){
	ida_check_event_restart("ida_event_reset_small", 3, 0);
}

static void test_event_side_reset_default_tol(){
	ida_check_event_restart("ida_event_reset_default_tol", 2, 0);
}

static void test_event_side_reset_zero_tol(){
	ida_check_event_restart("ida_event_reset_zero_tol", 2, 0);
}

static void test_reinit_boolean_latch(){
	IdaTestSystem testsys;
	struct Instance *root, *it, *iy, *isample, *itrigger, *ilatched;

	if(ida_test_load("test/ida/reinit_bool.a4c", "ida_reinit_boolean_latch", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 3.0, 60);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	it = ida_child(root, "t");
	iy = ida_child(root, "y");
	isample = ida_child(root, "sample");
	itrigger = ida_child(root, "trigger");
	ilatched = ida_child(root, "latched");

	CU_TEST(fabs(RealAtomValue(it) - 3.0) < 1e-8);
	CU_TEST(fabs(RealAtomValue(iy) - 3.0) < 5e-5);
	CU_TEST(fabs(RealAtomValue(isample) - 3.0) < 5e-5);
	CU_TEST(GetBooleanAtomValue(itrigger));
	CU_TEST(GetBooleanAtomValue(ilatched));

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_reinit_boolean_cascade(){
	IdaTestSystem testsys;
	struct Instance *root, *it, *iy, *isample, *istage, *itrigger, *ilatched;
	int i;

	if(ida_test_load("test/ida/reinit_bool_cascade.a4c", "ida_reinit_boolean_cascade", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 3.0, 60);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	it = ida_child(root, "t");
	iy = ida_child(root, "y");
	isample = ida_child(root, "sample");
	istage = ida_child(root, "stage");
	itrigger = ida_child(root, "trigger");
	ilatched = ida_child(root, "latched");

	for(i = 0; i < testsys.integ->n_y; ++i){
		CU_TEST(testsys.integ->y[i] == NULL || var_instance(testsys.integ->y[i]) != istage);
	}

	CU_TEST(fabs(RealAtomValue(it) - 3.0) < 1e-8);
	CU_TEST(fabs(RealAtomValue(iy) - 3.0) < 5e-5);
	CU_TEST(fabs(RealAtomValue(isample) - 3.0) < 5e-5);
	CU_TEST(fabs(RealAtomValue(istage) - 2.0) < 5e-5);
	CU_TEST(GetBooleanAtomValue(itrigger));
	CU_TEST(GetBooleanAtomValue(ilatched));

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_reinit_algebraic_target_rejected(){
	ida_expect_system_build_failure("test/ida/reinit_algebraic_bad.a4c", "ida_reinit_bad_algebraic", 1);
}

static void test_reinit_indep_target_rejected(){
	ida_expect_system_build_failure("test/ida/reinit_bad_targets.a4c", "ida_reinit_bad_indep", 1);
}

static void test_reinit_derivative_target_rejected(){
	ida_expect_system_build_failure("test/ida/reinit_bad_targets.a4c", "ida_reinit_bad_derivative", 1);
}

static void test_reinit_boolean_rhs_type_rejected(){
	IdaTestSystem testsys;

	if(ida_test_load("test/ida/reinit_bad_targets.a4c", "ida_reinit_bad_boolean_rhs", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 2.0, 40);
	CU_ASSERT_NOT_EQUAL(integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1), 0);

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_reinit_real_rhs_type_rejected(){
	IdaTestSystem testsys;

	if(ida_test_load("test/ida/reinit_bad_targets.a4c", "ida_reinit_bad_real_rhs", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 2.0, 40);
	CU_ASSERT_NOT_EQUAL(integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1), 0);

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_reinit_integer_mode_switch(){
	IdaTestSystem testsys;
	struct Instance *root, *it, *iy, *isample, *istage;
	int i;

	if(ida_test_load("test/ida/reinit_selector_prelude.a4c", "ida_reinit_integer_mode_switch", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 3.0, 60);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	it = ida_child(root, "t");
	iy = ida_child(root, "y");
	isample = ida_child(root, "sample");
	istage = ida_child(root, "stage");

	for(i = 0; i < testsys.integ->n_y; ++i){
		CU_TEST(testsys.integ->y[i] == NULL || var_instance(testsys.integ->y[i]) != istage);
	}

	CU_TEST(fabs(RealAtomValue(it) - 3.0) < 1e-8);
	CU_TEST(fabs(RealAtomValue(iy) - 3.0) < 5e-5);
	CU_TEST(fabs(RealAtomValue(isample) - 13.0) < 5e-5);
	CU_TEST(GetIntegerAtomValue(istage) == 1);

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_reinit_symbol_mode_switch(){
	IdaTestSystem testsys;
	struct Instance *root, *it, *iy, *isample, *imode;
	int i;

	if(ida_test_load("test/ida/reinit_selector_prelude.a4c", "ida_reinit_symbol_mode_switch", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 2.0, 40);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	it = ida_child(root, "t");
	iy = ida_child(root, "y");
	isample = ida_child(root, "sample");
	imode = ida_child(root, "mode");

	for(i = 0; i < testsys.integ->n_y; ++i){
		CU_TEST(testsys.integ->y[i] == NULL || var_instance(testsys.integ->y[i]) != imode);
	}

	CU_TEST(fabs(RealAtomValue(it) - 2.0) < 1e-8);
	CU_TEST(fabs(RealAtomValue(iy) - 2.0) < 5e-5);
	CU_TEST(fabs(RealAtomValue(isample) - 12.0) < 5e-5);
	CU_ASSERT_STRING_EQUAL(SCP(GetSymbolAtomValue(imode)), "high");

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_switchto_integer_mode(){
	IdaTestSystem testsys;
	struct Instance *root, *it, *iy, *isample, *istage;
	int i;

	if(ida_test_load("test/ida/switchto.a4c", "ida_switchto_integer_mode", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 2.0, 40);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	it = ida_child(root, "t");
	iy = ida_child(root, "y");
	isample = ida_child(root, "sample");
	istage = ida_child(root, "stage");

	for(i = 0; i < testsys.integ->n_y; ++i){
		CU_TEST(testsys.integ->y[i] == NULL || var_instance(testsys.integ->y[i]) != istage);
	}

	CU_TEST(fabs(RealAtomValue(it) - 2.0) < 1e-8);
	CU_TEST(fabs(RealAtomValue(iy) - 2.0) < 5e-5);
	CU_TEST(fabs(RealAtomValue(isample) - 12.0) < 5e-5);
	CU_TEST(GetIntegerAtomValue(istage) == 1);

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_switchto_symbol_mode(){
	IdaTestSystem testsys;
	struct Instance *root, *it, *iy, *isample, *imode;
	int i;

	if(ida_test_load("test/ida/switchto.a4c", "ida_switchto_symbol_mode", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 2.0, 40);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	it = ida_child(root, "t");
	iy = ida_child(root, "y");
	isample = ida_child(root, "sample");
	imode = ida_child(root, "mode");

	for(i = 0; i < testsys.integ->n_y; ++i){
		CU_TEST(testsys.integ->y[i] == NULL || var_instance(testsys.integ->y[i]) != imode);
	}

	CU_TEST(fabs(RealAtomValue(it) - 2.0) < 1e-8);
	CU_TEST(fabs(RealAtomValue(iy) - 2.0) < 5e-5);
	CU_TEST(fabs(RealAtomValue(isample) - 12.0) < 5e-5);
	CU_ASSERT_STRING_EQUAL(SCP(GetSymbolAtomValue(imode)), "high");

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_switchto_selector_mode(){
	IdaTestSystem testsys;
	struct Instance *root, *it, *iy, *isample, *imode;
	int i;

	if(ida_test_load("test/ida/switchto.a4c", "ida_switchto_selector_mode", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 2.0, 40);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	it = ida_child(root, "t");
	iy = ida_child(root, "y");
	isample = ida_child(root, "sample");
	imode = ida_child(root, "mode");

	for(i = 0; i < testsys.integ->n_y; ++i){
		CU_TEST(testsys.integ->y[i] == NULL || var_instance(testsys.integ->y[i]) != imode);
	}

	CU_TEST(fabs(RealAtomValue(it) - 2.0) < 1e-8);
	CU_TEST(fabs(RealAtomValue(iy) - 2.0) < 5e-5);
	CU_TEST(fabs(RealAtomValue(isample) - 12.0) < 5e-5);
	CU_ASSERT_STRING_EQUAL(SCP(GetSymbolAtomValue(imode)), "high");

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_switchto_selector_direct_guard(){
	IdaTestSystem testsys;
	struct Instance *root, *it, *iy, *isample, *imode;

	if(ida_test_load("test/ida/switchto.a4c", "ida_switchto_selector_direct_guard", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 2.0, 40);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	it = ida_child(root, "t");
	iy = ida_child(root, "y");
	isample = ida_child(root, "sample");
	imode = ida_child(root, "mode");

	CU_TEST(fabs(RealAtomValue(it) - 2.0) < 1e-8);
	CU_TEST(fabs(RealAtomValue(iy) - 2.0) < 5e-5);
	CU_TEST(fabs(RealAtomValue(isample) - 12.0) < 5e-5);
	CU_TEST(0 == strcmp(SCP(GetSymbolAtomValue(imode)), "high"));

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_switchto_selector_bad_switch_rejected(){
	ida_expect_system_build_error("test/ida/switchto.a4c", "ida_switchto_selector_bad_switch", 1);
}

static void test_switchto_selector_bad_case_rejected(){
	ida_expect_system_build_error("test/ida/switchto.a4c", "ida_switchto_selector_bad_case", 1);
}

static void test_switchto_selector_bad_default_rejected(){
	ida_expect_instantiation_error("test/ida/switchto.a4c", "ida_switchto_selector_bad_default", 1);
}

static void test_switchto_nonselector_default_rejected(){
	ida_expect_instantiation_error("test/ida/switchto.a4c", "ida_switchto_nonselector_default_bad", 1);
}

static void test_switchto_selector_structure_change_detected(){
	IdaTestSystem testsys;

	if(ida_test_load("test/ida/switchto.a4c", "ida_switchto_selector_structure_change", 1, &testsys)){
		return;
	}

	CU_TEST_FATAL(slv_need_consistency(testsys.integ->system));

	ida_cleanup(&testsys);
}

static void test_when_integer_initial_case(){
	IdaTestSystem testsys;
	struct Instance *root, *iy, *isample, *istage;
	int i;

	if(ida_test_load("test/ida/when_nonboolean_probe.a4c", "ida_when_integer_initial_case", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 2.0, 40);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	iy = ida_child(root, "y");
	isample = ida_child(root, "sample");
	istage = ida_child(root, "stage");

	for(i = 0; i < testsys.integ->n_y; ++i){
		CU_TEST(testsys.integ->y[i] == NULL || var_instance(testsys.integ->y[i]) != istage);
	}

	CU_TEST(fabs(RealAtomValue(iy) - 2.0) < 5e-5);
	CU_TEST(fabs(RealAtomValue(isample) - 12.0) < 5e-5);
	CU_TEST(GetIntegerAtomValue(istage) == 1);

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_when_symbol_initial_case(){
	IdaTestSystem testsys;
	struct Instance *root, *iy, *isample, *imode;
	int i;

	if(ida_test_load("test/ida/when_nonboolean_probe.a4c", "ida_when_symbol_initial_case", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 2.0, 40);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	iy = ida_child(root, "y");
	isample = ida_child(root, "sample");
	imode = ida_child(root, "mode");

	for(i = 0; i < testsys.integ->n_y; ++i){
		CU_TEST(testsys.integ->y[i] == NULL || var_instance(testsys.integ->y[i]) != imode);
	}

	CU_TEST(fabs(RealAtomValue(iy) - 2.0) < 5e-5);
	CU_TEST(fabs(RealAtomValue(isample) - 12.0) < 5e-5);
	CU_ASSERT_STRING_EQUAL(SCP(GetSymbolAtomValue(imode)), "high");

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_when_case_if_rejected_for_ida(){
	IdaTestSystem testsys;

	if(ida_test_load("test/ida/when_nonboolean_probe.a4c", "ida_when_case_if_rejected", 1, &testsys)){
		return;
	}

	CU_ASSERT(0 != integrator_analyse(testsys.integ));
	ida_cleanup(&testsys);
}

static void test_when_applies_if_rejected_for_ida(){
	IdaTestSystem testsys;

	if(ida_test_load("test/ida/when_nonboolean_probe.a4c", "ida_when_applies_if_rejected", 1, &testsys)){
		return;
	}

	CU_ASSERT(0 != integrator_analyse(testsys.integ));
	ida_cleanup(&testsys);
}

static void test_example_ideal_rebound(){
	IdaTestSystem testsys;
	struct Instance *root, *iy, *iv, *it, *itlast;
	int i;

	if(ida_test_load("johnpye/dyn/ideal_rebound.a4c", "ideal_rebound", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 3.0, 60);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	iy = ida_child(root, "y");
	iv = ida_child(root, "v");
	it = ida_child(root, "t");
	itlast = ida_child(root, "t_last_event");

	CU_ASSERT_EQUAL(testsys.integ->n_obs, 3);
	CU_ASSERT_PTR_EQUAL(var_instance(testsys.integ->obs[0]), itlast);
	CU_ASSERT_PTR_EQUAL(var_instance(testsys.integ->obs[1]), iv);
	CU_ASSERT_PTR_EQUAL(var_instance(testsys.integ->obs[2]), iy);

	for(i = 0; i < testsys.integ->n_y; ++i){
		CU_TEST(testsys.integ->y[i] == NULL || var_instance(testsys.integ->y[i]) != itlast);
	}

	CU_TEST(fabs(RealAtomValue(it) - 3.0) < 1e-8);
	CU_TEST(fabs(RealAtomValue(iy) - 1.23306) < 5e-3);
	CU_TEST(fabs(RealAtomValue(iv) - (-0.604018)) < 5e-3);
	CU_TEST(fabs(RealAtomValue(itlast) - 2.71192) < 5e-3);

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_example_lengthening_sawtooth(){
	IdaTestSystem testsys;
	struct Instance *root, *it, *iy, *isample, *iperiod, *itlast;
	int i;

	if(ida_test_load("johnpye/dyn/lengthening_sawtooth.a4c", "lengthening_sawtooth", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 4.0, 80);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	it = ida_child(root, "t");
	iy = ida_child(root, "y");
	isample = ida_child(root, "sample");
	iperiod = ida_child(root, "period");
	itlast = ida_child(root, "t_last_event");

	CU_ASSERT_EQUAL(testsys.integ->n_obs, 4);
	CU_ASSERT_PTR_EQUAL(var_instance(testsys.integ->obs[0]), iperiod);
	CU_ASSERT_PTR_EQUAL(var_instance(testsys.integ->obs[1]), isample);
	CU_ASSERT_PTR_EQUAL(var_instance(testsys.integ->obs[2]), itlast);
	CU_ASSERT_PTR_EQUAL(var_instance(testsys.integ->obs[3]), iy);

	for(i = 0; i < testsys.integ->n_y; ++i){
		CU_TEST(testsys.integ->y[i] == NULL || var_instance(testsys.integ->y[i]) != iperiod);
		CU_TEST(testsys.integ->y[i] == NULL || var_instance(testsys.integ->y[i]) != itlast);
	}

	CU_TEST(fabs(RealAtomValue(it) - 4.0) < 1e-8);
	CU_TEST(fabs(RealAtomValue(iy) - 1.5) < 5e-5);
	CU_TEST(fabs(RealAtomValue(isample) - 1.5) < 5e-5);
	CU_TEST(fabs(RealAtomValue(iperiod) - 2.0) < 5e-5);
	CU_TEST(fabs(RealAtomValue(itlast) - 2.5) < 5e-5);

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_example_overflowing_weir(){
	IdaTestSystem testsys;
	struct Instance *root, *it, *iV, *ih, *ioverflow, *imode;

	if(ida_test_load("johnpye/dyn/overflowing_weir.a4c", "overflowing_weir", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 3.0, 60);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	it = ida_child(root, "t");
	iV = ida_child(root, "V");
	ih = ida_child(root, "h");
	ioverflow = ida_child(root, "Foverflow");
	imode = ida_child(root, "mode");

	CU_ASSERT_EQUAL(testsys.integ->n_obs, 3);

	CU_TEST(fabs(RealAtomValue(it) - 3.0) < 1e-8);
	CU_TEST(RealAtomValue(iV) > 1.4);
	CU_TEST(RealAtomValue(ih) > 1.4);
	CU_TEST(RealAtomValue(ioverflow) > 0.1);
	CU_ASSERT_STRING_EQUAL(SCP(GetSymbolAtomValue(imode)), "above");

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_example_resting_rebound(){
	IdaTestSystem testsys;
	struct Instance *root, *iy, *iv, *it, *itlast, *imode;

	if(ida_test_load("johnpye/dyn/resting_rebound.a4c", "resting_rebound", 1, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 6.0, 120);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));

	root = GetSimulationRoot(testsys.siminst);
	iy = ida_child(root, "y");
	iv = ida_child(root, "v");
	it = ida_child(root, "t");
	itlast = ida_child(root, "t_last_event");
	imode = ida_child(root, "mode");

	CU_TEST(fabs(RealAtomValue(it) - 6.0) < 1e-8);
	CU_TEST(fabs(RealAtomValue(iy) - 1.0) < 5e-5);
	CU_TEST(fabs(RealAtomValue(iv)) < 5e-5);
	CU_TEST(RealAtomValue(itlast) > 0.0);
	CU_ASSERT_STRING_EQUAL(SCP(GetSymbolAtomValue(imode)), "rest");

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_example_ideal_rebound_zeno_stop(){
	IdaTestSystem testsys;
	int solve_res, idx;
	slv_parameters_t params;

	if(ida_test_load("johnpye/dyn/ideal_rebound.a4c", "ideal_rebound", 1, &testsys)){
		return;
	}

	/* Detect the accumulating impacts while their heights are still
	 * resolved by this test's integration tolerances. */
	CU_ASSERT_FATAL(0 == integrator_params_get(testsys.integ, &params));
	idx = ida_find_param(&params, "zeno_ncycles");
	CU_ASSERT_FATAL(idx >= 0);
	SLV_PARAM_INT(&params, idx) = 5;
	idx = ida_find_param(&params, "zeno_duration");
	CU_ASSERT_FATAL(idx >= 0);
	SLV_PARAM_REAL(&params, idx) = 0.1;
	CU_ASSERT_FATAL(0 == integrator_params_set(testsys.integ, &params));
	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 5.0, 100);
	ida_error_capture_reset();
	error_reporter_set_callback(&ida_error_capture_cb);
	solve_res = integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1);
	error_reporter_set_callback(NULL);
	CU_ASSERT_NOT_EQUAL(solve_res, 0);
	CU_TEST(NULL != strstr(g_ida_error_capture.all_error_msgs, "Event accumulation detected"));

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_high_index(){
	IdaTestSystem testsys;

	if(ida_test_load("test/ida/highindex.a4c", "ida_highindex", 0, &testsys)){
		return;
	}

	CU_ASSERT_NOT_EQUAL(integrator_analyse(testsys.integ), 0);
	ida_cleanup(&testsys);
}

static void test_nonsquare_reports_squareness_guidance(){
	IdaTestSystem testsys;

	if(ida_test_load("test/ida/nonsquare.a4c", "ida_nonsquare", 0, &testsys)){
		return;
	}

	ida_error_capture_reset();
	error_reporter_set_callback(&ida_error_capture_cb);
	CU_ASSERT_NOT_EQUAL(integrator_analyse(testsys.integ), 0);
	error_reporter_set_callback(NULL);

	CU_ASSERT(g_ida_error_capture.error_count > 0);
	CU_ASSERT_PTR_NOT_NULL(
		strstr(g_ida_error_capture.all_error_msgs, "active integration problem is underspecified")
	);
	CU_ASSERT_PTR_NOT_NULL(
		strstr(g_ida_error_capture.all_error_msgs, "DOF/free-variable diagnostics")
	);
	CU_ASSERT_PTR_NOT_NULL(
		strstr(g_ida_error_capture.all_error_msgs, "Active-problem DOF =")
	);

	ida_cleanup(&testsys);
}

static void test_pantelides_pendulum_high_index(){
	IdaTestSystem testsys;
	char *report;

	if(ida_test_load("test/pantelides/pendulum.a4c", "pantelides_pendulum", 0, &testsys)){
		return;
	}

	CU_ASSERT_NOT_EQUAL(integrator_analyse(testsys.integ), 0);
	report = ida_capture_pantelides_report(testsys.integ->system);
	CU_ASSERT_PTR_NOT_NULL_FATAL(report);
	CU_ASSERT_PTR_NOT_NULL(strstr(report, "Current derivative chains"));
	CU_ASSERT_PTR_NOT_NULL(strstr(report, "eq5:"));
	CU_ASSERT_PTR_NOT_NULL(strstr(report, "vx represents der(x) via eq1"));
	CU_ASSERT_PTR_NOT_NULL(strstr(report, "vy represents der(y) via eq2"));
	CU_ASSERT_PTR_NOT_NULL(strstr(report, "Differentiate eq5"));
	CU_ASSERT_PTR_NOT_NULL(strstr(report, "Differentiate d/dt(eq5)"));
	free(report);
	ida_cleanup(&testsys);
}

static void test_pantelides_reactor_high_index(){
	IdaTestSystem testsys;
	char *report;

	if(ida_test_load("test/pantelides/reactor.a4c", "pantelides_reactor", 0, &testsys)){
		return;
	}

	CU_ASSERT_NOT_EQUAL(integrator_analyse(testsys.integ), 0);
	report = ida_capture_pantelides_report(testsys.integ->system);
	CU_ASSERT_PTR_NOT_NULL_FATAL(report);
	CU_ASSERT_PTR_NOT_NULL(strstr(report, "Current derivative chains"));
	CU_ASSERT_PTR_NOT_NULL(strstr(report, "input_constraint"));
	CU_ASSERT_PTR_NOT_NULL(strstr(report, "Advisory analysis limit reached"));
	free(report);
	ida_cleanup(&testsys);
}

static void test_initial_decay(){
	IdaTestSystem testsys;
	struct Instance *root, *iy;

	if(ida_test_load("test/ida/initial.a4c", "ida_initial_decay", 0, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	root = GetSimulationRoot(testsys.siminst);
	iy = ida_child(root, "y");

	ida_configure_runtime(testsys.integ, 0.0, 1.0, 20);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));
	CU_TEST(fabs(RealAtomValue(iy) - exp(-4.0)) < 2e-4);

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_initial_shm(){
	IdaTestSystem testsys;
	struct Instance *root, *ix, *iv;

	if(ida_test_load("test/ida/initial.a4c", "ida_initial_shm", 0, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	root = GetSimulationRoot(testsys.siminst);
	ix = ida_child(root, "x");
	iv = ida_child(root, "v");

	ida_configure_runtime(testsys.integ, 0.0, PI, 40);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));
	CU_TEST(fabs(RealAtomValue(ix) + 10.0) < 3e-3);
	CU_TEST(fabs(RealAtomValue(iv)) < 4e-4);

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_initial_hier_decay(){
	IdaTestSystem testsys;
	struct Instance *root, *child, *iy;

	if(ida_test_load("test/ida/initial.a4c", "ida_initial_hier_decay", 0, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	root = GetSimulationRoot(testsys.siminst);
	child = ida_child(root, "c");
	iy = ida_child(child, "y");

	ida_configure_runtime(testsys.integ, 0.0, 1.0, 20);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));
	CU_TEST(fabs(RealAtomValue(iy) - exp(-4.0)) < 2e-4);

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_initial_hier_array_decay_build_failure(){
	ida_expect_system_build_failure("test/ida/nested_array_independent.a4c", "ida_nested_array_decay_build_failure", 0);
}

static void ida_test_hier_array_decay_success(const char *type_name){
	IdaTestSystem testsys;
	struct Instance *root, *carr, *c1, *c2, *c3;
	struct Instance *y1, *y2, *y3;
	if(ida_test_load("test/ida/nested_array_independent.a4c", type_name, 0, &testsys)){
		return;
	}
	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	root = GetSimulationRoot(testsys.siminst);
	carr = ida_child(root, "c");
	c1 = ida_array_child(carr, 1);
	c2 = ida_array_child(carr, 2);
	c3 = ida_array_child(carr, 3);
	y1 = ida_child(c1, "y");
	y2 = ida_child(c2, "y");
	y3 = ida_child(c3, "y");

	ida_configure_runtime(testsys.integ, 0.0, 1.0, 20);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));
	CU_TEST(fabs(RealAtomValue(y1) - exp(-1.0)) < 2e-4);
	CU_TEST(fabs(RealAtomValue(y2) - exp(-2.0)) < 2e-4);
	CU_TEST(fabs(RealAtomValue(y3) - exp(-3.0)) < 2e-4);

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

/* This is the obvious user workaround for multiple child independents and should work. */
static void test_initial_hier_array_decay_same_t(){
	ida_test_hier_array_decay_success("ida_nested_array_decay_same_t_build_failure");
}

/* Passing one shared t into the child models should also work. */
static void test_initial_hier_array_decay_param_t(){
	IdaTestSystem testsys;
	int status;
	struct Instance *root;
	char *report;

	memset(&testsys, 0, sizeof(testsys));
	Asc_CompilerInit(1);
	Asc_PutEnv(ASC_ENV_LIBRARY "=models");
	Asc_PutEnv(ASC_ENV_SOLVERS "=solvers/ida" OSPATH_DIV "solvers/lrslv" OSPATH_DIV "solvers/lsode" OSPATH_DIV "solvers/qrslv");

	Asc_OpenModule("test/ida/nested_array_independent.a4c", &status);
	CU_ASSERT_FATAL(status == 0);
	CU_ASSERT_FATAL(0 == zz_parse());
	CU_ASSERT_FATAL(FindType(AddSymbol("ida_nested_array_decay_param_t_build_failure")) != NULL);

	testsys.siminst = SimsCreateInstance(AddSymbol("ida_nested_array_decay_param_t_build_failure"), AddSymbol("sim1"), e_normal, NULL);
	CU_ASSERT_FATAL(testsys.siminst != NULL);
	root = GetSimulationRoot(testsys.siminst);
	CU_ASSERT_FATAL(root != NULL);
	CU_ASSERT_FATAL(Proc_all_ok == ida_run_method(root, "on_load"));

	report = ida_capture_precheck_dae_report(root);
	CU_ASSERT_PTR_NOT_NULL_FATAL(report);
	CU_ASSERT_PTR_NOT_NULL(strstr(report, "INDEPENDENT VARIABLES"));
	CU_ASSERT_PTR_NOT_NULL(strstr(report, "SOLVER VARIABLES"));
	CU_ASSERT_PTR_NOT_NULL(strstr(report, "SOLVER RELATIONS"));
	CU_ASSERT_PTR_NOT_NULL(strstr(report, "independents: 1"));
	CU_ASSERT_PTR_NOT_NULL(strstr(report, "c[1].y [role=state, order=1, ode_id=1"));
	CU_ASSERT_PTR_NOT_NULL(strstr(report, "c[1].y' <--"));
	free(report);
	ida_cleanup(&testsys);

	ida_test_hier_array_decay_success("ida_nested_array_decay_param_t_build_failure");
}

static void test_initial_dae(){
	IdaTestSystem testsys;
	struct Instance *root, *iy, *iz;

	if(ida_test_load("test/ida/initial.a4c", "ida_initial_dae", 0, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	root = GetSimulationRoot(testsys.siminst);
	iy = ida_child(root, "y");
	iz = ida_child(root, "z");

	ida_configure_runtime(testsys.integ, 0.0, 1.0, 20);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1));
	CU_TEST(fabs(RealAtomValue(iy) - exp(-2.0)) < 3e-4);
	CU_TEST(fabs(RealAtomValue(iz) - 2.0 * exp(-2.0)) < 8e-4);

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_initial_bad_overdetermined(){
	IdaTestSystem testsys;
	int solve_res;
	slv_system_t original;

	if(ida_test_load("test/ida/initial.a4c", "ida_initial_bad_overdetermined", 0, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	original = testsys.integ->system;
	ida_configure_runtime(testsys.integ, 0.0, 1.0, 20);
	solve_res = integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1);
	CU_ASSERT_PTR_EQUAL(testsys.integ->system, original);
	CU_ASSERT(!testsys.integ->initial_mode_prepared);
	CU_ASSERT_EQUAL(slv_get_selected_solver(original), -1);
	CU_ASSERT_PTR_NULL(slv_get_client_token(original));

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
	CU_ASSERT(0 != solve_res);
}

static void ida_test_retained_client(int retry, int alternate){
	IdaTestSystem testsys;
	slv_system_t original;
	SlvClientToken client;
	slv_parameters_t params;
	slv_status_t status;
	SlvFunctionsT alternate_engine;
	struct Instance *root, *y, *derivative;
	int qr, index, default_flag;
	if(ida_test_load("test/ida/initial.a4c",
			retry ? "ida_initial_retry" : "ida_initial_dae", 0, &testsys)) return;
	original = testsys.integ->system;
	root = GetSimulationRoot(testsys.siminst);
	y = ida_child(root, "y");
	derivative = InstanceGetDerivative(y);
	CU_ASSERT_PTR_NOT_NULL_FATAL(derivative);
	default_flag = DerivativeInstanceUsesAlgebraicDefault(derivative);
	CU_ASSERT_FATAL(0 == package_load("qrslv", NULL));
	qr = slv_lookup_client("QRSlv");
	if(alternate){
		/* A distinct registered engine using QRSlv's implementation exercises
		   temporary-client restoration without another solver dependency. */
		alternate_engine = *solver_engine(qr);
		alternate_engine.number = 12345;
		alternate_engine.name = "INITIAL_test_retained_engine";
		CU_ASSERT_FATAL(0 == solver_register(&alternate_engine));
		qr = alternate_engine.number;
	}
	CU_ASSERT_FATAL(slv_select_solver(original, qr) >= 0);
	client = slv_get_client_token(original);
	slv_get_parameters(original, &params);
	index = ida_find_param(&params, "iterationlimit");
	CU_ASSERT_FATAL(index >= 0);
	SLV_PARAM_INT(&params, index) = 123;
	slv_set_parameters(original, &params);
	/* Warm the client, then let IDA replace its borrowed variable array. */
	CU_ASSERT_FATAL(0 == slv_presolve(original));
	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 1.0, 20);
	if(retry){
		CU_ASSERT(0 != integrator_solve(testsys.integ, 0, 20));
		CU_ASSERT_PTR_EQUAL(testsys.integ->system, original);
		CU_ASSERT_PTR_EQUAL(slv_get_client_token(original), client);
		CU_ASSERT(!testsys.integ->initial_mode_prepared);
		CU_ASSERT_PTR_EQUAL(InstanceGetDerivative(y), derivative);
		CU_ASSERT_EQUAL(DerivativeInstanceUsesAlgebraicDefault(derivative), default_flag);
		CU_ASSERT(!GetBooleanAtomValue(ida_child(ida_child(root, "y0"), "included")));
		CU_ASSERT(isfinite(RealAtomValue(y)));
		SetRealAtomValue(ida_child(root, "rhs"), 1, 0);
		SetRealAtomValue(y, 1, 0);
	}
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, 20));
	CU_ASSERT_PTR_EQUAL(testsys.integ->system, original);
	CU_ASSERT_PTR_EQUAL(slv_get_client_token(original), client);
	CU_ASSERT_PTR_EQUAL(InstanceGetDerivative(y), derivative);
	CU_ASSERT_EQUAL(slv_get_selected_solver(original), qr);
	CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(y), exp(retry ? -4.0 : -2.0), 3e-4);
	slv_get_parameters(original, &params);
	CU_ASSERT_EQUAL(SLV_PARAM_INT(&params, index), 123);
	/* Return to an algebraic solve using the original client, whose cached
	   arrays have now been replaced twice by IDA analysis. */
	SetBooleanAtomValue(ida_child(y, "fixed"), TRUE, 0);
	CU_ASSERT_FATAL(0 == slv_presolve(original));
	CU_ASSERT_FATAL(0 == slv_solve(original));
	slv_get_status(original, &status);
	CU_ASSERT(status.converged);
	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_initial_retained_client(void){ ida_test_retained_client(0, 0); }
static void test_initial_failure_retry(void){ ida_test_retained_client(1, 0); }
static void test_initial_temporary_client(void){ ida_test_retained_client(0, 1); }
static void test_initial_temporary_client_retry(void){ ida_test_retained_client(1, 1); }

static void test_working_list_growth(void){
	IdaTestSystem testsys;
	slv_system_t sys;
	SlvClientToken client;
	slv_status_t status;
	int n;
	if(ida_test_load("test/ida/initial.a4c", "ida_nonincident_state", 0, &testsys)) return;
	sys = testsys.integ->system;
	CU_ASSERT_FATAL(0 == package_load("qrslv", NULL));
	CU_ASSERT_FATAL(slv_select_solver(sys, slv_lookup_client("QRSlv")) >= 0);
	client = slv_get_client_token(sys);
	CU_ASSERT_FATAL(0 == slv_presolve(sys));
	n = slv_get_num_solvers_vars(sys);
	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	CU_ASSERT_EQUAL(slv_get_num_solvers_vars(sys), n+1);
	CU_ASSERT(0 != slv_resolve(sys));
	CU_ASSERT_FATAL(0 == slv_presolve(sys));
	CU_ASSERT_FATAL(0 == slv_solve(sys));
	slv_get_status(sys, &status);
	CU_ASSERT(status.converged);
	CU_ASSERT_PTR_EQUAL(slv_get_client_token(sys), client);
	ida_cleanup(&testsys);
}

static void test_initial_when_defaults(void){
	IdaTestSystem testsys;
	struct Instance *root, *y, *derivative;
	slv_system_t original;
	if(ida_test_load("test/ida/initial.a4c", "ida_initial_when", 0, &testsys)) return;
	original = testsys.integ->system;
	root = GetSimulationRoot(testsys.siminst);
	y = ida_child(root, "y");
	derivative = InstanceGetDerivative(y);
	CU_ASSERT_FATAL(DerivativeInstanceUsesAlgebraicDefault(derivative));
	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0, 1, 20);
	CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, 20));
	CU_ASSERT_PTR_EQUAL(testsys.integ->system, original);
	CU_ASSERT(DerivativeInstanceUsesAlgebraicDefault(derivative));
	CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(y), exp(-2), 3e-4);
	CU_ASSERT(!GetBooleanAtomValue(ida_child(ida_child(root, "y0"), "included")));
	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
}

static void test_initial_alias_binding_bug(){
	IdaTestSystem testsys;
	int solve_res;

	if(ida_test_load("test/ida/initial_alias.a4c", "ida_initial_alias_binding_bug", 0, &testsys)){
		return;
	}

	CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
	ida_configure_runtime(testsys.integ, 0.0, 1.0, 20);
	solve_res = integrator_solve(testsys.integ, 0, samplelist_length(testsys.integ->samples) - 1);

	ida_free_runtime(testsys.integ);
	ida_cleanup(&testsys);
	CU_ASSERT_FATAL(0 == solve_res);
}

static int trial_bound_notes;
static int ida_trial_bound_capture(ERROR_REPORTER_CALLBACK_ARGS){
    char msg[1024];
    va_list copy;
    va_copy(copy,args);
    vsnprintf(msg,sizeof(msg),fmt,copy);
    va_end(copy);
    if(strstr(msg,"rejected as a recoverable trial")){
        CU_ASSERT(sev == ASC_PROG_NOTE);
        CU_ASSERT(strstr(msg,"value=") != NULL);
        trial_bound_notes++;
    }
    return ida_error_capture_cb(sev,filename,line,funcname,fmt,args);
}

static void test_trial_bound_reporting(void){
    IdaTestSystem testsys;
    struct var_variable *x = NULL, **vars;
    struct Instance *ix;
    slv_system_t sys;
    int i;
    if(ida_test_load("test/ida/trial_bounds.a4c","ida_trial_bounds",0,&testsys)) return;
    sys = testsys.integ->system;
    ix = ida_child(GetSimulationRoot(testsys.siminst),"x");
    vars = slv_get_solvers_var_list(sys);
    for(i=0;i<slv_get_num_solvers_vars(sys);++i){
        if(var_instance(vars[i]) == ix){ x=vars[i]; break; }
    }
    CU_ASSERT_PTR_NOT_NULL_FATAL(x);
    ida_error_capture_reset(); trial_bound_notes=0;
    error_reporter_set_callback(ida_trial_bound_capture);
    CU_ASSERT(0 == slv_check_bounds_recoverable(sys,0,-1,"test trial"));
    var_set_value(x,-0.25);
    CU_ASSERT(2 == slv_check_bounds_recoverable(sys,0,-1,"test trial"));
    CU_ASSERT_DOUBLE_EQUAL(var_value(x),-0.25,0); /* Never clip the trial. */
    CU_ASSERT(trial_bound_notes == 1);
    CU_ASSERT(g_ida_error_capture.error_count == 0);
    var_set_value(x,2.25);
    CU_ASSERT(4 == slv_check_bounds_recoverable(sys,0,-1,"test trial"));
    CU_ASSERT_DOUBLE_EQUAL(var_value(x),2.25,0);
    CU_ASSERT(trial_bound_notes == 2);
    CU_ASSERT(g_ida_error_capture.error_count == 0);
    /* Existing callers retain error severity and identical rejection flags. */
    CU_ASSERT(4 == slv_check_bounds(sys,0,-1,"accepted"));
    CU_ASSERT(g_ida_error_capture.error_count > 0);
    ida_error_capture_reset();
    var_set_lower_bound(x,3);
    CU_ASSERT(slv_check_bounds_recoverable(sys,0,-1,"test trial") & 1);
    CU_ASSERT(g_ida_error_capture.error_count > 0); /* Invalid bounds are errors. */
    error_reporter_set_callback(NULL);
    var_set_lower_bound(x,0); var_set_value(x,1);
    ida_cleanup(&testsys);
}

static void test_trial_bound_terminal_failure(void){
    IdaTestSystem testsys;
    int result;
    if(ida_test_load("test/ida/trial_bounds.a4c","ida_trial_bounds_terminal",0,&testsys)) return;
    CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
    ida_configure_runtime(testsys.integ,0,2,20);
    ida_error_capture_reset(); trial_bound_notes=0;
    error_reporter_set_callback(ida_trial_bound_capture);
    result=integrator_solve(testsys.integ,0,20);
    error_reporter_set_callback(NULL);
    CU_ASSERT(result != 0);
    CU_ASSERT(trial_bound_notes > 0);
    CU_ASSERT(g_ida_error_capture.error_count > 0);
    CU_ASSERT(integrator_get_t(testsys.integ) < 2);
    ida_free_runtime(testsys.integ);
    ida_cleanup(&testsys);
}


static void test_sparse_incidence_switch(void){
    IdaTestSystem testsys;
    struct Instance *root;
    if(ida_test_load("test/ida/sparse.a4c", "ida_sparse_switch", 1, &testsys)) return;
    CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
    ida_configure_runtime(testsys.integ, 0, 1, 20);
    CU_ASSERT_FATAL(0 == integrator_solve(testsys.integ, 0, 20));
    root = GetSimulationRoot(testsys.siminst);
    CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(ida_child(root, "y")), 1, 1e-5);
    CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(ida_child(root, "z")), 2, 1e-5);
    CU_ASSERT(GetBooleanAtomValue(ida_child(root, "switched")));
    ida_free_runtime(testsys.integ);
    ida_cleanup(&testsys);
}

#ifdef ASC_TEST_IDA_INTERNALS
#include <solvers/ida/idatypes.h>
#include <solvers/ida/idacalc.h>
#include <solvers/ida/idasparse.h>
#include <solvers/ida/idaboundary.h>
extern int ida_load_rellist(IntegratorSystem *);
extern int ida_reinit_integrator(IntegratorSystem *, void *, realtype);

/* Simulate an expression growing after the evaluator counted its tokens. */
static int ida_extend_expr(void *data, const struct Instance *inst, int pre,
		double *value, int n, double *directions){
	struct Expr *expr = data;
	if(expr) expr[0].next = &expr[1];
	directions[0] = 1;
	return 0;
}

static void test_event_expr_stack(void){
	IdaTestSystem test;
	CU_ASSERT_FATAL(!ida_test_load("test/ida/sensitivity.a4c", "ida_sensitivity", 0, &test));
	struct Instance *root = GetSimulationRoot(test.siminst);
	struct Expr *expr = ASC_NEW_ARRAY_CLEAR(struct Expr, 3);
	CU_ASSERT_PTR_NOT_NULL_FATAL(expr);
	expr[0].t = e_var;
	expr[0].v.nptr = CreateIdName(AddSymbol("x"));
	expr[1].t = e_int;
	expr[1].v.ivalue = 2;
	expr[1].next = &expr[2];
	expr[2].t = e_times;
	double value = 0, dx = 0;
	/* "x" fits one slot. Extending it to "x 2 *" must fail until recounted. */
	CU_ASSERT(0 == integrator_eval_event_expr(expr, root, &value, ida_extend_expr, NULL, 1, &dx, NULL));
	CU_ASSERT_DOUBLE_EQUAL(dx, 1, 0);
	CU_ASSERT(0 != integrator_eval_event_expr(expr, root, &value, ida_extend_expr, expr, 1, &dx, NULL));
	CU_ASSERT(0 == integrator_eval_event_expr(expr, root, &value, ida_extend_expr, NULL, 1, &dx, NULL));
	CU_ASSERT_DOUBLE_EQUAL(value, 2 * RealAtomValue(ida_child(root, "x")), 0);
	CU_ASSERT_DOUBLE_EQUAL(dx, 2, 0);
	DestroyName(expr[0].v.nptr);
	ASC_FREE(expr);
	ida_cleanup(&test);
}

/* A single accepted step can supply several reports. Check the budget
 * between samples and the ordinal within a nonzero-index subrange. */
typedef struct {
	long first, count;
	struct Instance *x;
} IdaReports;

static int ida_check_report(IntegratorSystem *sys){
	IdaReports *r = sys->clientdata;
	double t = integrator_get_t(sys);
	CU_ASSERT(integrator_getcurrentstep(sys) == r->count);
	CU_ASSERT(t == samplelist_get(sys->samples, r->first + r->count));
	CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(r->x), t, 1e-12);
	++r->count;
	return 0;
}

static void test_report_times(void){
	IdaTestSystem test;
	IntegratorReporter reporter = test_ida_reporter;
	CU_ASSERT_FATAL(!ida_test_load("test/ida/sensitivity.a4c", "ida_sensitivity_forcing", 0, &test));
	IntegratorSystem *sys = test.integ;
	struct Instance *root = GetSimulationRoot(test.siminst);
	IdaReports reports = {1, 0, ida_child(root, "x")};
	SetRealAtomValue(ida_child(root, "d"), 0, 0); /* x' = 1 */
	CU_ASSERT_FATAL(!integrator_analyse(sys));
	ida_configure_runtime(sys, -0.125, 0.625, 6);
	const double grid[] = {-0.125, 0, 1e-9, 2e-9, 0.125, 0.25, 0.5};
	for(int i = 0; i < 7; ++i) samplelist_set(sys->samples, i, grid[i]);
	integrator_set_stepzero(sys, 0.125);
	integrator_set_maxstep(sys, 0.125);
	integrator_set_maxsubsteps(sys, 1);
	reporter.write_obs = ida_check_report;
	integrator_set_reporter(sys, &reporter);
	sys->clientdata = &reports;
	CU_ASSERT(0 == integrator_solve(sys, 1, 5));
	CU_ASSERT(reports.count == 5);

	/* The remaining interval needs two steps. No final row on failure. */
	reports.first = 5;
	reports.count = 0;
	CU_ASSERT(0 != integrator_solve(sys, 5, 6));
	CU_ASSERT(reports.count == 1);
	sys->clientdata = NULL;
	ida_free_runtime(sys);
	ida_cleanup(&test);
}

/* A sparse reporting grid can require more than 500 accepted steps between
 * reports. The default must let a stiff transient run to completion. */
static void test_default_report_budget(void){
	IdaTestSystem test;
	CU_ASSERT_FATAL(!ida_test_load("test/ida/sensitivity.a4c", "ida_sensitivity_forcing", 0, &test));
	IntegratorSystem *sys = test.integ;
	struct Instance *root = GetSimulationRoot(test.siminst);
	SetRealAtomValue(ida_child(root, "d"), 0, 0); /* x' = 1 */
	CU_ASSERT_FATAL(!integrator_analyse(sys));
	ida_configure_runtime(sys, 0, 1, 1);
	integrator_set_stepzero(sys, 1.0 / 1024);
	integrator_set_maxstep(sys, 1.0 / 1024);
	integrator_set_maxsubsteps(sys, 0);
	CU_ASSERT(0 == integrator_solve(sys, 0, 1));
	CU_ASSERT_DOUBLE_EQUAL(integrator_get_t(sys), 1., 1e-12);
	CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(ida_child(root, "x")), 1., 1e-12);
	ida_free_runtime(sys);
	ida_cleanup(&test);
}

static void test_forward_backend(void){
	IdaTestSystem test;
	char version[160];
	CU_ASSERT_FATAL(!ida_test_load("test/ida/sensitivity.a4c", "ida_sensitivity", 0, &test));
	CU_ASSERT_FATAL(0 == integrator_get_version("IDA", version, sizeof(version)));
	CU_ASSERT(!SLV_PARAM_BOOL(&test.integ->params, IDA_PARAM_DIAGNOSTICS));
	SLV_PARAM_BOOL(&test.integ->params, IDA_PARAM_DIAGNOSTICS) = TRUE;
	CU_ASSERT(0 == integrator_analyse(test.integ));
#ifdef ASC_IDA_USE_IDAS
	CU_ASSERT_PTR_NOT_NULL(strstr(version, "backend IDAS;"));
	CU_ASSERT(integrator_has_forward_sensitivities(test.integ));
#else
	CU_ASSERT_PTR_NOT_NULL(strstr(version, "backend IDA;"));
	CU_ASSERT(!integrator_has_forward_sensitivities(test.integ));
	CU_ASSERT_PTR_NULL(integrator_solve_forward(test.integ, 0, 4, NULL));
#endif
	ida_cleanup(&test);
}

#ifdef ASC_IDA_USE_IDAS
static void forward_setup(IntegratorSystem *sys){
	SLV_PARAM_REAL(&sys->params, IDA_PARAM_RTOL) = 1e-9;
	SLV_PARAM_REAL(&sys->params, IDA_PARAM_ATOL) = 1e-11;
	SLV_PARAM_BOOL(&sys->params, IDA_PARAM_ATOLVECT) = FALSE;
	CU_ASSERT_FATAL(0 == integrator_analyse(sys));
	ida_configure_runtime(sys, 0, 1, 4);
	integrator_set_stepzero(sys, 0);
}

static void forward_decay(int initial){
	IdaTestSystem test;
	CU_ASSERT_FATAL(!ida_test_load("test/ida/sensitivity.a4c",
			initial ? "ida_sensitivity_initial" : "ida_sensitivity", 0, &test));
	IntegratorSystem *sys = test.integ;
	struct Instance *root = GetSimulationRoot(test.siminst);
	struct Instance *x = ida_child(root, "x"), *z = ida_child(root, "z");
	struct Instance *params[] = {ida_child(root, "rate"), ida_child(root, "m"),
			initial ? ida_child(root, "u") : NULL};
	struct Instance *out[] = {z, x};
	IntegratorSensitivityRequest q = {initial ? 3 : 2, !initial, 2, params, &x, out};
	forward_setup(sys);
	IntegratorSensitivityResult *r = integrator_solve_forward(sys, 0, 4, &q);
	CU_ASSERT_PTR_NOT_NULL_FATAL(r);
	CU_ASSERT_FATAL(r->n_samples == 5 && r->n_outputs == 2 && r->n_inputs == 3);
	CU_ASSERT_DOUBLE_EQUAL(r->input_values[0], 3, 0);
	CU_ASSERT_DOUBLE_EQUAL(r->input_values[1], 1.5, 0);
	CU_ASSERT_DOUBLE_EQUAL(r->input_values[2], initial ? 1.25 : 1.5625, 0);
	for(int i = 0; i < 5; ++i){
		double t = 0.25 * i, e = exp(-2*t), y = 1.5625 * e;
		double dxdk = -t * y / 1.5, dxdm = 2 * t * y / 1.5;
		double dxdu = initial ? 2.5 * e : e;
		double *a = r->values + 6 * i;
		CU_ASSERT_DOUBLE_EQUAL(r->times[i], t, 1e-14);
		CU_ASSERT_DOUBLE_EQUAL(r->output_values[2*i], 3*y, 2e-7);
		CU_ASSERT_DOUBLE_EQUAL(r->output_values[2*i+1], y, 2e-7);
		CU_ASSERT_DOUBLE_EQUAL(a[0], y + 3 * dxdk, 2e-7);
		CU_ASSERT_DOUBLE_EQUAL(a[1], 3 * dxdm, 2e-7);
		CU_ASSERT_DOUBLE_EQUAL(a[2], 3 * dxdu, 2e-7);
		CU_ASSERT_DOUBLE_EQUAL(a[3], dxdk, 2e-7);
		CU_ASSERT_DOUBLE_EQUAL(a[4], dxdm, 2e-7);
		CU_ASSERT_DOUBLE_EQUAL(a[5], dxdu, 2e-7);
	}
	CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(x), 1.5625 * exp(-2), 2e-7);
	CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(z), 3 * 1.5625 * exp(-2), 2e-7);
	integrator_free_sensitivities(r);
	ida_free_runtime(sys);
	ida_cleanup(&test);
}

static void test_forward_prescribed(void){ forward_decay(0); }
static void test_forward_initial(void){ forward_decay(1); }

static void test_forward_rejections(void){
	IdaTestSystem test;
	CU_ASSERT_FATAL(!ida_test_load("test/ida/sensitivity.a4c", "ida_sensitivity", 0, &test));
	IntegratorSystem *sys = test.integ;
	struct Instance *root = GetSimulationRoot(test.siminst);
	struct Instance *x = ida_child(root, "x"), *z = ida_child(root, "z");
	struct Instance *k = ida_child(root, "k"), *t = ida_child(root, "t");
	struct Instance *alias[] = {k, ida_child(root, "rate")};
	IntegratorSensitivityRequest q = {1, 0, 1, &k, NULL, &x};
	forward_setup(sys);
	CU_ASSERT_PTR_NULL(integrator_solve_forward(sys, 0, 4, NULL));
	CU_ASSERT_PTR_NULL(integrator_solve_forward(sys, 0, 5, &q));
	CU_ASSERT_PTR_NULL(integrator_solve_forward(sys, 1, 4, &q));
	samplelist_set(sys->samples, 2, 0.25);
	CU_ASSERT_PTR_NULL(integrator_solve_forward(sys, 0, 4, &q));
	samplelist_set(sys->samples, 2, 0.5);
	q.n_parameters = 0;
	CU_ASSERT_PTR_NULL(integrator_solve_forward(sys, 0, 4, &q));
	q.n_parameters = 2;
	q.parameters = alias;
	CU_ASSERT_PTR_NULL(integrator_solve_forward(sys, 0, 4, &q));
	q.n_parameters = 1;
	q.parameters = &x;
	CU_ASSERT_PTR_NULL(integrator_solve_forward(sys, 0, 4, &q));
	q.parameters = &t;
	CU_ASSERT_PTR_NULL(integrator_solve_forward(sys, 0, 4, &q));
	q.parameters = &k;
	q.outputs = &k;
	CU_ASSERT_PTR_NULL(integrator_solve_forward(sys, 0, 4, &q));
	q.outputs = &x;
	q.n_initial = 1;
	q.initial_states = &z;
	CU_ASSERT_PTR_NULL(integrator_solve_forward(sys, 0, 4, &q));
	q.n_initial = 0;
	ida_set_char_option(sys, "calcic", "Y");
	CU_ASSERT_PTR_NULL(integrator_solve_forward(sys, 0, 4, &q));
	ida_set_char_option(sys, "calcic", "NONE");
	CU_ASSERT_PTR_NULL(integrator_solve_forward(sys, 0, 4, &q));
	ida_set_char_option(sys, "calcic", "YA_YDP");
	CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(t), 0, 0);

	/* Fail after IDAS has allocated its vectors, then retry on a subrange. */
	integrator_set_maxsubsteps(sys, 1);
	CU_ASSERT_PTR_NULL(integrator_solve_forward(sys, 0, 4, &q));
	CU_ASSERT_PTR_NULL(integrator_ida_enginedata(sys)->sens);
	integrator_set_maxsubsteps(sys, 1000);
	SetRealAtomValue(t, 0.25, 0);
	SetRealAtomValue(x, 1, 0);
	IntegratorSensitivityResult *r = integrator_solve_forward(sys, 1, 3, &q);
	CU_ASSERT_PTR_NOT_NULL_FATAL(r);
	CU_ASSERT_FATAL(r->n_samples == 3);
	CU_ASSERT_DOUBLE_EQUAL(r->times[0], 0.25, 1e-14);
	CU_ASSERT_DOUBLE_EQUAL(r->times[2], 0.75, 1e-14);
	CU_ASSERT_DOUBLE_EQUAL(r->output_values[0], 1, 1e-14);
	CU_ASSERT_DOUBLE_EQUAL(r->output_values[2], exp(-1), 2e-7);
	CU_ASSERT_DOUBLE_EQUAL(r->values[2], -exp(-1) / 3, 2e-7);
	integrator_free_sensitivities(r);
	CU_ASSERT_PTR_NULL(integrator_ida_enginedata(sys)->sens);

	/* Ordinary continuation must not reuse the previous request. */
	CU_ASSERT(0 == integrator_solve(sys, 3, 4));
	CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(x), exp(-1.5), 2e-7);
	ida_free_runtime(sys);
	ida_cleanup(&test);
}

static void test_forward_boundary(void){
	IdaTestSystem test;
	CU_ASSERT_FATAL(!ida_test_load("test/ida/sensitivity_events.a4c", "ida_sensitivity_switch", 1, &test));
	IntegratorSystem *sys = test.integ;
	struct Instance *root = GetSimulationRoot(test.siminst);
	struct Instance *x = ida_child(root, "x");
	struct Instance *params[] = {ida_child(root, "a"), ida_child(root, "c")};
	IntegratorSensitivityRequest q = {2, 1, 1, params, &x, &x};
	forward_setup(sys);
	IntegratorSensitivityResult *r = integrator_solve_forward(sys, 0, 4, &q);
	CU_ASSERT_PTR_NOT_NULL_FATAL(r);
	CU_ASSERT_FATAL(r->n_events == 1);
	IntegratorSensitivityEvent *e = &r->events[0];
	CU_ASSERT_STRING_EQUAL(e->name, "trip");
	CU_ASSERT_DOUBLE_EQUAL(e->time, 0.5, 1e-12);
	CU_ASSERT_DOUBLE_EQUAL(e->rate, 2, 1e-9);
	CU_ASSERT(e->direction == 1);
	CU_ASSERT_DOUBLE_EQUAL(e->dt[0], -0.25, 1e-9);
	CU_ASSERT_DOUBLE_EQUAL(e->dt[1], 0.5, 1e-9);
	CU_ASSERT_DOUBLE_EQUAL(e->dt[2], -0.5, 1e-9);
	CU_ASSERT(e->ambiguous_sample && r->sample_events[2] == 0);
	CU_ASSERT_DOUBLE_EQUAL(r->output_values[2], 1, 1e-9);
	CU_ASSERT(isnan(r->values[6]));
	CU_ASSERT_DOUBLE_EQUAL(e->limit_before[1], 0, 1e-9);
	CU_ASSERT_DOUBLE_EQUAL(e->limit_after[1], -1, 1e-9);
	CU_ASSERT_DOUBLE_EQUAL(e->event_before[1], 1, 1e-9);
	CU_ASSERT_DOUBLE_EQUAL(e->event_after[1], 1, 1e-9);
	CU_ASSERT_DOUBLE_EQUAL(r->values[12], 2, 1e-9);
	CU_ASSERT_DOUBLE_EQUAL(r->values[13], -1, 1e-9);
	CU_ASSERT_DOUBLE_EQUAL(r->values[14], 2, 1e-9);
	integrator_free_sensitivities(r);
	ida_free_runtime(sys);
	ida_cleanup(&test);
}

static void test_forward_probe(void){
	IdaTestSystem test;
	CU_ASSERT_FATAL(!ida_test_load("test/ida/sensitivity_events.a4c", "ida_sensitivity_probe", 1, &test));
	IntegratorSystem *sys = test.integ;
	struct Instance *root = GetSimulationRoot(test.siminst);
	struct Instance *z = ida_child(root, "z");
	struct Instance *p[] = {ida_child(root, "u"), ida_child(root, "k"),
			ida_child(root, "c"), ida_child(root, "r")};
	IntegratorSensitivityRequest q = {4, 0, 1, p, NULL, &z};
	forward_setup(sys);
	IntegratorSensitivityResult *r = integrator_solve_forward(sys, 0, 4, &q);
	CU_ASSERT_PTR_NOT_NULL_FATAL(r);
	CU_ASSERT_FATAL(r->n_events == 1);
	CU_ASSERT_DOUBLE_EQUAL(r->events[0].time, log(2), 1e-7);
	CU_ASSERT_DOUBLE_EQUAL(r->events[0].outputs_before[0], 2, 1e-7);
	CU_ASSERT_DOUBLE_EQUAL(r->events[0].outputs_after[0], 1.5, 1e-7);
	CU_ASSERT_DOUBLE_EQUAL(r->events[0].dt[1], -1-log(2), 1e-7);
	CU_ASSERT_DOUBLE_EQUAL(r->events[0].event_after[3], 2, 1e-7);
	double h = 0.375 * exp(2);
	const double grad[] = {2*h, 4*h, -h/2, h/0.75};
	CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(z), h, 1e-6);
	for(int j = 0; j < 4; ++j) CU_ASSERT_DOUBLE_EQUAL(r->values[16+j], grad[j], 1e-6);
	integrator_free_sensitivities(r);
	ida_free_runtime(sys);
	ida_cleanup(&test);
}

static void test_forward_event_errors(void){
	const char *models[] = {"ida_sensitivity_tie", "ida_sensitivity_flat", "ida_sensitivity_flat_direct"};
	for(int i = 0; i < 3; ++i){
		IdaTestSystem test;
		CU_ASSERT_FATAL(!ida_test_load("test/ida/sensitivity_events.a4c", models[i], 1, &test));
		IntegratorSystem *sys = test.integ;
		struct Instance *x = ida_child(GetSimulationRoot(test.siminst), "x");
		IntegratorSensitivityRequest q = {0, 1, 1, NULL, &x, &x};
		forward_setup(sys);
		IntegratorSensitivityResult *r = integrator_solve_forward(sys, 0, 4, &q);
		CU_ASSERT_PTR_NULL(r);
		integrator_free_sensitivities(r);
		CU_ASSERT(!sys->initial_mode_prepared);
		CU_ASSERT_DOUBLE_EQUAL(integrator_get_t(sys), i == 2 ? 0.5167 : 0.5, 1e-9);
		ida_free_runtime(sys);
		ida_cleanup(&test);
	}
}

static void test_forward_transfer_errors(void){
	/* A resize, a replacement differential coordinate at the same size,
	   and a reset evaluated at a kink all lack a valid tangent restart. */
	const char *models[] = {"ida_sparse_resize", "ida_sensitivity_pairs", "ida_sensitivity_hold"};
	for(int i = 0; i < 3; ++i){
		IdaTestSystem test;
		CU_ASSERT_FATAL(!ida_test_load(i ? "test/ida/sensitivity_events.a4c" : "test/ida/sparse.a4c",
				models[i], 1, &test));
		IntegratorSystem *sys = test.integ;
		struct Instance *root = GetSimulationRoot(test.siminst);
		struct Instance *x = ida_child(root, i ? "x" : "y");
		struct Instance *p = i ? ida_child(root, "a") : NULL;
		if(i == 2) SetRealAtomValue(p, 0, 0);
		IntegratorSensitivityRequest q = {i != 0, 1, 1, &p, &x, &x};
		forward_setup(sys);
		IntegratorSensitivityResult *r = integrator_solve_forward(sys, 0, 4, &q);
		CU_ASSERT_PTR_NULL(r);
		integrator_free_sensitivities(r);
		CU_ASSERT_DOUBLE_EQUAL(integrator_get_t(sys), 0.5, 1e-8);
		CU_ASSERT_PTR_NULL(integrator_ida_enginedata(sys)->sens);
		ida_free_runtime(sys);
		ida_cleanup(&test);
	}
}

static void test_forward_memory(void){
	IdaTestSystem test;
	CU_ASSERT_FATAL(!ida_test_load("test/ida/reinit.a4c", "ida_reinit_reflect", 1, &test));
	IntegratorSystem *sys = test.integ;
	struct Instance *root = GetSimulationRoot(test.siminst);
	struct Instance *out[] = {ida_child(root, "y"), ida_child(root, "v"), ida_child(root, "t_last_event")};
	struct Instance *p[] = {out[2], ida_child(root, "r")};
	IntegratorSensitivityRequest q = {2, 1, 3, p, out, out};
	CU_ASSERT_FATAL(0 == integrator_analyse(sys));
	ida_configure_runtime(sys, 0, 3, 60);
	/* Memory is a valid output, but is updated during the solve. */
	CU_ASSERT_PTR_NULL(integrator_solve_forward(sys, 0, 60, &q));
	p[0] = ida_child(root, "e");
	IntegratorSensitivityResult *r = integrator_solve_forward(sys, 0, 60, &q);
	CU_ASSERT_PTR_NOT_NULL_FATAL(r);
	CU_ASSERT_FATAL(r->n_events == 1);
	CU_ASSERT_DOUBLE_EQUAL(r->events[0].time, 1, 1e-8);
	CU_ASSERT_FATAL(r->events[0].n_actions == 2);
	CU_ASSERT_STRING_EQUAL(r->events[0].actions[1].target, "t_last_event");
	const double expected[] = {2, 2, -1, 1, 0, 0, 0, -1, 1};
	for(int j = 0; j < 9; ++j) CU_ASSERT_DOUBLE_EQUAL(r->values[60*9+j], expected[j], 1e-6);
	integrator_free_sensitivities(r);
	ida_free_runtime(sys);
	ida_cleanup(&test);
}

static void test_forward_rebound(void){
	IdaTestSystem test;
	CU_ASSERT_FATAL(!ida_test_load("johnpye/dyn/ideal_rebound.a4c", "ideal_rebound", 1, &test));
	IntegratorSystem *sys = test.integ;
	struct Instance *root = GetSimulationRoot(test.siminst);
	struct Instance *out[] = {ida_child(root, "y"), ida_child(root, "v"), ida_child(root, "t_last_event")};
	struct Instance *p = ida_child(root, "e");
	IntegratorSensitivityRequest q = {1, 1, 3, &p, out, out};
	SLV_PARAM_REAL(&sys->params, IDA_PARAM_RTOL) = 1e-10;
	SLV_PARAM_REAL(&sys->params, IDA_PARAM_ATOL) = 1e-12;
	SLV_PARAM_BOOL(&sys->params, IDA_PARAM_ATOLVECT) = FALSE;
	CU_ASSERT_FATAL(0 == integrator_analyse(sys));
	ida_configure_runtime(sys, 0, 3, 60);
	integrator_set_stepzero(sys, 0);
	IntegratorSensitivityResult *r = integrator_solve_forward(sys, 0, 60, &q);
	CU_ASSERT_PTR_NOT_NULL_FATAL(r);
	double g = 9.81, e = 0.8, first = sqrt(3/g), t = first, dt = 0;
	CU_ASSERT_FATAL(r->n_events == 8);
	for(int n = 1; n <= 4; ++n){
		IntegratorSensitivityEvent *hit = &r->events[2*n-2], *top = hit+1;
		double v = g*first*pow(e,n), dv = n*v/e;
		CU_ASSERT_STRING_EQUAL(hit->name, "floor_contact");
		CU_ASSERT_STRING_EQUAL(top->name, "falling");
		CU_ASSERT_FATAL(hit->n_actions == 4);
		CU_ASSERT_STRING_EQUAL(hit->actions[0].target, "mode");
		CU_ASSERT_STRING_EQUAL(hit->actions[1].target, "v");
		CU_ASSERT(hit->actions[0].iteration < hit->actions[1].iteration);
		CU_ASSERT(top->n_actions == 0);
		CU_ASSERT_DOUBLE_EQUAL(hit->time, t, 1e-8);
		CU_ASSERT_DOUBLE_EQUAL(hit->outputs_before[1], -v/e, 2e-6);
		CU_ASSERT_DOUBLE_EQUAL(hit->outputs_after[1], v, 2e-6);
		CU_ASSERT_DOUBLE_EQUAL(hit->outputs_after[2], t, 1e-8);
		CU_ASSERT_DOUBLE_EQUAL(top->outputs_before[2], t, 1e-8);
		CU_ASSERT_DOUBLE_EQUAL(top->outputs_after[2], t, 1e-8);
		CU_ASSERT_DOUBLE_EQUAL(hit->dt[0], dt, 2e-6);
		CU_ASSERT_DOUBLE_EQUAL(hit->dt[1], t/3, 2e-6);
		CU_ASSERT_DOUBLE_EQUAL(hit->event_after[2], dv, 2e-6);
		CU_ASSERT_DOUBLE_EQUAL(hit->event_after[3], v/3, 2e-6);
		CU_ASSERT_DOUBLE_EQUAL(hit->event_after[4], dt, 2e-6);
		CU_ASSERT_DOUBLE_EQUAL(hit->event_after[5], t/3, 2e-6);
		CU_ASSERT_DOUBLE_EQUAL(top->time, t+v/g, 1e-8);
		CU_ASSERT_DOUBLE_EQUAL(top->dt[0], dt+dv/g, 2e-6);
		if(n == 4){
			CU_ASSERT_DOUBLE_EQUAL(r->values[60*6+2], dv+g*dt, 2e-6);
			CU_ASSERT_DOUBLE_EQUAL(r->values[60*6+4], dt, 2e-6);
		}
		t += 2*v/g;
		dt += 2*dv/g;
	}
	integrator_free_sensitivities(r);
	ida_free_runtime(sys);
	ida_cleanup(&test);
}

static void test_forward_cascade(void){
	IdaTestSystem test;
	CU_ASSERT_FATAL(!ida_test_load("test/ida/sensitivity_events.a4c", "ida_sensitivity_cascade", 1, &test));
	IntegratorSystem *sys = test.integ;
	struct Instance *root = GetSimulationRoot(test.siminst);
	struct Instance *p[] = {ida_child(root, "c"), ida_child(root, "r")};
	struct Instance *out[] = {ida_child(root, "x"), ida_child(root, "seen"), ida_child(root, "old")};
	IntegratorSensitivityRequest q = {2, 0, 3, p, NULL, out};
	forward_setup(sys);
	IntegratorSensitivityResult *r = integrator_solve_forward(sys, 0, 4, &q);
	CU_ASSERT_PTR_NOT_NULL_FATAL(r);
	CU_ASSERT_FATAL(r->n_events == 1 && r->events[0].n_actions == 6);
	CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(out[1]), 7.0625, 1e-9);
	CU_ASSERT_DOUBLE_EQUAL(RealAtomValue(out[2]), 1.5, 1e-9);
	ida_free_runtime(sys);
	ida_cleanup(&test);
	/* The event record owns the names as well as the numerical data. */
	CU_ASSERT_STRING_EQUAL(r->events[0].name, "trip");
	CU_ASSERT_STRING_EQUAL(r->events[0].actions[0].target, "held");
	CU_ASSERT_STRING_EQUAL(r->events[0].actions[4].target, "seen");
	CU_ASSERT_EQUAL(r->events[0].actions[4].iteration, 1);
	const double expected[] = {11, 7, 11.5, 3.75, 0, 2};
	for(int k = 0; k < 6; ++k) CU_ASSERT_DOUBLE_EQUAL(r->values[24+k], expected[k], 1e-8);
	integrator_free_sensitivities(r);
}

static void test_forward_incidence(void){
	for(int absent = 0; absent <= 1; ++absent){
		IdaTestSystem test;
		CU_ASSERT_FATAL(!ida_test_load("test/ida/sensitivity_events.a4c", "ida_sensitivity_incidence", 1, &test));
		IntegratorSystem *sys = test.integ;
		struct Instance *root = GetSimulationRoot(test.siminst);
		struct Instance *p = ida_child(root, "a"), *x = ida_child(root, "x");
		struct Instance *out = ida_child(root, absent ? "left" : "sample");
		IntegratorSensitivityRequest q = {1, 1, 1, &p, &x, &out};
		forward_setup(sys);
		IntegratorSensitivityResult *r = integrator_solve_forward(sys, 0, 4, &q);
		if(absent){
			CU_ASSERT_PTR_NULL(r);
			CU_ASSERT_DOUBLE_EQUAL(integrator_get_t(sys), 0.5, 1e-10);
		}else{
			CU_ASSERT_PTR_NOT_NULL_FATAL(r);
			CU_ASSERT_DOUBLE_EQUAL(r->values[2], 2.5, 1e-8);
			CU_ASSERT_DOUBLE_EQUAL(r->values[3], 2, 1e-8);
			CU_ASSERT_DOUBLE_EQUAL(r->values[8], 4.5, 1e-8);
			CU_ASSERT_DOUBLE_EQUAL(r->values[9], 4.5, 1e-8);
		}
		integrator_free_sensitivities(r);
		ida_free_runtime(sys);
		ida_cleanup(&test);
	}
}

static void test_forward_initial_retry(void){
	IdaTestSystem test;
	CU_ASSERT_FATAL(!ida_test_load("test/ida/sensitivity.a4c", "ida_sensitivity_nonlinear", 0, &test));
	IntegratorSystem *sys = test.integ;
	struct Instance *root = GetSimulationRoot(test.siminst);
	struct Instance *x = ida_child(root, "x"), *u = ida_child(root, "u");
	IntegratorSensitivityRequest q = {1, 1, 1, &u, &x, &x};
	forward_setup(sys);
	/* INITIAL determines x. It cannot also be a prescribed input. */
	CU_ASSERT_PTR_NULL(integrator_solve_forward(sys, 0, 4, &q));
	q.n_initial = 0;
	/* x^2 = u at u = x = 0 has a solution but no finite derivative. */
	SetRealAtomValue(ida_child(root, "a"), 0, 0);
	SetRealAtomValue(u, 0, 0);
	SetRealAtomValue(x, 0, 0);
	CU_ASSERT_PTR_NULL(integrator_solve_forward(sys, 0, 4, &q));
	CU_ASSERT(!sys->initial_mode_prepared);
	CU_ASSERT_PTR_NULL(integrator_ida_enginedata(sys)->sens);
	SetRealAtomValue(u, 1, 0);
	SetRealAtomValue(x, 1, 0);
	IntegratorSensitivityResult *r = integrator_solve_forward(sys, 0, 4, &q);
	CU_ASSERT_PTR_NOT_NULL_FATAL(r);
	CU_ASSERT_DOUBLE_EQUAL(r->values[0], 0.5, 2e-7);
	CU_ASSERT_DOUBLE_EQUAL(r->values[4], 0.5 * exp(-0.7), 2e-7);
	integrator_free_sensitivities(r);
	ida_free_runtime(sys);
	ida_cleanup(&test);
}

static void test_forward_oscillator(void){
	IdaTestSystem test;
	CU_ASSERT_FATAL(!ida_test_load("test/ida/shm.a4c", "shm", 0, &test));
	IntegratorSystem *sys = test.integ;
	struct Instance *root = GetSimulationRoot(test.siminst);
	struct Instance *initial[] = {ida_child(root, "v"), ida_child(root, "x")};
	struct Instance *out[] = {initial[1], initial[0]};
	IntegratorSensitivityRequest q = {0, 2, 2, NULL, initial, out};
	forward_setup(sys);
	IntegratorSensitivityResult *r = integrator_solve_forward(sys, 0, 4, &q);
	CU_ASSERT_PTR_NOT_NULL_FATAL(r);
	for(int i = 0; i < 5; ++i){
		double t = 0.25 * i;
		double *a = r->values + i * 4;
		CU_ASSERT_DOUBLE_EQUAL(a[0], sin(t), 2e-7);
		CU_ASSERT_DOUBLE_EQUAL(a[1], cos(t), 2e-7);
		CU_ASSERT_DOUBLE_EQUAL(a[2], cos(t), 2e-7);
		CU_ASSERT_DOUBLE_EQUAL(a[3], -sin(t), 2e-7);
	}
	integrator_free_sensitivities(r);
	ida_free_runtime(sys);
	ida_cleanup(&test);
}

static void test_forward_forcing(void){
	IdaTestSystem test;
	CU_ASSERT_FATAL(!ida_test_load("test/ida/sensitivity.a4c", "ida_sensitivity_forcing", 0, &test));
	IntegratorSystem *sys = test.integ;
	struct Instance *root = GetSimulationRoot(test.siminst);
	struct Instance *x = ida_child(root, "x");
	struct Instance *params[] = {ida_child(root, "a"), ida_child(root, "b"),
			ida_child(root, "c"), ida_child(root, "d")};
	IntegratorSensitivityRequest q = {4, 0, 1, params, NULL, &x};
	forward_setup(sys);
	IntegratorSensitivityResult *r = integrator_solve_forward(sys, 0, 4, &q);
	CU_ASSERT_PTR_NOT_NULL_FATAL(r);
	for(int i = 0; i < 5; ++i){
		for(int j = 0; j < 4; ++j){
			double expected = pow(i * 0.25, j + 1) / (j + 1);
			CU_ASSERT_DOUBLE_EQUAL(r->values[i * 4 + j], expected, 2e-7);
		}
	}
	integrator_free_sensitivities(r);
	/* A linear nominal trajectory still has curved sensitivities. IDAS
	   can remain at low order here, requiring more internal steps. */
	SetRealAtomValue(params[3], 0, 0);
	SetRealAtomValue(x, 0, 0);
	integrator_set_t(sys, 0);
	SLV_PARAM_REAL(&sys->params, IDA_PARAM_RTOL) = 1e-6;
	SLV_PARAM_REAL(&sys->params, IDA_PARAM_ATOL) = 1e-8;
	integrator_set_maxsubsteps(sys, 10000);
	r = integrator_solve_forward(sys, 0, 4, &q);
	CU_ASSERT_PTR_NOT_NULL_FATAL(r);
	for(int j = 0; j < 4; ++j){
		CU_ASSERT_DOUBLE_EQUAL(r->values[16 + j], 1.0 / (j + 1), 1.5e-4);
	}
	integrator_free_sensitivities(r);
	ida_free_runtime(sys);
	ida_cleanup(&test);
}

#endif /* ASC_IDA_USE_IDAS */

static void test_auto_policy(void){
    CU_ASSERT(!ida_auto_use_klu(63, 63));
    CU_ASSERT(ida_auto_use_klu(64, 64));
    CU_ASSERT(ida_auto_use_klu(64, 409));
    CU_ASSERT(!ida_auto_use_klu(64, 410));
    CU_ASSERT(ida_auto_use_klu(100, 1000)); /* Exactly 10%. */
    CU_ASSERT(!ida_auto_use_klu(100, 1001));
    CU_ASSERT(ida_auto_use_klu(100000, 100000)); /* n*n must not overflow int. */
}

static int auto_seen_modes;
static int auto_reported_reasons;
static const char *auto_test_solver;
static int auto_test_autodiff;
static int ida_auto_message(ERROR_REPORTER_CALLBACK_ARGS){
    char msg[512];
    va_list copy;
    va_copy(copy, args);
    vsnprintf(msg, sizeof(msg), fmt, copy);
    va_end(copy);
    if(strstr(msg, "IDA AUTO selected")){
        CU_ASSERT(sev == ASC_PROG_NOTE);
        if(strstr(msg, "sparse (KLU)") && strstr(msg, "at most 10%")) auto_reported_reasons |= 1;
        if(strstr(msg, "dense (DENSE)") && strstr(msg, "exceeds 10%")) auto_reported_reasons |= 2;
        if(strstr(msg, "dense (DENSE)") && strstr(msg, "autodiff is disabled")) auto_reported_reasons |= 4;
        if(strstr(msg, "dense (DENSE)") && strstr(msg, "not available")) auto_reported_reasons |= 8;
        if(strstr(msg, "dense (DENSE)") && strstr(msg, "below the 64-unknown")) auto_reported_reasons |= 16;
    }
    return error_reporter_default_callback(sev, filename, line, funcname, fmt, args);
}
static int ida_auto_report(struct IntegratorSystemStruct *integ){
    IntegratorIdaData *d = integ->enginedata;
    double t = integrator_get_t(integ);
    int phase = t < 0.2 ? 1 : (t > 0.3 && t < 0.7 ? 2 : (t > 0.8 ? 4 : 0));
    int want_sparse = 0;
    if(!phase) return 0; /* Avoid observing the old mode exactly at an event. */
#ifdef ASC_IDA_KLU
    want_sparse = strcmp(auto_test_solver, "KLU") == 0
        || (strcmp(auto_test_solver, "AUTO") == 0 && auto_test_autodiff && phase != 2);
#endif
    CU_ASSERT_PTR_NOT_NULL(d->matrix);
    if(d->matrix){
        CU_ASSERT(SUNMatGetID(d->matrix) == (want_sparse ? SUNMATRIX_SPARSE : SUNMATRIX_DENSE));
    }
    auto_seen_modes |= phase;
    return 0;
}

static void ida_test_auto_switch(const char *solver, int autodiff){
    IdaTestSystem testsys;
    IntegratorReporter reporter = test_ida_reporter;
    const char *selected, *reason;
    size_t nnz;
    if(ida_test_load("test/ida/auto.a4c", "ida_auto_switch", 1, &testsys)) return;
    CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
    CU_ASSERT(testsys.integ->n_y == 64);
    ida_set_char_option(testsys.integ, "linsolver", solver);
    SLV_PARAM_BOOL(&testsys.integ->params, ida_find_param(&testsys.integ->params, "autodiff")) = autodiff;
    SLV_PARAM_BOOL(&testsys.integ->params, ida_find_param(&testsys.integ->params, "atolvect")) = FALSE;
    SLV_PARAM_REAL(&testsys.integ->params, ida_find_param(&testsys.integ->params, "atol")) = 1e-8;
    SLV_PARAM_REAL(&testsys.integ->params, ida_find_param(&testsys.integ->params, "rtol")) = 1e-8;
    CU_ASSERT_FATAL(0 == ida_load_rellist(testsys.integ));
    CU_ASSERT_FATAL(0 == ida_auto_select(testsys.integ, autodiff, &selected, &reason, &nnz));
#ifdef ASC_IDA_KLU
    CU_ASSERT_STRING_EQUAL(selected, autodiff ? "KLU" : "DENSE");
    CU_ASSERT_STRING_EQUAL(reason, autodiff ? "sparse-pattern" : "finite-difference");
    if(autodiff) CU_ASSERT(nnz == 64); /* State and derivative share each diagonal. */
#else
    CU_ASSERT_STRING_EQUAL(selected, "DENSE");
    CU_ASSERT_STRING_EQUAL(reason, "no-klu");
#endif
    ida_configure_runtime(testsys.integ, 0, 1, 20);
    reporter.write_obs = ida_auto_report;
    integrator_set_reporter(testsys.integ, &reporter);
    auto_seen_modes = 0;
    auto_test_solver = solver;
    auto_test_autodiff = autodiff;
    auto_reported_reasons = 0;
    error_reporter_set_callback(ida_auto_message);
    int result = integrator_solve(testsys.integ, 0, 20);
    error_reporter_set_callback(NULL);
    CU_ASSERT_FATAL(0 == result);
    if(strcmp(solver, "AUTO") == 0){
#ifdef ASC_IDA_KLU
        CU_ASSERT(auto_reported_reasons == (autodiff ? 3 : 4));
#else
        CU_ASSERT(auto_reported_reasons == 8);
#endif
    }else{
        CU_ASSERT(auto_reported_reasons == 0);
    }
    CU_ASSERT(auto_seen_modes == 7);
    for(int i = 0; i < testsys.integ->n_y; ++i){
        CU_ASSERT_DOUBLE_EQUAL(var_value(testsys.integ->y[i]), exp(-1), 1e-6);
    }
    CU_ASSERT_STRING_EQUAL(SLV_PARAM_CHAR(&testsys.integ->params, ida_find_param(&testsys.integ->params, "linsolver")), solver);
    ida_free_runtime(testsys.integ);
    ida_cleanup(&testsys);
}

static void test_auto_switch(void){ ida_test_auto_switch("AUTO", TRUE); }
static void test_auto_finite_difference(void){ ida_test_auto_switch("AUTO", FALSE); }
static void test_auto_dense_override(void){ ida_test_auto_switch("DENSE", TRUE); }

static void test_auto_small(void){
    IdaTestSystem testsys;
    const char *solver, *reason;
    size_t nnz;
    if(ida_test_load("test/ida/sparse.a4c", "ida_sparse_values", 0, &testsys)) return;
    CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
    CU_ASSERT_FATAL(0 == ida_auto_select(testsys.integ, TRUE, &solver, &reason, &nnz));
    CU_ASSERT_STRING_EQUAL(solver, "DENSE");
#ifdef ASC_IDA_KLU
    CU_ASSERT_STRING_EQUAL(reason, "small-system");
#else
    CU_ASSERT_STRING_EQUAL(reason, "no-klu");
#endif
    ida_set_char_option(testsys.integ, "linsolver", "AUTO");
    ida_configure_runtime(testsys.integ, 0, 1, 20);
    auto_reported_reasons = 0;
    error_reporter_set_callback(ida_auto_message);
    int result = integrator_solve(testsys.integ, 0, 20);
    error_reporter_set_callback(NULL);
    CU_ASSERT(result == 0);
#ifdef ASC_IDA_KLU
    CU_ASSERT(auto_reported_reasons == 16);
#else
    CU_ASSERT(auto_reported_reasons == 8);
#endif
    ida_free_runtime(testsys.integ);
    ida_cleanup(&testsys);
}

static void test_resize_rejected(void){
    IdaTestSystem testsys;
    if(ida_test_load("test/ida/sparse.a4c", "ida_sparse_resize", 1, &testsys)) return;
    CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
    CU_ASSERT(testsys.integ->n_y == 2);
    ida_configure_runtime(testsys.integ, 0, 1, 20);
    CU_ASSERT(integrator_solve(testsys.integ, 0, 20) != 0);
    CU_ASSERT(testsys.integ->n_y == 3);
    CU_ASSERT_DOUBLE_EQUAL(integrator_get_t(testsys.integ), 0.5, 1e-6);
    ida_free_runtime(testsys.integ);
    ida_cleanup(&testsys);
}

static void test_klu_unsupported(void){
    IdaTestSystem testsys;
    int i, result;
    if(ida_test_load("test/ida/sparse.a4c", "ida_sparse_values", 0, &testsys)) return;
    CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
    ida_set_char_option(testsys.integ, "linsolver", "KLU");
    for(i = 0; i < testsys.integ->params.num_parms; ++i){
        struct slv_parameter *p = &testsys.integ->params.parms[i];
        if(strcmp(p->name, "autodiff") == 0) SLV_PARAM_BOOL(&(testsys.integ->params), i) = FALSE;
    }
    ida_configure_runtime(testsys.integ, 0, 1, 20);
    result = integrator_solve(testsys.integ, 0, 20);
    CU_ASSERT(result != 0);
    /* Retry on the same engine after setup failure. */
    ida_set_char_option(testsys.integ, "linsolver", "DENSE");
    CU_ASSERT(0 == integrator_solve(testsys.integ, 0, 20));
    ida_free_runtime(testsys.integ);
    ida_cleanup(&testsys);
}

#ifdef ASC_IDA_KLU
static void test_klu_pivot_recovery(void){
    IdaTestSystem testsys;
    if(ida_test_load("test/ida/sparse.a4c", "ida_sparse_values", 0, &testsys)) return;
    CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
    IntegratorIdaData *d = testsys.integ->enginedata;
    N_Vector x = ida_bnd_new_zero_NV(testsys.integ, 2);
    N_Vector b = ida_bnd_new_zero_NV(testsys.integ, 2);
#if SUNDIALS_VERSION_MAJOR >= 6
    SUNMatrix a = SUNSparseMatrix(2, 2, 4, CSC_MAT, d->sunctx);
    SUNLinearSolver s = SUNLinSol_KLU(x, a, d->sunctx);
#else
    SUNMatrix a = SUNSparseMatrix(2, 2, 4, CSC_MAT);
    SUNLinearSolver s = SUNLinSol_KLU(x, a);
#endif
    CU_ASSERT_PTR_NOT_NULL_FATAL(a);
    CU_ASSERT_PTR_NOT_NULL_FATAL(s);
    s->ops->setup = ida_klu_setup;
    SM_INDEXPTRS_S(a)[0] = 0; SM_INDEXPTRS_S(a)[1] = 2; SM_INDEXPTRS_S(a)[2] = 4;
    SM_INDEXVALS_S(a)[0] = 0; SM_INDEXVALS_S(a)[1] = 1;
    SM_INDEXVALS_S(a)[2] = 0; SM_INDEXVALS_S(a)[3] = 1;
    /* [[1,1],[1,2]] chooses a diagonal pivot. */
    SM_DATA_S(a)[0] = 1; SM_DATA_S(a)[1] = 1;
    SM_DATA_S(a)[2] = 1; SM_DATA_S(a)[3] = 2;
    CU_ASSERT_FATAL(SUNLinSolInitialize(s) == SUNLS_SUCCESS);
    CU_ASSERT_FATAL(SUNLinSolSetup(s, a) == SUNLS_SUCCESS);
    sun_klu_symbolic *symbolic = SUNLinSol_KLUGetSymbolic(s);
    /* [[0,1],[1,2]] is nonsingular, but its old first pivot is zero. */
    SM_DATA_S(a)[0] = 0;
    CU_ASSERT(SUNLinSolSetup_KLU(s, a) == SUNLS_PACKAGE_FAIL_REC);
    CU_ASSERT(SUNLinSol_KLUGetCommon(s)->status == KLU_SINGULAR);
    CU_ASSERT_FATAL(SUNLinSolSetup(s, a) == SUNLS_SUCCESS);
    CU_ASSERT(SUNLinSolLastFlag(s) == SUNLS_SUCCESS);
    CU_ASSERT(SUNLinSol_KLUGetSymbolic(s) == symbolic);
    CU_ASSERT(SM_DATA_S(a)[0] == 0); /* No perturbation of the matrix. */
    NV_Ith_S(b, 0) = 1; NV_Ith_S(b, 1) = 3;
    CU_ASSERT_FATAL(SUNLinSolSolve(s, a, x, b, 0) == SUNLS_SUCCESS);
    CU_ASSERT_DOUBLE_EQUAL(NV_Ith_S(x, 0), 1, 1e-14);
    CU_ASSERT_DOUBLE_EQUAL(NV_Ith_S(x, 1), 1, 1e-14);
    /* A genuinely singular trial stays recoverable; it must not be accepted. */
    SM_DATA_S(a)[2] = 0;
    CU_ASSERT(SUNLinSolSetup(s, a) == SUNLS_PACKAGE_FAIL_REC);
    CU_ASSERT(SUNLinSolLastFlag(s) == SUNLS_PACKAGE_FAIL_REC);
    CU_ASSERT(SUNLinSol_KLUGetCommon(s)->status == KLU_SINGULAR);
    /* IDA may retry a different matrix after the failed fresh factorization. */
    SM_DATA_S(a)[0] = 1; SM_DATA_S(a)[2] = 1;
    CU_ASSERT_FATAL(SUNLinSolSetup(s, a) == SUNLS_SUCCESS);
    NV_Ith_S(b, 0) = 2;
    CU_ASSERT_FATAL(SUNLinSolSolve(s, a, x, b, 0) == SUNLS_SUCCESS);
    CU_ASSERT_DOUBLE_EQUAL(NV_Ith_S(x, 0), 1, 1e-14);
    CU_ASSERT_DOUBLE_EQUAL(NV_Ith_S(x, 1), 1, 1e-14);
    SUNLinSolFree(s); SUNMatDestroy(a); N_VDestroy(x); N_VDestroy(b);
    ida_cleanup(&testsys);
}

static void test_auto_klu_override(void){ ida_test_auto_switch("KLU", TRUE); }
static void test_sparse_entries(void){
    IdaTestSystem testsys;
    IntegratorIdaData *d;
    N_Vector y, yp;
    SUNMatrix dense;
    int pass, i, j;
    sunindextype nnz;
    if(ida_test_load("test/ida/sparse.a4c", "ida_sparse_values", 0, &testsys)) return;
    CU_ASSERT_FATAL(0 == integrator_analyse(testsys.integ));
    CU_ASSERT_FATAL(0 == ida_load_rellist(testsys.integ));
    d = testsys.integ->enginedata;
    size_t structural_nnz;
    CU_ASSERT_FATAL(0 == ida_sparse_count(testsys.integ, &structural_nnz));
    CU_ASSERT(structural_nnz == 4); /* Counts structural zeros, merging y and y'. */
    CU_ASSERT_FATAL(0 == ida_sparse_build(testsys.integ));
    nnz = SM_NNZ_S(d->matrix);
    CU_ASSERT(nnz == 4); /* Includes two numerically zero entries initially. */
    y = ida_bnd_new_zero_NV(testsys.integ, testsys.integ->n_y);
    yp = ida_bnd_new_zero_NV(testsys.integ, testsys.integ->n_y);
#if SUNDIALS_VERSION_MAJOR >= 6
    dense = SUNDenseMatrix(testsys.integ->n_y, testsys.integ->n_y, d->sunctx);
#else
    dense = SUNDenseMatrix(testsys.integ->n_y, testsys.integ->n_y);
#endif
    for(pass = 0; pass < 6; ++pass){
        realtype cj = pass % 3 == 0 ? 0.0 : (pass % 3 == 1 ? 1.0 : 1000.0);
        for(i = 0; i < testsys.integ->n_y; ++i) NV_Ith_S(y, i) = pass < 3 ? 0 : 1;
        SUNMatZero(dense);
        SUNMatZero(d->matrix);
        CU_ASSERT_FATAL(0 == integrator_ida_djex(0, cj, y, yp, NULL, dense, testsys.integ, NULL, NULL, NULL));
        CU_ASSERT_FATAL(0 == ida_sparse_jac(0, cj, y, yp, NULL, d->matrix, testsys.integ, NULL, NULL, NULL));
        CU_ASSERT(SM_NNZ_S(d->matrix) == nnz);
        CU_ASSERT(SM_INDEXPTRS_S(d->matrix)[testsys.integ->n_y] == nnz);
        for(j = 0; j < testsys.integ->n_y; ++j){
            for(i = 0; i < testsys.integ->n_y; ++i){
                realtype value = 0;
                for(sunindextype k = SM_INDEXPTRS_S(d->matrix)[j]; k < SM_INDEXPTRS_S(d->matrix)[j+1]; ++k){
                    if(SM_INDEXVALS_S(d->matrix)[k] == i) value = SM_DATA_S(d->matrix)[k];
                }
                CU_ASSERT_DOUBLE_EQUAL(value, SM_ELEMENT_D(dense, i, j), 1e-12);
            }
        }
    }
    SUNMatDestroy(dense); N_VDestroy(y); N_VDestroy(yp);
    ida_cleanup(&testsys);
}
#define INTERNAL_KLU_TESTS(T) T(sparse_entries) T(auto_klu_override) T(klu_pivot_recovery)
#else
#define INTERNAL_KLU_TESTS(T)
#endif
#define INTERNAL_IDA_TESTS(T) T(forward_backend) T(event_expr_stack) T(report_times) T(default_report_budget) \
    T(resize_rejected) T(klu_unsupported) \
    T(auto_policy) T(auto_small) T(auto_switch) T(auto_finite_difference) T(auto_dense_override) INTERNAL_KLU_TESTS(T)
#else
#define INTERNAL_IDA_TESTS(T)
#endif

/* Keep the same IDAS tests selectable even in plain IDA and no-IDA builds. */
#define FORWARD_TESTS(T) T(forward_prescribed) T(forward_initial) T(forward_rejections) \
		T(forward_boundary) T(forward_probe) T(forward_event_errors) \
		T(forward_transfer_errors) T(forward_memory) T(forward_rebound) T(forward_cascade) T(forward_incidence) \
		T(forward_initial_retry) T(forward_oscillator) T(forward_forcing)

#ifndef ASC_IDA_USE_IDAS
#define SKIP_IDAS_TEST(NAME) \
	static void test_##NAME(void){ CU_SKIP("IDAS was not selected at build time."); }
FORWARD_TESTS(SKIP_IDAS_TEST)
#undef SKIP_IDAS_TEST
#endif

#define TESTS(T) \
	INTERNAL_IDA_TESTS(T) \
	FORWARD_TESTS(T) \
	T(sparse_incidence_switch) \
	T(trial_bound_reporting) \
	T(trial_bound_terminal_failure) \
	T(shm) \
	T(boundary) \
	T(integ1) \
	T(reinit_reflect) \
	T(reinit_discrete_sawtooth) \
	T(multi_boundary_same_direction) \
	T(event_side_rising_strict) \
	T(event_side_rising_inclusive) \
	T(event_side_falling_strict) \
	T(event_side_falling_inclusive) \
	T(event_side_cluster_limit) \
	T(event_side_cluster_strict) \
	T(event_side_cluster_inclusive) \
	T(close_event_rising_inclusive) \
	T(close_event_falling_strict) \
	T(close_event_recross_rising) \
	T(close_event_recross_falling) \
	T(guard_truth_modes) \
	T(close_event_rising_strict) \
	T(close_event_falling_inclusive) \
	T(close_event_rising_zero_tol) \
	T(close_event_falling_zero_tol) \
	T(event_side_mixed) \
	T(event_side_repeated_gt) \
	T(event_side_repeated_ge) \
	T(event_side_repeated_lt) \
	T(event_side_repeated_le) \
	T(event_side_reset_gt) \
	T(event_side_reset_ge) \
	T(event_side_reset_lt) \
	T(event_side_reset_le) \
	T(event_side_reset_small) \
	T(event_side_reset_default_tol) \
	T(event_side_reset_zero_tol) \
	T(reinit_boolean_latch) \
	T(reinit_boolean_cascade) \
	T(reinit_algebraic_target_rejected) \
	T(reinit_indep_target_rejected) \
	T(reinit_derivative_target_rejected) \
	T(reinit_boolean_rhs_type_rejected) \
	T(reinit_real_rhs_type_rejected) \
	T(reinit_integer_mode_switch) \
	T(reinit_symbol_mode_switch) \
	T(switchto_integer_mode) \
	T(switchto_symbol_mode) \
	T(switchto_selector_mode) \
	T(switchto_selector_direct_guard) \
	T(switchto_selector_bad_switch_rejected) \
	T(switchto_selector_bad_case_rejected) \
	T(switchto_selector_bad_default_rejected) \
	T(switchto_nonselector_default_rejected) \
	T(switchto_selector_structure_change_detected) \
	T(when_integer_initial_case) \
	T(when_symbol_initial_case) \
	T(when_case_if_rejected_for_ida) \
	T(when_applies_if_rejected_for_ida) \
	T(example_ideal_rebound) \
	T(example_ideal_rebound_zeno_stop) \
	T(example_resting_rebound) \
	T(example_overflowing_weir) \
	T(example_lengthening_sawtooth) \
	T(nonsquare_reports_squareness_guidance) \
	T(high_index) \
	T(pantelides_pendulum_high_index) \
	T(pantelides_reactor_high_index) \
		T(initial_decay) \
		T(initial_shm) \
		T(initial_hier_decay) \
		T(initial_hier_array_decay_build_failure) \
		T(initial_hier_array_decay_same_t) \
		T(initial_hier_array_decay_param_t) \
		T(initial_dae) \
	T(initial_bad_overdetermined) \
	T(initial_alias_binding_bug) \
	T(initial_retained_client) \
	T(initial_failure_retry) \
	T(initial_temporary_client) \
	T(initial_temporary_client_retry) \
	T(initial_when_defaults) \
	T(working_list_growth)

REGISTER_TESTS_SIMPLE(integrator_ida, TESTS)
