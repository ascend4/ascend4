#include "integrator.h"
#include "integratorreporter.h"
#include "solverparameters.h"
extern "C"{
#include <ascend/system/rel.h>
#include <ascend/system/slv_client.h>
#include <ascend/system/var.h>
}
#include <stdexcept>
#include <sstream>
#include <cmath>
#include <climits>
using namespace std;

// #define DESTROY_DEBUG

#ifdef INTEGRATOR_DEBUG
# define MSG CONSOLE_DEBUG
#else
# define MSG(...)
#endif

/**
	'creating' an integrator in the context of the GUI just means an object
	we can store the parameters that will be later sent to the underlying
	C-code API.

	@TODO at present the integrator requires a slv_system_t. This is the wrong
	way around.
*/
Integrator::Integrator(Simulation &simulation)
		: simulation(simulation)
{
	// create the C-level object
	this->blsys = integrator_new(simulation.getSystem(),simulation.getModel().getInternalType());

	samplelist = NULL;

	// set default steps
	setMinSubStep(0);
	setMaxSubStep(0);
	setMaxSubSteps(0);
	setInitialSubStep(0);

	/* we *don't* initialise a reporter here, cause we don't want to own it */
}

Integrator::~Integrator(){
#ifdef DESTROY_DEBUG
	CONSOLE_DEBUG("DESTROYING Integrator (C++) at %p",this);
	CONSOLE_DEBUG("DESTROYING IntegratorSystem at %p",blsys);
#endif
	integrator_free(blsys);
#ifdef DESTROY_DEBUG
	CONSOLE_DEBUG("done");
	CONSOLE_DEBUG("DESTROYING samplelist at %p",samplelist);
#endif
	if(samplelist)samplelist_free(samplelist);
}

SolverParameters
Integrator::getParameters() const{
	SolverParameters params;
	int res = integrator_params_get(blsys,&(params.getInternalType() ) );
	if(res)throw runtime_error("Failed to get integrator parameters");
	return params;
}

void
Integrator::setParameters(const SolverParameters &params){
	int res = integrator_params_set(blsys,&(params.getInternalTypeConst() ) );
	if(res)throw runtime_error("Failed to set integrator parameters");
}

void
Integrator::setReporter(IntegratorReporterCxx *reporter){
	blsys->clientdata = reporter; /* this *is* necessary, as well as the following */
	integrator_set_reporter(blsys,reporter->getInternalType());
}

void
Integrator::clearObservedInstances(){
	observed_instances.clear();
	if(integrator_set_observed_instances(blsys, NULL, 0)){
		throw runtime_error("Failed to clear explicit observed instances");
	}
}

void
Integrator::addObservedInstance(const Instanc &inst){
	std::vector<struct Instance *> raw;
	observed_instances.push_back(inst.getInternalType());
	raw = observed_instances;
	if(integrator_set_observed_instances(blsys, raw.empty() ? NULL : &raw[0], (int)raw.size())){
		throw runtime_error("Failed to set explicit observed instances");
	}
}

double
Integrator::getCurrentTime(){
	return integrator_get_t(blsys);
}

long
Integrator::getCurrentStep(){
	return integrator_getcurrentstep(blsys);
}

long
Integrator::getNumSteps(){
	return integrator_getnsamples(blsys);
}

long
Integrator::getNumObservedItems(){
	return integrator_get_num_observed_instances(blsys);
}

Instanc
Integrator::getObservedInstance(const long &i){
	struct Instance *inst = integrator_get_observed_instance(blsys, i);
	if(inst == NULL){
		throw runtime_error("Observed instance is null");
	}
	return Instanc(inst);
}

/**
	Find the independent variable in the system, or throw an exception if not found.
*/
void
Integrator::findIndependentVar(){
	int res = integrator_find_indep_var(blsys);

	if(res){
		stringstream ss;
		ss << "Independent variable not found (" << res << ")";
		throw runtime_error(ss.str());
	}
}

void
Integrator::analyse(){

	int res;
	/*
		Note, we never need to call analyze_make_system in any of the Integrator
		code, as it gets called by Simulation::build.
	*/
	res = integrator_analyse(blsys);
	MSG("Got return-code '%d' from integrator_analyse",res);

	if(res){
		MSG("...which is bad");
		stringstream ss;
		ss << "Failed system analysis (error " << res << ")";
		throw runtime_error(ss.str());
	}
}

