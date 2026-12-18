/*	ASCEND modelling environment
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
	along with this program; if not, write to the Free Software
	Foundation, Inc., 59 Temple Place - Suite 330,
	Boston, MA 02111-1307, USA.
*/
#include <iostream>
#include <iomanip>
#include <stdexcept>
#include <sstream>
#include <cstdio>
#include <cstdlib>
using namespace std;

#include "config.h"

extern "C"{
#include <ascend/utilities/error.h>
#include <ascend/utilities/ascSignal.h>
#include <ascend/general/ascMalloc.h>
#include <ascend/general/panic.h>

#include <ascend/general/tm_time.h>

#include <ascend/compiler/symtab.h>
#include <ascend/compiler/instance_io.h>
#include <ascend/compiler/instantiate.h>
#include <ascend/compiler/bintoken.h>
#include <ascend/compiler/instance_enum.h>
#include <ascend/compiler/instquery.h>
#include <ascend/compiler/check.h>
#include <ascend/system/chkdim.h>
#include <ascend/compiler/name.h>
#include <ascend/compiler/pending.h>
extern "C"{
#include <ascend/system/slv_common.h>
}
#include <ascend/compiler/importhandler.h>
#include <ascend/linear/mtx.h>
#include <ascend/system/calc.h>
#include <ascend/system/relman.h>
#include <ascend/system/system.h>
#include <ascend/solver/slvDOF.h>
#include <ascend/system/slv_stdcalls.h>
#include <ascend/system/slv_server.h>
#include <ascend/system/graph.h>
#include <ascend/solver/solver.h>
#include <ascend/integrator/pantelides.h>
}

#include "simulation.h"
#include "solver.h"
#include "solverparameters.h"
#include "name.h"
#include "incidencematrix.h"
#include "variable.h"
#include "solverstatus.h"
#include "solverreporter.h"
#include "matrix.h"
#include "solverhooks.h"
#include <ascend/compiler/simstatus.h>

//#define SIMULATION_DEBUG
#ifdef SIMULATION_DEBUG
# define MSG CONSOLE_DEBUG
#else
# define MSG(ARGS...) ((void)0)
#endif

/**
	Create an instance of a type (call compiler etc)

	@TODO fix mutex on compile command filenames
*/
Simulation::Simulation(Instance *i, const SymChar &name) : Instanc(i, name),
	simroot(GetSimulationRoot(i),SymChar("simroot")),
	solver_config(std::make_shared<StoredSolverConfig>()){
	MSG("Created simulation at %p",this);	
	sys = NULL;
	buildroot = NULL;
	is_built = false;
	sing = NULL;
	activeblock = 0;
	solverhooks = NULL;
	asc_simstatus_mark_dirty(i);
	// Create an Instance object for the 'simulation root' (we'll call
	// it the 'simulation model') and it can be fetched using 'getModel()'
	// any time later.
	//simroot = Instanc(GetSimulationRoot(i),name);
}

Simulation::Simulation(const Simulation &old) : Instanc(old), simroot(old.simroot){
	MSG("Copying Simulation...");
	sys = old.sys;
	buildroot = old.buildroot;
	is_built = old.is_built;
	sing = NULL;
	activeblock = old.activeblock;
	solverhooks = old.solverhooks;
	solver_config = old.solver_config;
}

Instanc Simulation::getRoot(){
	return simroot;
}

Simulation::~Simulation(){
	//CONSOLE_DEBUG("Destroying Simulation...");
	/*
	// FIXME removing this here, because Python overzealously seems to delete simulations

	CONSOLE_DEBUG("Deleting simulation %s", getName().toString());
	system_free_reused_mem();
	if(sys){
		CONSOLE_DEBUG("Destroying simulation system...");
		system_destroy(sys);
	}
	*/
	sys = NULL;
	buildroot = NULL;
}

Instanc &
Simulation::getModel(){
	if(!simroot.getInternalType()){
		throw runtime_error("Simulation::getModel: simroot.getInternalType()is NULL");
	}
	if(InstanceKind(simroot.getInternalType())!=MODEL_INST){
		throw runtime_error("Simulation::getModel: simroot is not a MODEL instance");
	}
	return simroot;
}


slv_system_t
Simulation::getSystem(){
	if(!sys)throw runtime_error("Can't getSystem: simulation not yet built");
	return sys;
}


const string
Simulation::getInstanceName(const Instanc &i) const{
	char *n;
	n = WriteInstanceNameString(i.getInternalType(),simroot.getInternalType());
	string s(n);
	ascfree(n);
	return s;
}

const int
Simulation::getNumVars(){
	return slv_get_num_solvers_vars(getSystem());
}

