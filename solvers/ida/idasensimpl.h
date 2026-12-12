/* Shared implementation details of the IDAS forward solver. GPL-2.0-or-later. */
#ifndef ASC_IDASENSIMPL_H
#define ASC_IDASENSIMPL_H

#include "idasens.h"
#include <ascend/linear/mtx.h>

/* Master indices survive the temporary INITIAL ordering and normal reanalysis.
   A solver index or an IDA column is only meaningful within one such ordering. */
enum Kind { CONSTANT, PARAMETER, INITIAL_UNKNOWN, STATE, DERIVATIVE, MEMORY };
struct Column {
	enum Kind kind;
	int index;
};

struct IdaSensitivity {
	const IntegratorSensitivityRequest *request;
	IntegratorSensitivityResult *result;
	struct Column *columns;
	int *outputs; /**< Stable indices into variables, independent of the active IDA order. */
	realtype *scale;
	N_Vector *y, *yp;
	/* Shared gradient workspace, sized for fixed variables as well. */
	struct var_variable **vars;
	double *partials;
	/* INITIAL solution, indexed by parameter then INITIAL column. */
	double *initial;
	int n_initial_unknowns;
	/* Master variables followed by unattached solver variables. Entries in
	   the latter list can occur only in a guard or an action. */
	int n_master, n_vars, time_index;
	struct var_variable **variables;
	/* During an event each row holds all input directions, followed by
	   the time direction. Values are indexed independently of IDA order. */
	double *tangent, *before;
	double **pre; /**< Saved rows for real targets written in this batch. */
	int *pairs; /**< Original derivative index plus one for each differential state. */
	int n_diff, in_event, iteration, action_capacity, event_capacity;
	struct bnd_boundary *last_boundary;
	int real_reset, release;
	double *guard_peak; /**< Largest absolute residual per guard since the last crossing. */
	unsigned long sampled;
};

static inline double *ida_sens_row(struct IdaSensitivity *s, int index){
	return s->tangent + (size_t)index * (s->result->n_inputs + 1);
}

double ida_sens_scale(struct var_variable *v);
int ida_sens_find(struct IdaSensitivity *s, const struct Instance *inst);
int ida_sens_check_outputs(struct IdaSensitivity *s);
int ida_sens_gradient(struct IdaSensitivity *s, struct rel_relation *rel, int32 *n);
int ida_sens_linear_solve(mtx_matrix_t matrix, int n, int nrhs, double *rhs, const double *scale);
void ida_sens_label_sample(IntegratorSensitivityResult *r, unsigned long sample);

#endif
