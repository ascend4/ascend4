#ifndef ASCXX_SOLVERPARAMETERS_H
#define ASCXX_SOLVERPARAMETERS_H

extern "C"{
#include <ascend/system/slv_common.h>
}

#include "solver.h"
#include "solverparameter.h"

#include <map>
#include <string>
#include <vector>

// Iterator class for SolverParameters :-)

class SolverParameterIterator;
class SolverParameter;
class Integrator;
	
/// Wrapper class for slv_parameters_t
class SolverParameters{

	typedef SolverParameterIterator iterator;

private:
	slv_parameters_t p;

protected:
	friend class Simulation;
	friend class Integrator;

	explicit SolverParameters(const slv_parameters_t &);
	slv_parameters_t &getInternalType();
	inline const slv_parameters_t &getInternalTypeConst() const{return p;}

	friend class SolverParameterIterator;

public:
	SolverParameters();
	SolverParameters(const SolverParameters &);

	const std::string toString() const;

	const int getLength() const; ///< Number of parameters
	SolverParameter getParameter(const int &index) const;
	SolverParameter getParameter(const std::string &name) const;

	const SolverParameterIterator begin() const;
	const SolverParameterIterator end() const;
};

/** Typed values owned by the simulation. SolverParameter itself is a
    view into a solver's storage and expires when the engine changes. */
struct StoredOption{
	enum ValueType { INT_VALUE, BOOL_VALUE, REAL_VALUE, SYMBOL_VALUE };
	std::string name;
	ValueType type;
	long int_data = 0;
	bool bool_data = false;
	double real_data = 0;
	std::string symbol_data;

	explicit StoredOption(const SolverParameter &parameter);
	static void remember(std::vector<StoredOption> &options, const SolverParameter &parameter);
	void apply(SolverParameters &parameters) const;
};

struct StoredSolverConfig{
	std::string solver_name;
	std::map<std::string, std::vector<StoredOption> > options_by_solver;
};

#endif