/**
	A general purpose routine for reporting from simulations.
*/
void
Simulation::write(const char *fname, const char *type) const{
	int res;

#if 0
	const var_filter_t vfilter = {
		  VAR_SVAR | VAR_ACTIVE | VAR_INCIDENT | VAR_FIXED
		, VAR_SVAR | VAR_ACTIVE | VAR_INCIDENT | 0
	};

	const rel_filter_t rfilter = {
		  REL_INCLUDED | REL_EQUALITY | REL_ACTIVE
		, REL_INCLUDED | REL_EQUALITY | REL_ACTIVE
	};
#endif

	if(type==NULL){
		CONSOLE_DEBUG("Writing simroot...");
		simroot.write(fname);
		return;
	}else if(string(type) == "dot"){
		if(!sys)throw runtime_error("Can't write DOT file: simulation not built");
		CONSOLE_DEBUG("Writing graph...");
		FILE *fp = fopen(fname, "wb");
		if(!fp){
			throw runtime_error("Unable to open file for writing");
		}
		res = system_write_graph(sys, fp, "png");
		fclose(fp);
		if(res){
			stringstream ss;
			ss << "Error running system_write_graph (err " << res << ")";
			throw runtime_error(ss.str());
		}
		return;
	}

	stringstream ss;
	ss << "Unrecognised type '" << type << "' in Simulation::write";
	throw runtime_error(ss.str());
}

//------------------------------------------------------------------------------
// RUNNING MODEL 'METHODS'

void
Simulation::run(const Method &method){
	Instanc &model = getModel();
	this->run(method,model);
}

void
Simulation::runDefaultMethod(){
	const Type &type = getType();
	Method m;
	try{
		m = type.getMethod(SymChar("on_load"));
	}catch(runtime_error &e){
		ERROR_REPORTER_NOLINE(ASC_USER_WARNING,"There is no 'on_load' method defined for type '%s'",type.getName().toString());
		return;
	}
	run(m);
}