void
Integrator::prepareSolve(){
	if(!samplelist || samplelist_length(samplelist) < 2){
		throw runtime_error("Integration requires at least two sample times");
	}
	if(blsys->reporter==NULL){
		throw runtime_error("No reporter has been assigned to the integrator");
	}
	assert(blsys->clientdata!=NULL);
	obs.clear();
	obs.reserve((unsigned long) getNumSteps());
}

void
Integrator::solve(){
	prepareSolve();
	int res = integrator_solve(blsys, 0, samplelist_length(samplelist)-1);

	if(res){
		stringstream ss;
		ss << "Failed integration (integrator_solve returned " << res << ")";
		throw runtime_error(ss.str());
	}
}

bool
Integrator::hasForwardSensitivities() const{
	return integrator_has_forward_sensitivities(blsys);
}

static vector<Instance *> sensitivityInstances(const vector<Instanc> &instances){
	if(instances.size() > INT_MAX) throw range_error("Too many sensitivity instances");
	vector<Instance *> raw;
	raw.reserve(instances.size());
	for(const auto &inst : instances) raw.push_back(inst.getInternalType());
	return raw;
}

ForwardSensitivities
Integrator::solveWithSensitivities(const vector<Instanc> &parameters,
		const vector<Instanc> &outputs, const vector<Instanc> &initialStates){
	if(!hasForwardSensitivities()){
		throw runtime_error("Forward sensitivities require the IDA integrator built with IDAS");
	}
	prepareSolve();
	auto p = sensitivityInstances(parameters);
	auto x = sensitivityInstances(initialStates);
	auto out = sensitivityInstances(outputs);
	IntegratorSensitivityRequest request = {
		(int)p.size(), (int)x.size(), (int)out.size(), p.data(), x.data(), out.data()
	};
	auto r = integrator_solve_forward(blsys, 0, samplelist_length(samplelist)-1, &request);
	if(!r) throw runtime_error("Forward sensitivity integration failed");
	return ForwardSensitivities(r);
}

ForwardSensitivities::ForwardSensitivities(IntegratorSensitivityResult *r)
		: result(r, integrator_free_sensitivities){}

vector<double>
ForwardSensitivities::getTimes() const{
	return vector<double>(result->times, result->times + result->n_samples);
}

vector<double> ForwardSensitivities::getInputValues() const{
	return vector<double>(result->input_values, result->input_values + result->n_inputs);
}

void ForwardSensitivities::checkSample(long sample) const{
	if(sample < 0 || (unsigned long)sample >= result->n_samples){
		throw range_error("Invalid sensitivity sample index");
	}
}

vector<double> ForwardSensitivities::getOutputValues(long sample) const{
	checkSample(sample);
	const double *row = result->output_values + (size_t)sample * result->n_outputs;
	return vector<double>(row, row + result->n_outputs);
}

int ForwardSensitivities::getSampleEvent(long sample) const{
	checkSample(sample);
	return result->sample_events[sample];
}

bool ForwardSensitivities::isSampleAmbiguous(long sample) const{
	int event = getSampleEvent(sample);
	return event >= 0 && eventAt(event).ambiguous_sample;
}

vector<vector<double> >
ForwardSensitivities::getMatrix(long sample) const{
	if(isSampleAmbiguous(sample)){
		throw runtime_error("Ambiguous fixed-time sensitivity at a moving event. Use getEventLimit or getEventMatrix");
	}
	return matrix(result->values + (size_t)sample * result->n_outputs * result->n_inputs);
}

vector<vector<double> >
ForwardSensitivities::matrix(const double *row) const{
	vector<vector<double> > rows;
	rows.reserve(result->n_outputs);
	for(int i = 0; i < result->n_outputs; ++i, row += result->n_inputs){
		rows.emplace_back(row, row + result->n_inputs);
	}
	return rows;
}

int ForwardSensitivities::getNumEvents() const{
	return result->n_events;
}

const IntegratorSensitivityEvent &ForwardSensitivities::eventAt(long event) const{
	if(event < 0 || event >= result->n_events) throw range_error("Invalid sensitivity event index");
	return result->events[event];
}

string ForwardSensitivities::getEventName(long event) const{
	return eventAt(event).name;
}

