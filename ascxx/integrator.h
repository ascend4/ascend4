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
	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*//** @file
	C++ wrapper for the Integrator interface. Intention is that this will allow
	us to use the PyGTK 'observer' tab to receive the results of an integration
	job, which can then be easily exported to a spreadsheet for plotting (or
	we can implement ASCPLOT style plotting, perhaps).
*/
#ifndef ASCXX_INTEGRATOR_H
#define ASCXX_INTEGRATOR_H

#include <string>
#include <map>
#include <memory>
#include <vector>

#include "config.h"
extern "C"{
#include <ascend/integrator/integrator.h>
#include <ascend/integrator/samplelist.h>
}

const int LSODE = INTEG_LSODE;
const int IDA = INTEG_IDA;

#include "simulation.h"
#include "units.h"
#include "integratorreporter.h"
#include "variable.h"

/** Sampled values and Jacobians in base units. Copies share an immutable result whose
    lifetime is independent of the model, reporter and integrator. */
class ForwardSensitivities{
	friend class Integrator;
	std::shared_ptr<IntegratorSensitivityResult> result;
	explicit ForwardSensitivities(IntegratorSensitivityResult *);
	void checkSample(long sample) const;
	const IntegratorSensitivityEvent &eventAt(long event) const;
	std::vector<std::vector<double> > matrix(const double *values) const;
public:
	std::vector<double> getTimes() const;
	/** Fixed parameters followed by independent initial values at solve entry. */
	std::vector<double> getInputValues() const;
	/** Requested output values, including at a moving discontinuity. */
	std::vector<double> getOutputValues(long sample) const;
	bool isSampleAmbiguous(long sample) const;
	std::vector<std::vector<double> > getMatrix(long sample) const;
	int getSampleEvent(long sample) const;
	int getNumEvents() const;
	std::string getEventName(long event) const;
	double getEventTime(long event) const;
	double getEventRate(long event) const;
	int getEventDirection(long event) const;
	/** Applied action targets in execution order, including selector changes. */
	std::vector<std::string> getEventActions(long event) const;
	/** Zero-based event iteration for each target in getEventActions. */
	std::vector<int> getEventActionIterations(long event) const;
	std::vector<double> getEventTimeDerivatives(long event) const;
	std::vector<double> getEventOutputValues(long event, bool after) const;
	/** Follow the moving event, before or after the complete transition. */
	std::vector<std::vector<double> > getEventMatrix(long event, bool after) const;
	/** Limit of the fixed-time sensitivities on the specified side. */
	std::vector<std::vector<double> > getEventLimit(long event, bool after) const;
};

class Integrator{
	friend class IntegratorReporterCxx;
	friend class IntegratorReporterConsole;

public:
	Integrator(Simulation &);
	~Integrator();

	static std::vector<std::string> getEngines();
	static std::string getEngineVersion(const std::string &name);
	void setEngine(const std::string &name);
	std::string getName() const;

	SolverParameters getParameters() const;
	void setParameters(const SolverParameters &);

	void setReporter(IntegratorReporterCxx *reporter);

	void setMinSubStep(double);
	void setMaxSubStep(double);
	void setInitialSubStep(double);
	void setMaxSubSteps(int);

	void setLinearTimesteps(UnitsM units, double start, double end, unsigned long num);
	void setLogTimesteps(UnitsM units, double start, double end, unsigned long num);
	/** Explicit, strictly increasing sample times in base units. */
	void setTimesteps(UnitsM units, const std::vector<double> &values);
	void clearObservedInstances();
	void addObservedInstance(const Instanc &inst);
	long getNumObservedItems();
	Instanc getObservedInstance(const long &i);
	std::vector<double> getCurrentObservations();
	void saveObservations();
	std::vector<std::vector<double> > getObservations();
	Variable getObservedVariable(const long &i);
	Variable getIndependentVariable();

	void findIndependentVar(); /**< find the independent variable (must not presume a certain choice of integration engine) */
	void analyse();
	bool hasForwardSensitivities() const;
	/** For each sample, rows are outputs and columns are parameters followed
	    by independently prescribed initial states, all in caller order. */
	ForwardSensitivities solveWithSensitivities(const std::vector<Instanc> &parameters,
			const std::vector<Instanc> &outputs,
			const std::vector<Instanc> &initialStates = std::vector<Instanc>());
	void solve();
	void processVarStatus();

	/** write out a named matrix associated with the integrator, if possible. type can be NULL for the default matrix. */
	void writeMatrix(char *fname, const char *type) const;
	void writeDebug(char *fname) const;

	double getCurrentTime();
	long getCurrentStep();
	long getNumSteps();
	int getNumVars();
	int getNumObservedVars();

protected:
	IntegratorSystem *getInternalType();
private:
	void prepareSolve();
	Simulation &simulation;
	SampleList *samplelist;
	IntegratorSystem *blsys;
	std::vector<struct Instance *> observed_instances;
	std::vector<std::vector<double> > obs;
};

#endif