void
Simulation::run(const Method &method, Instanc &model){
	// Rebind the callbacks to this wrapper, including calls on a submodel.
	// A Simulation may have been copied by the Python layer.
	SolverHooksManager::Instance()->getHooks()->assign(this);
	struct MethodScope{
		Instance *siminst;
		explicit MethodScope(Instance *siminst) : siminst(siminst){
			asc_simstatus_method_enter(siminst);
		}
		~MethodScope(){
			asc_simstatus_method_leave(siminst);
		}
	} method_scope(getInternalType());

	// set the 'sim' pointer to our local variable...
	//CONSOLE_DEBUG("Setting shared pointer 'sim' = %p",this);
	importhandler_setsharedpointer("sim",this);

	/*if(not is_built){
		CONSOLE_DEBUG("WARNING, SIMULATION NOT YET BUILT");
	}*/

	MSG("Running method '%s' on simulation '%s'...", method.getName(), (const char *)(getName().getInternalType()));

	Nam name = Nam(method.getSym());
	//cerr << "CREATED NAME '" << name.getName() << "'" << endl;

	error_reporter_tree_start();

	//CONSOLE_DEBUG("sys = %p",sys);
	//CONSOLE_DEBUG("simroot = %p",simroot.getInternalType());

	Proc_enum pe;
	pe = Initialize(
		&*(model.getInternalType()), name.getInternalType(), name.getName().c_str()
		,ASCERR
		,WP_STOPONERR, NULL, NULL
	);

	int haserror=0;
	if(error_reporter_tree_has_error()){
		haserror=1;
	}
	error_reporter_tree_end();

	// clear out the 'sim' pointer (soon it will be invalid)
	importhandler_setsharedpointer("sim",NULL);
	//CONSOLE_DEBUG("Cleared shared pointer 'sim'");

	if(pe == Proc_all_ok){
		if(haserror){
			ERROR_REPORTER_NOLINE(ASC_PROG_ERR,"Method '%s' had error(s).",method.getName());
			stringstream ss;
			ss << "Method '"<<method.getName()<<"' returned 'all_ok' status but output error(s)";
			throw runtime_error(ss.str());
		}else{
			ERROR_REPORTER_NOLINE(ASC_USER_SUCCESS,"Method '%s' returned 'all_ok' and output no errors.\n",method.getName());
		}
		//cerr << "METHOD " << method.getName() << " COMPLETED OK" << endl;
	}else{
		stringstream ss;
		ss << "Simulation::run: Method '" << method.getName() << "' returned error: ";
		switch(pe){
			case Proc_CallOK: ss << "Call OK"; break;
			case Proc_CallError: ss << "Error occurred in call"; break;
			case Proc_CallReturn: ss << "Request that caller return (OK)"; break;
			case Proc_CallBreak: ss << "Break out of enclosing loop"; break;
			case Proc_CallContinue: ss << "Skip to next iteration"; break;

			case Proc_break: ss << "Break"; break;
			case Proc_continue: ss << "Continue"; break;
			case Proc_fallthru: ss << "Fall-through"; break;
			case Proc_return: ss << "Return"; break;
			case Proc_stop: ss << "Stop"; break;
			case Proc_stack_exceeded: ss << "Stack exceeded"; break;
			case Proc_stack_exceeded_this_frame: ss << "Stack exceeded this frame"; break;
			case Proc_case_matched: ss << "Case matched"; break;
			case Proc_case_unmatched: ss << "Case unmatched"; break;

			case Proc_case_undefined_value: ss << "Undefined value in case"; break;
			case Proc_case_boolean_mismatch: ss << "Boolean mismatch in case"; break;
			case Proc_case_integer_mismatch: ss << "Integer mismatch in case"; break;
			case Proc_case_symbol_mismatch: ss << "Symbol mismatch in case"; break;
			case Proc_case_wrong_index: ss << "Wrong index in case"; break;
			case Proc_case_wrong_value: ss << "Wrong value in case"; break;
			case Proc_case_extra_values: ss << "Extra values in case"; break;
			case Proc_bad_statement: ss << "Bad statement"; break;
			case Proc_bad_name: ss << "Bad name"; break;
			case Proc_for_duplicate_index: ss << "Duplicate index"; break;
			case Proc_for_set_err: ss << "For set error"; break;
			case Proc_for_not_set: ss << "For not set"; break;
			case Proc_illegal_name_use: ss << "Illegal name use"; break;
			case Proc_name_not_found: ss << "Name not found"; break;
			case Proc_instance_not_found: ss << "Instance not found"; break;
			case Proc_type_not_found: ss << "Type not found"; break;
			case Proc_illegal_type_use: ss << "Illegal use"; break;
			case Proc_proc_not_found: ss << "Method not found"; break;
			case Proc_if_expr_error_typeconflict: ss << "Type conflict in 'if' expression"; break;
			case Proc_if_expr_error_nameunfound: ss << "Name not found in 'if' expression"; break;
			case Proc_if_expr_error_incorrectname: ss << "Incorrect name in 'if' expression"; break;
			case Proc_if_expr_error_undefinedvalue: ss << "Undefined value in 'if' expression"; break;
			case Proc_if_expr_error_dimensionconflict: ss << "Dimension conflict in 'if' expression"; break;
			case Proc_if_expr_error_emptychoice: ss << "Empty choice in 'if' expression"; break;
			case Proc_if_expr_error_emptyintersection: ss << "Empty intersection in 'if' expression"; break;
			case Proc_if_expr_error_confused: ss << "Confused in 'if' expression"; break;
			case Proc_if_real_expr: ss << "Real-valued result in 'if' expression"; break;
			case Proc_if_integer_expr: ss << "Integeter-valued result in 'if' expression"; break;
			case Proc_if_symbol_expr: ss << "Symbol-valued result in 'if' expression"; break;
			case Proc_if_set_expr: ss << "Set-valued result in 'if' expression"; break;
			case Proc_if_not_logical: ss << "If expression is not logical"; break;
			case Proc_user_interrupt: ss << "User interrupt"; break;
			case Proc_infinite_loop: ss << "Infinite loop"; break;
			case Proc_declarative_constant_assignment: ss << "Declarative constant assignment"; break;
			case Proc_nonsense_assignment: ss << "Nonsense assginment (bogus)"; break;
			case Proc_nonconsistent_assignment: ss << "Inconsistent assignment"; break;
			case Proc_nonatom_assignment: ss << "Non-atom assignment"; break;
			case Proc_nonboolean_assignment: ss << "Non-boolean assignment"; break;
			case Proc_noninteger_assignment: ss << "Non-integer assignment"; break;
			case Proc_nonreal_assignment: ss << "Non-real assignment"; break;
			case Proc_nonsymbol_assignment: ss << "Non-symbol assignment"; break;
			case Proc_lhs_error: ss << "Left-hand-side error"; break;
			case Proc_rhs_error: ss << "Right-hand-side error"; break;
			case Proc_unknown_error: ss << "Unknown error"; break;
			default:
				const char *message = ProcSlvReqErrorMessage(pe);
				ss << (message ? message : "Invalid error code");
		}

		ss << " (" << int(pe) << ")";
		throw runtime_error(ss.str());
	}
}

//-----------------------------------------------------------------------------
// CHECKING METHODS

/**
	Check that all the analysis went OK: solver lists are all there, etc...?

	Can't return anything here because of limitations in the C API

	@TODO there's something wrong with this at the moment: even after 'FIX'
	methods are run, check shows them as not fixed, up until the point that 'SOLVE'
	successfully completes. Something's not being synchronised properly...
*/
void
Simulation::checkInstance(const int &level){
	Instance *i1 = getModel().getInternalType();
	CheckInstanceLevel(stderr, &*i1, level);
}

void
Simulation::checkTokens(){
	Instance *i1 = getModel().getInternalType();
	InstanceTokenStatistics(stderr, &*i1);
}

void
Simulation::checkStructure(){
	Instance *i1 = getModel().getInternalType();
	CheckInstanceStructure(stderr, &*i1);
}

void 
Simulation::checkStatistics(){
	Instance *i1 = getModel().getInternalType();
	InstanceStatistics(stderr, &*i1);
}