double ForwardSensitivities::getEventTime(long event) const{
	return eventAt(event).time;
}

double ForwardSensitivities::getEventRate(long event) const{
	return eventAt(event).rate;
}

int ForwardSensitivities::getEventDirection(long event) const{
	return eventAt(event).direction;
}

vector<string> ForwardSensitivities::getEventActions(long event) const{
	const auto &e = eventAt(event);
	vector<string> targets;
	for(int j = 0; j < e.n_actions; ++j) targets.emplace_back(e.actions[j].target);
	return targets;
}

vector<int> ForwardSensitivities::getEventActionIterations(long event) const{
	const auto &e = eventAt(event);
	vector<int> iterations;
	for(int j = 0; j < e.n_actions; ++j) iterations.push_back(e.actions[j].iteration);
	return iterations;
}

vector<double> ForwardSensitivities::getEventTimeDerivatives(long event) const{
	const double *dt = eventAt(event).dt;
	return vector<double>(dt, dt + result->n_inputs);
}

vector<double> ForwardSensitivities::getEventOutputValues(long event, bool after) const{
	const auto &e = eventAt(event);
	const double *values = after ? e.outputs_after : e.outputs_before;
	return vector<double>(values, values + result->n_outputs);
}

vector<vector<double> >
ForwardSensitivities::getEventMatrix(long event, bool after) const{
	const auto &e = eventAt(event);
	return matrix(after ? e.event_after : e.event_before);
}

vector<vector<double> >
ForwardSensitivities::getEventLimit(long event, bool after) const{
	const auto &e = eventAt(event);
	return matrix(after ? e.limit_after : e.limit_before);
}

void
Integrator::processVarStatus(){
	if(blsys == NULL || blsys->system == NULL){
		return;
	}

	if(simulation.sys != blsys->system){
		if(simulation.sing){
			delete simulation.sing;
			simulation.sing = NULL;
		}
		simulation.sys = blsys->system;
		simulation.buildroot = blsys->instance;
		simulation.is_built = true;
		simulation.activeblock = 0;
	}

	var_variable **vlist = slv_get_solvers_var_list(blsys->system);
	int nvars = slv_get_num_solvers_vars(blsys->system);
	for(int c = 0; c < nvars; ++c){
		var_variable *v = vlist[c];
		if(v == NULL){
			continue;
		}
		Instanc i((Instance *)var_instance(v));
		InstanceStatus s = ASCXX_INST_STATUS_UNKNOWN;
		if(i.isFixed()){
			s = ASCXX_VAR_FIXED;
		}else if(var_incident(v) && var_active(v)){
			s = ASCXX_VAR_SOLVED;
		}
		i.setStatus(s);
	}

	rel_relation **rlist = slv_get_solvers_rel_list(blsys->system);
	int nrels = slv_get_num_solvers_rels(blsys->system);
	for(int j = 0; j < nrels; ++j){
		rel_relation *r = rlist[j];
		if(r == NULL){
			continue;
		}
		Instanc i((Instance *)rel_instance(r));
		InstanceStatus s = ASCXX_INST_STATUS_UNKNOWN;
		if(rel_in_when(r) && !rel_active(r)){
			s = ASCXX_REL_INACTIVE;
		}
		i.setStatus(s);
	}
}

void
Integrator::writeMatrix(char *fname,const char *type) const{
	FILE *fp = fopen(fname,"w");
	if(integrator_write_matrix(this->blsys, fp, type)){
		fclose(fp);
		throw runtime_error("Failed to write matrix");
	}
	fclose(fp);
}

void
Integrator::writeDebug(char *fname) const{
	FILE *fp = fopen(fname,"w");
	if(!fp)throw runtime_error("Failed to open file for writing");
	if(integrator_debug(this->blsys, fp)){
		fclose(fp);
		throw runtime_error("Failed to write debug output");
	}
	fclose(fp);
}

void
Integrator::setEngine(const string &name){
	int res = integrator_set_engine(this->blsys, name.c_str());
	if(!res)return; // all OK
	if(res==1)throw range_error("Unknown integrator");
	if(res==2)throw range_error("Invalid integrator");

	stringstream ss;
	ss << "Unknown error in setEngine (res = " << res << ")";
	throw runtime_error(ss.str());
}

