#include "solverparameters.h"
#include "solverparameteriterator.h"

#include <iostream>
#include <sstream>
#include <stdexcept>
using namespace std;

//-------------------------------
// SolverParameters

SolverParameters::SolverParameters(const slv_parameters_t &p) : p(p){
	//cerr << "CREATED SOLVERPARAMETERS" << endl;
}

SolverParameters::SolverParameters(){
	/* cerr << "CONSTRUCTED SOLVERPARAMETERS NULL" << endl; */
}

SolverParameters::SolverParameters(const SolverParameters &old) : p(old.p){
	// copy constructor
}

const string
SolverParameters::toString() const{
	stringstream ss;
	ss << "SOLVERPARAMETERS:TOSTRING:" << endl;
	ss << "Number of parameters: " << p.num_parms << endl;

	iterator i;
	for(i = begin(); i<end(); ++i){
		SolverParameter p = *i;
#if 0
		ss << p.getLabel() << " [" << p.getDescription() << "]: ";
#else
		ss << p.getName() << ": ";
#endif
		if(p.isInt()){
			ss << p.getIntValue();
		}else if(p.isReal()){
			ss << p.getRealValue();
		}else if(p.isBool()){
			ss << (p.getBoolValue() ? "true" : "false");
		}else if(p.isStr()){
			ss << p.getStrValue();
		}else{
			throw runtime_error("Unhandled case");
		}
		ss << endl;
	}
	return ss.str();
}

const SolverParameterIterator 
SolverParameters::begin() const{
	return SolverParameterIterator(p.parms);
}

const SolverParameterIterator 
SolverParameters::end() const{
	return SolverParameterIterator(p.parms+p.num_parms);
}

const int 
SolverParameters::getLength() const{
	return p.num_parms;
}

SolverParameter
SolverParameters::getParameter(const int &index) const{
	return SolverParameter(&(p.parms[index]));
}

SolverParameter 
SolverParameters::getParameter(const string &name) const{
	for(int i=0;i<p.num_parms;++i){
		//cerr << "Looking at " << p.parms[i].name << endl;
		if(p.parms[i].name==name){
			return SolverParameter(&(p.parms[i]));
		}
	}
	stringstream ss;
	ss << "Invalid parameter name '" << name << "'";
	throw runtime_error(ss.str());
}

slv_parameters_t &
SolverParameters::getInternalType(){
	return p;
}

StoredOption::StoredOption(const SolverParameter &parameter) : name(parameter.getName()){
	if(parameter.isInt()){
		type = INT_VALUE;
		int_data = parameter.getIntValue();
	}else if(parameter.isBool()){
		type = BOOL_VALUE;
		bool_data = parameter.getBoolValue();
	}else if(parameter.isReal()){
		type = REAL_VALUE;
		real_data = parameter.getRealValue();
	}else if(parameter.isStr()){
		type = SYMBOL_VALUE;
		symbol_data = parameter.getStrValue();
	}else{
		throw runtime_error("Unsupported solver option value type");
	}
}

void StoredOption::remember(vector<StoredOption> &options, const SolverParameter &parameter){
	StoredOption value(parameter);
	for(auto &option : options){
		if(option.name == value.name){
			option = value;
			return;
		}
	}
	options.push_back(value);
}

void StoredOption::apply(SolverParameters &parameters) const{
	SolverParameter parameter = parameters.getParameter(name);
	switch(type){
		case INT_VALUE: parameter.setIntValue(int_data); break;
		case BOOL_VALUE: parameter.setBoolValue(bool_data); break;
		case REAL_VALUE: parameter.setRealValue(real_data); break;
		case SYMBOL_VALUE: parameter.setStrValue(symbol_data); break;
	}
}