void 
Simulation::checkDimensions(){
	try{
		// build the system (if not built already)
		build();
	}catch(runtime_error &e){
		stringstream ss;
		ss << "Couldn't build system:";
		ss << e.what();
		throw runtime_error(ss.str());
	}
	int res = chkdim_check_system(sys);
	if(res){
		throw runtime_error("Dimensionality check failed.");
	}
	ERROR_REPORTER_NOLINE(ASC_USER_NOTE,"Model dimensionality is OK.");
}


/**
	@return 1 = underspecified, 2 = square, 3 = structurally singular, 4 = overspecified
*/
enum StructuralStatus
Simulation::checkDoF() const{
    int dof, status;

	if(!sys){
		throw runtime_error("System is not built");
	}

    /*if(!is_built){
		throw runtime_error("System not yet built");
    }*/
	MSG("Calling slvDOF_status...");
    slvDOF_status(sys, &status, &dof);
    switch(status){
        case ASCXX_DOF_UNDERSPECIFIED:
		case ASCXX_DOF_SQUARE:
		case ASCXX_DOF_OVERSPECIFIED:
		case ASCXX_DOF_STRUCT_SINGULAR:
			return (enum StructuralStatus)status;
		case 5:
		    throw runtime_error("Unable to resolve degrees of freedom"); break;
		default:
		    throw runtime_error("Invalid return status from slvDOF_status");
    }
}

/**
	Check consistency for systems containing WHEN statements that affect
	the problem structure. Returns a candidate list of variables to FIX in order
	to achieve consistency, if so.

	@TODO what is the difference between this and checkStructuralSingularity?

	@return list of freeable variables. List will be empty if sys is consistent.
*/
vector<Variable>
Simulation::getFreeableVariables(){
	vector<Variable> v;

	//cerr << "CHECKING CONSISTENCY..." << endl;
	int *fixedarrayptr=NULL;

	if(!sys){
    	throw runtime_error("System not yet built.");
    }
	
	if(!slv_need_consistency(sys)){
		throw runtime_error("System has no structure-modifying WHEN statements.");
	}

	int res = consistency_analysis(sys, &fixedarrayptr);

	if(res==1){
		cerr << "STRUCTURALLY CONSISTENT" << endl;
	}else{
		if(fixedarrayptr ==NULL){
			ERROR_REPORTER_HERE(ASC_USER_ERROR,"STRUCTURALLY INCONSISTENT");
			throw runtime_error("Invalid consistency analysis result returned!");
		}

		struct var_variable **vp = slv_get_master_var_list(sys);
		for(int i=0; fixedarrayptr[i]!=-1; ++i){
			v.push_back( Variable(this, vp[fixedarrayptr[i]]) );
		}
	}
	return v;
}

/** Returns TRUE if all is OK (not singular) */
bool
Simulation::checkStructuralSingularity(){
	int *vil;
	int *ril;
	int *fil;

	if(this->sing){
		cerr << "DELETING OLD SINGULATING INFO" << endl;
		delete this->sing;
		this->sing = NULL;
	}

	cerr << "RETRIEVING slfDOF_structsing INFO" << endl;

	int res = slvDOF_structsing(sys, mtx_FIRST, &vil, &ril, &fil);


	if(res==1){
		throw runtime_error("Unable to determine singularity lists");
	}

	if(res!=0){
		throw runtime_error("Invalid return from slvDOF_structsing.");
	}


	MSG("processing singularity data...");
	sing = new SingularityInfo();

	struct var_variable **varlist = slv_get_solvers_var_list(sys);
	struct rel_relation **rellist = slv_get_solvers_rel_list(sys);
	int32 nv = slv_get_num_solvers_vars(sys);
	
	// pull in the lists of vars and rels, and the freeable vars:
	for(int i=0; ril[i]!=-1; ++i){
		sing->rels.push_back( Relation(this, rellist[ril[i]]) );
	}

	for(int i=0; vil[i]!=-1; ++i){
		assert(vil[i] < nv);
		sing->vars.push_back( Variable(this, varlist[vil[i]]) );
	}

	for(int i=0; fil[i]!=-1; ++i){
		sing->freeablevars.push_back( Variable(this, varlist[fil[i]]) );
	}

	// we're done with those lists now
	ASC_FREE(vil);
	ASC_FREE(ril);
	ASC_FREE(fil);

	if(sing->isSingular()){
		MSG("singularity found");
		this->sing = sing;
		return FALSE;
	}
	MSG("no singularity");
	delete sing;
	return TRUE;
}

/**
	If the checkStructuralSingularity analysis has been done,
	this funciton will let you access the SingularityInfo data that was
	stored.
*/
const SingularityInfo &
Simulation::getSingularityInfo() const{
	if(sing==NULL){
		throw runtime_error("No singularity info present");
	}
	return *sing;
}

//------------------------------------------
// ASSIGNING SOLVER TO SIMULATION