/**
	Ideally this list would be dynamically generated based on what solvers
	are available or are in memory.
*/
vector<string>
Integrator::getEngines(){
	vector<string> m;
	const gl_list_t *L = integrator_get_engines();
	for(unsigned long i=1; i<=gl_length(L); ++i){
		const IntegratorInternals *I = (const IntegratorInternals *)gl_fetch(L,i);
		m.push_back(I->name);
	}
	return m;
}

string
Integrator::getEngineVersion(const string &name){
	char version[256];
	version[0] = '\0';
	if(integrator_get_version(name.c_str(),version,sizeof(version))){
		return "";
	}
	return version;
}

string
Integrator::getName() const{
	const IntegratorInternals *I = integrator_get_engine(blsys);
	if(I==NULL){
		throw runtime_error("No engine selected");
	}
	return I->name;
}

/* Use the caller's exact endpoints. Accumulating increments can move
 * the stop time and hence change the solver's initial step estimate. */
void
Integrator::setLinearTimesteps(UnitsM units, double start, double end, unsigned long num){
	if(num == 0 || num >= INT_MAX) throw runtime_error("Invalid number of intervals");
	vector<double> values(num + 1);
	values.front() = start;
	for(unsigned long i = 1; i < num; ++i){
		values[i] = start + (end - start) * (double(i) / num);
	}
	values.back() = end;
	setTimesteps(units, values);
}

void
Integrator::setLogTimesteps(UnitsM units, double start, double end, unsigned long num){
	if(num == 0 || num >= INT_MAX) throw runtime_error("Invalid number of intervals");
	if(!(start > 0 && end > start)) throw runtime_error("Logarithmic times require 0 < start < end");
	vector<double> values(num + 1);
	values.front() = start;
	const double base = log(start), span = log(end) - base;
	for(unsigned long i = 1; i < num; ++i){
		values[i] = exp(base + span * (double(i) / num));
	}
	values.back() = end;
	setTimesteps(units, values);
}

void
Integrator::setTimesteps(UnitsM units, const vector<double> &values){
	if(values.size() < 2 || values.size() > INT_MAX){
		throw runtime_error("Expected between two and INT_MAX sample times");
	}
	for(size_t i = 0; i < values.size(); ++i){
		if(!isfinite(values[i]) || (i && values[i] <= values[i-1])){
			throw runtime_error("Sample times must be finite and strictly increasing");
		}
	}
	/* Keep the previous list usable if the new grid is invalid. */
	SampleList *next = samplelist_new(values.size(), units.getDimensions().getInternalType());
	if(!next) throw runtime_error("Unable to allocate sample times");
	for(size_t i = 0; i < values.size(); ++i) samplelist_set(next, i, values[i]);
	integrator_set_samples(blsys, next);
	if(samplelist) samplelist_free(samplelist);
	samplelist = next;
}

vector<double>
Integrator::getCurrentObservations(){
	double *d = ASC_NEW_ARRAY(double,getNumObservedVars());
	integrator_get_observations(blsys,d);
	vector<double> v=vector<double>(d,d+getNumObservedVars());
	ASC_FREE(d);
	return v;
}

void
Integrator::saveObservations() {
	std::vector<double> v = getCurrentObservations();
	v.push_back(getCurrentTime());
	obs.push_back(v);
}

Variable
Integrator::getObservedVariable(const long &i){
	var_variable *v = integrator_get_observed_var(blsys,i);
	return Variable(&simulation,v);
}

Variable
Integrator::getIndependentVariable(){
	var_variable *v = integrator_get_independent_var(blsys);
	if(v==NULL){
		throw runtime_error("independent variable is null");
	}
	return Variable(&simulation,v);
}

int
Integrator::getNumVars(){
	return blsys->n_y;
}

int
Integrator::getNumObservedVars(){
	return blsys->n_obs;
}

void
Integrator::setMinSubStep(double n){
	integrator_set_minstep(blsys,n);
}

void
Integrator::setMaxSubStep(double n){
	integrator_set_maxstep(blsys,n);
}

void
Integrator::setInitialSubStep(double n){
	integrator_set_stepzero(blsys,n);
}

void
Integrator::setMaxSubSteps(int n){
	integrator_set_maxsubsteps(blsys,n);
}

IntegratorSystem *
Integrator::getInternalType(){
	return blsys;
}

std::vector<std::vector<double> > Integrator::getObservations() {
	return obs;
}