void
Simulation::setSolver(Solver &solver){
	/* CONSOLE_DEBUG("Setting solver on sim %p, root inst %p",this,this->simroot.getInternalType()); */

	try{
		// SOLVE may already have built a particular submodel.
		if(!sys)build();
	}catch(runtime_error &e){
		stringstream ss;
		ss << "Couldn't prepare system for solving:";
		ss << e.what();
		throw runtime_error(ss.str());
	}

	MSG("Selecting solver '%s'",solver.getName().c_str());

	const int requested = solver.getIndex();
	const int previous = slv_get_selected_solver(sys);
	const int selected = slv_select_solver(sys, requested);
	try{
		if(selected < 0)throw runtime_error("Failed to select solver " + solver.getName());
		// Eligibility can itself depend on the solver's options.
		if(selected != previous)restoreSolverParameters();
		if(slv_eligible_solver(sys) <= 0){
			throw runtime_error(string("Ineligible solver: ") + slv_solver_name(selected));
		}
	}catch(const runtime_error &){
		// slv_select_solver destroys the previous client before we can
		// check eligibility. Don't leave a rejected engine selected.
		if(selected != previous){
			if(previous >= 0 && slv_select_solver(sys, previous) == previous){
				restoreSolverParameters();
				asc_simstatus_mark_dirty(getInternalType());
			}else{
				invalidateSystem();
			}
		}
		throw;
	}
	solver_config->solver_name = slv_solver_name(selected);
	if(selected != requested){
		solver = Solver(solver_config->solver_name);
		ERROR_REPORTER_NOLINE(ASC_PROG_NOTE,"Substitute solver '%s' (index %d) selected.\n", solver.getName().c_str(), selected);
	}
	asc_simstatus_mark_dirty(getInternalType());
}

void
Simulation::restoreSolverParameters(){
	// A new client starts with its own defaults. Replay only explicit edits.
	auto found = solver_config->options_by_solver.find(getSolver().getName());
	if(found == solver_config->options_by_solver.end())return;
	SolverParameters parameters = getParameters();
	for(const auto &option : found->second)option.apply(parameters);
	setParameters(parameters);
}

bool
Simulation::hasSolver() const{
	return slv_get_selected_solver(sys) >= 0;
}

const Solver
Simulation::getSolver() const{
	int index = slv_get_selected_solver(sys);
	//cerr << "Simulation::getSolver: index = " << index << endl;
	if(index<0)throw runtime_error("No solver selected");

	return Solver(slv_solver_name(index));
}

//------------------------------------------------------------------------------
// BUILD THE SYSTEM

/**
	Build the system (send it to the solver)
*/
void
Simulation::build(){
	build(simroot);
}

void
Simulation::build(const Instanc &target){
	Instance *root = target.getInternalType();
	if(!root){
		throw runtime_error("Cannot build system from NULL target");
	}
	if(sys){
		if(buildroot == root){
			return;
		}
		invalidateSystem();
	}
	{
		MSG("Building system...");
	}

	if(InstanceKind(root) != MODEL_INST){
		throw runtime_error("Requested solver export target is not a MODEL_INST");
	}

	if(NumberPendingInstances(root)){
		throw runtime_error("System has pending instances; can't yet send to solver.");
	}

	MSG("============== REALLY building system...");
	sys = system_build(root);
	if(!sys){
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"Failed to build system");
		throw runtime_error("Unable to build system");
	}
	buildroot = root;
	is_built = true;

	MSG("System built OK");
}

void
Simulation::invalidateSystem(){
	if(sing){
		delete sing;
		sing = NULL;
	}
	if(sys){
		system_destroy(sys);
		sys = NULL;
	}
	buildroot = NULL;
	is_built = false;
	activeblock = 0;
	asc_simstatus_mark_dirty(getInternalType());
}


//------------------------------------------------------------------------------
// SOLVER CONFIGURATION PARAMETERS

/**
	Get solver parameters struct wrapped up as a SolverParameters class.
*/
SolverParameters
Simulation::getParameters() const{
	if(!hasSolver())throw runtime_error("Can't get solver parameters: no solver selected.");

	slv_parameters_t p = {};
	slv_get_parameters(sys,&p);
	return SolverParameters(p);
}

/**
	Update the solver parameters by passing a new set back
*/
void
Simulation::setParameters(SolverParameters &P){
	if(!hasSolver())throw runtime_error("Can't set solver parameters: no solver selected.");
	MSG("Calling slv_set_parameters");
	slv_set_parameters(sys, &(P.getInternalType()));
	asc_simstatus_mark_dirty(getInternalType());
}

void
Simulation::rememberParameter(const string &name){
	const string solver = getSolver().getName();
	SolverParameters parameters = getParameters();
	StoredOption::remember(solver_config->options_by_solver[solver], parameters.getParameter(name));
}

bool
Simulation::hasRememberedParameter(const string &name) const{
	auto found = solver_config->options_by_solver.find(getSolver().getName());
	if(found == solver_config->options_by_solver.end())return false;
	for(const auto &option : found->second){
		if(option.name == name)return true;
	}
	return false;
}

//------------------------------------------------------------------------------
// PRE-SOLVE DIAGNOSTICS

/**
	Get a list of variables to fix to make an underspecified system
	become square. Also seems to return stuff when you have a structurally
	singuler system.
*/
vector<Variable>
Simulation::getFixableVariables(){
	//cerr << "GETTING FIXABLE VARIABLES..." << endl;
	vector<Variable> vars;

	if(!sys){
		throw runtime_error("Simulation system not yet built");
	}

	int32 *vip; /** TODO ensure 32 bit integers are used */

	// Get IDs of elegible variables in array at vip...
	MSG("Calling slvDOF_eligible");
	if(!slvDOF_eligible(sys,&vip)){
		ERROR_REPORTER_NOLINE(ASC_USER_NOTE,"No fixable variables found.");
	}else{
		struct var_variable **vp = slv_get_solvers_var_list(sys);

		if(vp==NULL){
			throw runtime_error("Simulation variable list is null");
		}

		// iterate through this list until we find a -1:
		int i=0;
		int var_index = vip[i];
		while(var_index >= 0){
			struct var_variable *var = vp[var_index];
			vars.push_back( Variable(this, var) );
			++i;
			var_index = vip[i];
		}
		ERROR_REPORTER_NOLINE(ASC_USER_NOTE,"Found %d fixable variables.",i);
		ascfree(vip);
	}

	return vars;
}

/**
	Return a list of ALL the fixed variables in the solver's variable list
*/
vector<Variable>
Simulation::getFixedVariables(){
	if(!sys)throw runtime_error("Simulation system not build yet");
	vector<Variable> vars;
	var_variable **vlist = slv_get_solvers_var_list(sys);
	unsigned long nvars = slv_get_num_solvers_vars(sys);
	for(unsigned long i=0;i<nvars;++i){
		if(!var_fixed(vlist[i]))continue;
		vars.push_back(Variable(this,vlist[i]));
	}
	return vars;
}

/**
 Returns all variables in solver's variables list that will be saved in pickle 
 */
vector<Variable>
Simulation::getallVariables(){
	if(!sys)throw runtime_error("Simulation system not build yet");
	vector<Variable> vars;
	var_variable **vlist = slv_get_solvers_var_list(sys);
	unsigned long nvars = slv_get_num_solvers_vars(sys);
	for(unsigned long i=0;i<nvars;++i)
		vars.push_back(Variable(this,vlist[i]));
	return vars;
}

string
Simulation::getPantelidesReport() const{
	if(!sys)throw runtime_error("Simulation system not built yet");

	char *buf = NULL;
	size_t len = 0;
	FILE *fp = open_memstream(&buf, &len);
	if(fp == NULL){
		throw runtime_error("Unable to open Pantelides report stream");
	}
	if(integrator_pantelides_advisory(sys, fp)){
		fclose(fp);
		if(buf != NULL){
			free(buf);
		}
		throw runtime_error("Pantelides advisory analysis failed");
	}
	if(fclose(fp)){
		if(buf != NULL){
			free(buf);
		}
		throw runtime_error("Unable to finalise Pantelides report");
	}
	string report = (buf != NULL) ? string(buf) : string();
	if(buf != NULL){
		free(buf);
	}
	return report;
}

/**
	For solvers that store a big matrix for the system, return a pointer to that
	matrix (struct mtx_header*) as a C++-wrapped object of class Matrix.
*/
Matrix
Simulation::getMatrix(){
	if(!sys)throw runtime_error("Simulation system not built yet");
	mtx_matrix_t M = slv_get_sys_mtx(sys);
	if(M==NULL)throw runtime_error("Simulation system does not possess a matrix");
	return Matrix(M);
}

/**
	Get the list of variables near their bounds. Helps to indentify why
	you might be having non-convergence problems.
*/
vector<Variable>
Simulation::getVariablesNearBounds(const double &epsilon){
	//cerr << "GETTING VARIABLES NEAR BOUNDS..." << endl;
	vector<Variable> vars;

	if(!sys){
		throw runtime_error("Simulation system not yet built");
	}

	int *vip;
	MSG("Calling slv_near_bounds...");
	if(slv_near_bounds(sys,epsilon,&vip)){
		struct var_variable **vp = slv_get_solvers_var_list(sys);
		struct var_variable *var;
		cerr << "VARS FOUND NEAR BOUNDS" << endl;
		int nlow = vip[0];
		int nhigh = vip[1];
		int lim1 = 2 + nlow;
		for(int i=2; i<lim1; ++i){
			var = vp[vip[i]];
			char *var_name = var_make_name(sys,var);
			cerr << "AT LOWER BOUND: " << var_name << endl;
			ascfree(var_name);
			vars.push_back(Variable(this,var));
		};
		int lim2 = lim1 + nhigh;
		for(int i=lim1; i<lim2; ++i){
			var = vp[vip[i]];
			char *var_name = var_make_name(sys,var);
			cerr << "AT UPPER BOUND: " << var_name << endl;
			ascfree(var_name);
			vars.push_back(Variable(this,var));
		}
	}
	ASC_FREE(vip);
	return vars;
}

vector<Variable>
Simulation::getVariablesFarFromNominals(const double &bignum){
	vector<Variable> vars;

	if(!sys){
		throw runtime_error("Simulation system not yet built");
	}

	int *vip;
	int nv;
	MSG("Calling slv_far_from_nominals...");
	if((nv=slv_far_from_nominals(sys, bignum, &vip))){
		struct var_variable **vp = slv_get_solvers_var_list(sys);
		struct var_variable *var;
		cerr << "VARS FAR FROM NOMINAL" << endl;
		for(int i=0; i<nv; ++i){
			var = vp[vip[i]];
			char *varname = var_make_name(sys,var);
			cerr << "FAR FROM NOMINAL: " << varname << endl;
			ASC_FREE(varname);
			vars.push_back(Variable(this,var));
		};
	}
	ASC_FREE(vip);
	return vars;
}

bool
SingularityInfo::isSingular() const{
	if(vars.size()||rels.size()){
		return true;
	}
	return false;
}

//------------------------------------------------------------------------------
// SOLVING

/**
	Solve the system through to convergence. This function is hardwired with
	a maximum of 1000 iterations, but will interrupt itself when the 'stop'
	condition comes back from the SolverReporter.
*/
void
Simulation::solve(Solver solver, SolverReporter &reporter){
	int res;
	setSolverInterrupt(false);

	MSG("-----------------set solver----------------");

	//CONSOLE_DEBUG("Setting solver to '%s'",solver.getName().c_str());
	setSolver(solver);

	MSG("-----------------presolve----------------");

	//cerr << "PRESOLVING SYSTEM...";
	//CONSOLE_DEBUG("Calling slv_presolve...");

	res = slv_presolve(sys);
	//CONSOLE_DEBUG("slv_presolve returns %d",res);
	if(res!=0){
		throw runtime_error("Error in slv_presolve");
	}

	MSG("-----------------solve----------------");
#ifdef SIMULATION_DEBUG
	double starttime = tm_cpu_time();
#endif
	//cerr << "DONE" << endl;

	//cerr << "SOLVING SYSTEM..." << endl;
	//double updateinterval = 0.02;

	//double lastupdate = starttime;
	SolverStatus status;
	//int solved_vars=0;
	bool stop=false;
	struct ProgressReporterScope{
		ProgressReporterScope(SolverReporter *reporter){
			setSolverProgressReporter(reporter);
		}
		~ProgressReporterScope(){
			setSolverProgressReporter(NULL);
		}
	} progress_reporter_scope(&reporter);

	status.getSimulationStatus(*this);
	reporter.report(&status);

	unsigned iter;
	for(iter = 0; stop==false; ++iter){
		MSG("Iter %d",iter);
		if(status.isReadyToSolve()){
			res = slv_iterate(sys);
			if(res)MSG("slv_iterate returns %d",res);
		}else{
			stop = true;
		}

		status.getSimulationStatus(*this);

		if(res || reporter.report(&status)){
			//CONSOLE_DEBUG("STOPPING!");
			stop = true;
		}
	}

#ifdef SIMULATION_DEBUG
	double elapsed = tm_cpu_time() - starttime;
	MSG("Elapsed time %0.3f for %d iterations (solver completed)", elapsed,iter);
#endif

	activeblock = status.getCurrentBlockNum();

	try{
		// reporter can do output of num of iterations etc, if it wants to.
		reporter.finalise(&status);
	}catch(std::exception &e){
		MSG("Error finalising solver reporter (%s)",e.what());
	}

	// communicate solver variable status back to the instance tree
	processVarStatus();

	if(res){
		stringstream ss;
		ss << "Error in solving (res = " << res << ")";
		throw runtime_error(ss.str());
	}
	if(!status.isOK()){
		if(status.isDiverged())throw runtime_error("Solution diverged");
		if(status.isInconsistent())throw runtime_error("System is inconsistent");
		if(status.hasExceededIterationLimit())throw runtime_error("Solver exceeded iteration limit");
		if(status.hasExceededTimeLimit())throw runtime_error("Solver exceeded time limit");
		if(status.isOverDefined())throw runtime_error("Solver system is over-defined");
		if(status.isUnderDefined())throw runtime_error("Solver system is under-defined");
		throw runtime_error("Error in solver (status.isOK()==FALSE but can't see why)");
	}
	asc_simstatus_mark_clean(getInternalType(), buildroot);
}

void
Simulation::presolve(Solver s) {
	setSolverInterrupt(false);
	setSolver(s);

	int res = slv_presolve(sys);

	if(res!=0){
		throw runtime_error("Error in slv_presolve");
	}
}

const int
Simulation::iterate() {
	int res = slv_iterate(sys);
	return res;
}

void
Simulation::postsolve(SolverStatus status) {
	status.getSimulationStatus(*this);
	activeblock = status.getCurrentBlockNum();

	// communicate solver variable status back to the instance tree
	processVarStatus();

	if(!status.isOK()){
		if(status.isDiverged()) throw runtime_error("Solution diverged");
		if(status.isInconsistent()) throw runtime_error("System is inconsistent");
		if(status.hasExceededIterationLimit()) throw runtime_error("Solver exceeded iteration limit");
		if(status.hasExceededTimeLimit()) throw runtime_error("Solver exceeded time limit");
		if(status.isOverDefined()) throw runtime_error("Solver system is over-defined");
		if(status.isUnderDefined()) throw runtime_error("Solver system is under-defined");
		throw runtime_error("Error in solver (status.isOK()==FALSE but can't see why)");
	}
	asc_simstatus_mark_clean(getInternalType(), buildroot);
}

SolverStatus
Simulation::getStatus() {
	SolverStatus status;
	status.getSimulationStatus(*this);
	return status;
}


//------------------------------------------------------------------------------
// POST-SOLVE DIAGNOSTICS

const int
Simulation::getActiveBlock() const{
	return activeblock;
}

/**
	Return an IncidenceMatrix built from the current state of the solver system.

	This will actually return something meaningful even before solve.
*/
IncidenceMatrix
Simulation::getIncidenceMatrix(){
	return IncidenceMatrix(*this);
}

/**
	This function looks at all the variables in the solver list, and updates
	the variable status for the corresponding instances so that feedback can 
	be given to the user via the GUI.

	It does this by using the 'interface pointer' in the Instance, see
	the C-API function GetInterfacePtr.

	This is used to display visually which variables have been solved, which
	ones have not yet been attempted, and which ones were active when the solver
	failed (ASCXX_VAR_ACTIVE).
*/
void
Simulation::processVarStatus(){
	if(!hasSolver())return;

	//CONSOLE_DEBUG("Getting var status");

	// this is a cheap function call:
	const mtx_block_t *bb = slv_get_solvers_blocks(getSystem());

	var_variable **vlist = slv_get_solvers_var_list(getSystem());
	int nvars = slv_get_num_solvers_vars(getSystem());

	rel_relation **rlist = slv_get_solvers_rel_list(getSystem());
	int nrels = slv_get_num_solvers_rels(getSystem());

	slv_status_t status = {};
	if(slv_get_status(sys, &status)){
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"Unable to update var status (get_status returns error)");
		return;
	}

	// QRSlv starts at -1 and advances past the last block on completion.
	// Neither sentinel refers to an active range of columns.
	const bool allsolved = status.converged;
	const auto *block = slv_status_block(&status);
	int low = 0, high = -1;
	if(!allsolved && block && block->current_block >= 0
			&& block->current_block < block->number_of){
		if(bb && bb->block && block->current_block < bb->nblocks){
			const auto &columns = bb->block[block->current_block].col;
			low = columns.low;
			high = columns.high;
		}else if(block->current_size > 0){
			high = block->current_size - 1;
		}
	}
	for(int c=0; c < nvars; ++c){
		var_variable *v = vlist[c];
		Instanc i((Instance *)var_instance(v));
		InstanceStatus s = ASCXX_INST_STATUS_UNKNOWN;
		if(i.isFixed()){
			s = ASCXX_VAR_FIXED;
		}else if(var_incident(v) && var_active(v)){
			if(allsolved || c < low){
				s = ASCXX_VAR_SOLVED;
				//CONSOLE_DEBUG("Solved Variable : %d",c);
			}else if(c <= high){
				s = ASCXX_VAR_ACTIVE;
				//CONSOLE_DEBUG("Active Variable : %d",c);
			}else{
				s = ASCXX_VAR_UNSOLVED;
				//CONSOLE_DEBUG("Unsolved Variable: %d",c);
			}
		}
		i.setStatus(s);
	}

	for(int j=0; j < nrels; ++j){
		rel_relation *r = rlist[j];
		Instanc i((Instance *)rel_instance(r));
		InstanceStatus s = ASCXX_INST_STATUS_UNKNOWN;
		if(rel_in_when(r)){
			if(!rel_active(r)){
				s = ASCXX_REL_INACTIVE;
			}				
		}
		i.setStatus(s);
	}
				
	//CONSOLE_DEBUG(" ...done var status");
}

void
Simulation::setSolverHooks(SolverHooks *H){
	MSG("Setting SolverHooks to %p for Simulation at %p",H,this);
	this->solverhooks = H;
}

SolverHooks *
Simulation::getSolverHooks() const{
	MSG("Got SolverHooks at %p for Simulation at %p",this->solverhooks,this);
	return this->solverhooks;
}

bool
Simulation::isSolveDirty() const{
	return asc_simstatus_is_dirty(getInternalType()) != 0;
}

bool
Simulation::isMethodRunning() const{
	return asc_simstatus_method_depth(getInternalType()) > 0;
}

const string
Simulation::getSolveTargetName() const{
	Instance *target = asc_simstatus_get_last_solve_target(getInternalType());
	if(target == NULL){
		return "";
	}
	return getInstanceName(Instanc(target));
}
