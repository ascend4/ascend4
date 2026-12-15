/* Forward derivatives of isolated crossings and same-time event iteration.
   GPL-2.0-or-later, as for the ASCEND IDA wrapper. */
#include "idasensimpl.h"

#include <ascend/compiler/atomvalue.h>
#include <ascend/compiler/exprio.h>
#include <ascend/compiler/instance_io.h>
#include <ascend/system/bndman.h>
#include <ascend/system/conditional.h>
#include <ascend/system/slv_client.h>
#include <ascend/utilities/error.h>
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

/* K = [F_xdot F_z], with columns in current IDA order. The input rows
   for differential x are known, as are the parameters and the clock.
   Solve for all algebraic and derivative rows and the physical flow in
   one factorization. IDA's algebraic ydot entries need not be consistent. */
static int project(IntegratorSystem *sys){
	IntegratorIdaData *d = integrator_ida_enginedata(sys);
	struct IdaSensitivity *s = d->sens;
	const int n = sys->n_y, width = s->result->n_inputs + 1;
	int status = 1;
	if(n != d->nrels || n <= 0 || (size_t)n > SIZE_MAX / sizeof(double) / width) return 1;
	double *rhs = ASC_NEW_ARRAY_CLEAR(double, (size_t)n * width);
	double *scale = ASC_NEW_ARRAY(double, n);
	mtx_matrix_t matrix = mtx_create();
	if(!rhs || !scale || !matrix) goto cleanup;
	mtx_set_order(matrix, n);
	for(int i = 0; i < n; ++i){
		scale[i] = ida_sens_scale(sys->ydot[i] ? sys->ydot[i] : sys->y[i]);
	}
	for(int i = 0; i < n; ++i){
		int32 count;
		double norm = 0;
		if(ida_sens_gradient(s, d->rellist[i], &count)) goto cleanup;
		for(int j = 0; j < count; ++j){
			struct Column c = s->columns[var_mindex(s->vars[j])];
			if(c.kind == DERIVATIVE || (c.kind == STATE && !sys->ydot[c.index])){
				s->partials[j] *= scale[c.index];
				norm = fmax(norm, fabs(s->partials[j]));
			}
		}
		if(!isfinite(norm) || norm == 0) goto cleanup;
		for(int j = 0; j < count; ++j){
			int m = var_mindex(s->vars[j]);
			struct Column c = s->columns[m];
			double a = s->partials[j] / norm;
			if(!isfinite(a)) goto cleanup;
			if(a == 0) continue;
			if(c.kind == DERIVATIVE || (c.kind == STATE && !sys->ydot[c.index])){
				mtx_coord_t coord = {i, c.index};
				mtx_fill_value(matrix, &coord, a);
			}else{
				double *row = ida_sens_row(s, m);
				for(int k = 0; k < width; ++k) rhs[(size_t)k * n + i] -= a * row[k];
			}
		}
	}
	if(ida_sens_linear_solve(matrix, n, width, rhs, scale)) goto cleanup;
	for(int i = 0; i < n; ++i){
		int m = var_mindex(sys->ydot[i] ? sys->ydot[i] : sys->y[i]);
		double *row = ida_sens_row(s, m);
		for(int k = 0; k < width; ++k) row[k] = rhs[(size_t)k * n + i];
	}
	status = 0;
cleanup:
	if(matrix) asc_mtx_destroy(matrix);
	ASC_FREE(scale);
	ASC_FREE(rhs);
	if(status) ERROR_REPORTER_HERE(ASC_USER_ERROR,
		"Singular or undefined DAE sensitivity projection at t = %g", integrator_get_t(sys));
	return status;
}

static int variable_index(struct IdaSensitivity *s, struct var_variable *v){
	int i = var_mindex(v);
	if(i >= 0 && i < s->n_master && s->variables[i] == v) return i;
	return ida_sens_find(s, var_instance(v));
}

/* Each pre row belongs to one action batch. Unwritten atoms still have
   their original values. Ordinary references see all preceding writes. */
static int seed(void *data, const struct Instance *inst, int pre, double *value, int n, double *row){
	struct IdaSensitivity *s = data;
	int m = ida_sens_find(s, inst);
	if(m < 0) return 0;
	if(pre && s->pre[m]){
		*value = s->pre[m][n];
		memcpy(row, s->pre[m], n * sizeof(double));
	}else{
		memcpy(row, ida_sens_row(s, m), n * sizeof(double));
	}
	return 0;
}

static IntegratorSensitivityEvent *new_event(struct IdaSensitivity *s){
	IntegratorSensitivityResult *r = s->result;
	if(r->n_events == s->event_capacity){
		if(s->event_capacity > INT_MAX / 2) return NULL;
		int size = s->event_capacity ? 2 * s->event_capacity : 4;
		if((size_t)size > SIZE_MAX / sizeof(*r->events)) return NULL;
		IntegratorSensitivityEvent *events = ASC_REALLOC(r->events, (size_t)size * sizeof(*events));
		if(!events) return NULL;
		r->events = events;
		s->event_capacity = size;
	}
	IntegratorSensitivityEvent *e = &r->events[r->n_events++];
	*e = (IntegratorSensitivityEvent){0};
	size_t size = (size_t)r->n_inputs * r->n_outputs;
	e->dt = ASC_NEW_ARRAY(double, r->n_inputs);
	e->outputs_before = ASC_NEW_ARRAY(double, r->n_outputs);
	e->outputs_after = ASC_NEW_ARRAY(double, r->n_outputs);
	e->event_before = ASC_NEW_ARRAY(double, size);
	e->event_after = ASC_NEW_ARRAY(double, size);
	e->limit_before = ASC_NEW_ARRAY(double, size);
	e->limit_after = ASC_NEW_ARRAY(double, size);
	if(!e->dt || !e->outputs_before || !e->outputs_after || !e->event_before
			|| !e->event_after || !e->limit_before || !e->limit_after) return NULL;
	return e;
}

/* The final direction is the physical time derivative on the incoming
   constraint manifold. All other directions here are at fixed time. */
static int crossing(IntegratorSystem *sys, int root, int direction, IntegratorSensitivityEvent *e){
	IntegratorIdaData *d = integrator_ida_enginedata(sys);
	struct IdaSensitivity *s = d->sens;
	int ns = s->result->n_inputs;
	double norm = 0, rate_scale = 0;
	double *g = ASC_NEW_ARRAY_CLEAR(double, ns + 1);
	int status = 1;
	if(!g) return 1;
	if(root < d->nbnds){
		struct bnd_boundary *bnd = d->bndlist[root];
		if(bnd_kind(bnd) != e_bnd_rel){
			ERROR_REPORTER_HERE(ASC_USER_ERROR,"Event at t = %g has no differentiable real guard", e->time);
			goto cleanup;
		}
		if(!s->release) e->name = bnd_make_name(sys->system, bnd);
		struct rel_relation *rel = bnd_rel(bnd_real_cond(bnd));
		rate_scale = fabs(rel_nominal(rel)) / ida_sens_scale(sys->x);
		int32 count;
		if(ida_sens_gradient(s, rel, &count)) goto cleanup;
		for(int j = 0; j < count; ++j){
			int m = variable_index(s, s->vars[j]);
			if(m < 0) goto cleanup;
			double *row = ida_sens_row(s, m);
			for(int k = 0; k <= ns; ++k) g[k] += s->partials[j] * row[k];
			norm += fabs(s->partials[j] * row[ns]);
		}
	}else{
		int i = root - d->nbnds;
		/* A direct comparison has no relation nominal. At e.g. a cubic
		   zero, even the derivative scale can vanish. Compare with the
		   guard excursion over this continuous interval as well. */
		int previous = s->result->n_events - 2;
		double start = previous >= 0 ? s->result->events[previous].time : s->result->times[0];
		if(s->guard_peak) rate_scale = s->guard_peak[root] / fmax(ida_sens_scale(sys->x), e->time - start);
		const struct Expr *expr = d->guardroots[i]->guard;
		Asc_DString name;
		Asc_DStringInit(&name);
		WriteExprInfix2Str(&name, expr);
		e->name = Asc_DStringResult(&name);
		double value;
		if(integrator_eval_event_expr(expr, d->guardcontexts[i], &value, seed, s, ns+1, g, &norm)){
			ERROR_REPORTER_HERE(ASC_USER_ERROR,"Cannot differentiate direct guard at t = %g", e->time);
			goto cleanup;
		}
	}
	double rate = g[ns];
	double scale = fmax(norm, rate_scale);
	if(!e->name || !isfinite(rate) || !isfinite(scale)
			|| direction * rate <= sqrt(DBL_EPSILON) * scale){
		ERROR_REPORTER_HERE(ASC_USER_ERROR,
			"Non-transverse or ill-conditioned crossing at t = %g (guard rate %g, scale %g)",
			e->time, rate, scale);
		goto cleanup;
	}
	for(int k = 0; k < ns; ++k){
		double dt = -g[k] / rate;
		if(!isfinite(dt)) goto cleanup;
		if(s->release){
			double size = fmax(fabs(dt), fmax(fabs(e->dt[k]), ida_sens_scale(sys->x) / s->scale[k]));
			if(fabs(dt - e->dt[k]) > sqrt(DBL_EPSILON) * size){
				ERROR_REPORTER_HERE(ASC_USER_ERROR,"Unresolved event order at t = %g", e->time);
				goto cleanup;
			}
		}else{
			e->dt[k] = dt;
		}
	}
	if(!s->release) e->rate = rate;
	status = 0;
cleanup:
	ASC_FREE(g);
	return status;
}

static int roundoff_equal(double a, double b){
	return fabs(a - b) <= 128 * DBL_EPSILON * fmax(1, fmax(fabs(a), fabs(b)));
}

static double sample_direction(struct IdaSensitivity *s, int m, int k){
	if(s->in_event) return ida_sens_row(s, m)[k];
	struct Column c = s->columns[m];
	if(c.kind == STATE) return NV_Ith_S(s->y[k], c.index);
	if(c.kind == DERIVATIVE) return NV_Ith_S(s->yp[k], c.index);
	if(c.kind == MEMORY && s->tangent) return ida_sens_row(s, m)[k];
	return c.kind == PARAMETER && c.index == k;
}

static int sample_seed(void *data, const struct Instance *inst, int pre, double *value, int n, double *row){
	struct IdaSensitivity *s = data;
	int m = ida_sens_find(s, inst);
	if(m >= 0){
		/* The evaluator accumulates absolute contributions to the last
		   direction. Estimate the guard scale from nominal perturbations
		   so multiplying a comparison by a constant preserves the test. */
		const double *dt = s->in_event ? s->result->events[s->result->n_events-1].dt : NULL;
		for(int k = 0; k < n-1; ++k){
			row[k] = sample_direction(s, m, k);
			/* At a fixed threshold U = S + flow*dt may cancel down to
			   roundoff. Include the scale before this cancellation. */
			double size = fabs(row[k]);
			if(dt) size = fmax(size, fabs(ida_sens_row(s, m)[n-1] * dt[k]));
			row[n-1] = fmax(row[n-1], size * s->scale[k]);
		}
	}
	return 0;
}

static int direct_guard_moves(struct IdaSensitivity *s, const struct Expr *expr, struct Instance *context){
	int n = s->result->n_inputs;
	double value, norm, *g = ASC_NEW_ARRAY(double, n+1);
	if(!g) return 1;
	int moves = 0;
	if(integrator_eval_event_expr(expr, context, &value, sample_seed, s, n+1, g, &norm)){
		/* A kink away from the surface has no bearing on this branch. */
		moves = integrator_eval_direct_guard_root(expr, context, &value) || value == 0;
	}else if(!isfinite(norm)){
		moves = 1;
	}else if(fabs(value) <= 32 * DBL_EPSILON * norm){
		double tol = s->in_event ? 128 * DBL_EPSILON * norm : 0;
		for(int k = 0; !moves && k < n; ++k) moves = fabs(g[k]) * s->scale[k] > tol;
	}
	ASC_FREE(g);
	return moves;
}

int ida_sens_check_direct_guard(IntegratorSystem *sys, struct Instance *context, const struct Expr *guard){
	struct IdaSensitivity *s = integrator_ida_enginedata(sys)->sens;
	if(!direct_guard_moves(s, guard, context)) return 0;
	ERROR_REPORTER_HERE(ASC_USER_ERROR,
		"An input can change the outcome of a same-time SWITCH TO at t = %g", integrator_get_t(sys));
	return 1;
}

/* At a crossing use the moving derivatives U, including dt for the
   clock. A second equality with h_p(U) != 0 can split off the common
   event time under perturbation. Endpoint tests use fixed time. */
static int guard_moves(IntegratorIdaData *d, int i){
	struct IdaSensitivity *s = d->sens;
	int n = s->result->n_inputs;
	if(i >= d->nbnds){
		int j = i - d->nbnds;
		return direct_guard_moves(s, d->guardroots[j]->guard, d->guardcontexts[j]);
	}
	int32 count;
	struct rel_relation *rel = bnd_rel(bnd_real_cond(d->bndlist[i]));
	if(ida_sens_gradient(s, rel, &count)) return 1;
	double nominal = fabs(rel_nominal(rel));
	for(int k = 0; k < n; ++k){
		double v = 0, norm = 0;
		for(int j = 0; j < count; ++j){
			int m = variable_index(s, s->vars[j]);
			if(m < 0) return 1;
			double term = s->partials[j] * sample_direction(s, m, k);
			v += term;
			norm += fabs(term);
		}
		double tol = s->in_event ? sqrt(DBL_EPSILON) * fmax(norm, nominal / s->scale[k]) : 0;
		if(!isfinite(v) || fabs(v) > tol) return 1;
	}
	return 0;
}

/* A settled contact can enforce y = r, v = 0 for the remainder of the
   run. Distinguish a persistently zero guard from a missed terminal
   crossing using all root evaluations since the last restart. */
int ida_sens_track_roots(IntegratorIdaData *d, const realtype *g){
	struct IdaSensitivity *s = d->sens;
	if(!s->guard_peak){
		s->guard_peak = ASC_NEW_ARRAY_CLEAR(double, d->nroots);
		if(!s->guard_peak) return 1;
	}
	for(int i = 0; i < d->nroots; ++i){
		if(!isfinite(g[i])) return 1;
		s->guard_peak[i] = fmax(s->guard_peak[i], fabs(g[i]));
	}
	return 0;
}

/* IDA can stop just short of the last zero (e.g. x = 1 - eps at a
   threshold of 1). Never invent a transition or a terminal gradient. */
int ida_sens_check_guards(IntegratorSystem *sys, void *mem, enum IdaSensitivityPoint point){
	IntegratorIdaData *d = integrator_ida_enginedata(sys);
	IntegratorSensitivityResult *r = d->sens->result;
	if(point == IDA_SENS_END && r->sample_events[r->n_samples-1] >= 0) return 0;
	/* Direct comparisons run inside the action loop at event time. */
	int count = point == IDA_SENS_EVENT ? d->nbnds : d->nroots;
	for(int i = 0; i < count; ++i){
		if(i >= d->nbnds && point == IDA_SENS_START){
			if(!guard_moves(d, i)) continue;
		}else{
			double value, scale = 1;
			if(i < d->nbnds){
				struct bnd_boundary *bnd = d->bndlist[i];
				if(bnd_kind(bnd) != e_bnd_rel) continue;
				value = bndman_real_eval(bnd);
				double nominal = fabs(rel_nominal(bnd_rel(bnd_real_cond(bnd))));
				if(nominal > 0) scale = nominal;
			}else{
				int j = i - d->nbnds;
				if(integrator_eval_direct_guard_root(d->guardroots[j]->guard, d->guardcontexts[j], &value)) return 1;
				if(d->sens->guard_peak) scale = d->sens->guard_peak[i];
			}
			if(isfinite(value) && fabs(value) > 32 * DBL_EPSILON * scale) continue;
			if(point != IDA_SENS_END && isfinite(value) && !guard_moves(d, i)) continue;
			if(point == IDA_SENS_END && value == 0 && d->sens->guard_peak && d->sens->guard_peak[i] == 0
					&& IDAGetSensDky(mem, integrator_get_t(sys), 1, d->sens->yp) == IDA_SUCCESS
					&& !guard_moves(d, i)) continue;
		}
		const char *reason = point == IDA_SENS_START ? "An input can change the initial mode"
			: point == IDA_SENS_EVENT ? "An input can change the order of same-time actions"
			: "Unresolved terminal guard. Extend the interval past the crossing";
		ERROR_REPORTER_HERE(ASC_USER_ERROR, "%s (guard %d at t = %g)", reason, i, integrator_get_t(sys));
		return 1;
	}
	return 0;
}

/* A sample coincident with a moving discontinuity has no two-sided
   derivative. Do not silently publish the incoming trace at that sample. */
void ida_sens_label_sample(IntegratorSensitivityResult *r, unsigned long sample){
	int i = r->n_events - 1;
	IntegratorSensitivityEvent *e = &r->events[i];
	if(!roundoff_equal(r->times[sample], e->time)) return;
	r->sample_events[sample] = i;
	if(e->ambiguous_sample){
		size_t size = (size_t)r->n_inputs * r->n_outputs;
		for(size_t j = 0; j < size; ++j) r->values[sample * size + j] = NAN;
	}
}

int ida_sens_enter(IntegratorSystem *sys, void *mem, realtype t, const int *roots){
	IntegratorIdaData *d = integrator_ida_enginedata(sys);
	struct IdaSensitivity *s = d->sens;
	IntegratorSensitivityResult *r = s->result;
	int ns = r->n_inputs, root = -1;
	for(int i = 0; i < d->nroots; ++i){
		if(!roots[i]) continue;
		if(root >= 0){
			ERROR_REPORTER_HERE(ASC_USER_ERROR,"Simultaneous roots at t = %g have no unique sensitivity", t);
			return 1;
		}
		root = i;
	}
	/* A rebound can leave the returned position a few ulps beyond the
	   surface. IDA then reports the release on the very next step. Only
	   compose an opposite crossing of that same boundary after a reset,
	   and require the independently calculated time derivatives to agree. */
	IntegratorSensitivityEvent *prev = r->n_events ? &r->events[r->n_events-1] : NULL;
	struct bnd_boundary *bnd = root >= 0 && root < d->nbnds ? d->bndlist[root] : NULL;
	int close = roundoff_equal(t, prev ? prev->time : r->times[0]);
	/* The two root locations each have their own roundoff error. */
	s->release = prev && s->real_reset && bnd && bnd == s->last_boundary
		&& roots[root] == -prev->direction
		&& fabs(t - prev->time) <= 512 * DBL_EPSILON * fmax(1, fabs(t));
	if(root < 0 || (close && !s->release)){
		ERROR_REPORTER_HERE(ASC_USER_ERROR,"Expected a single isolated sensitivity event at t = %g", t);
		return 1;
	}
	if(IDAGetSensDky(mem, t, 0, s->y) != IDA_SUCCESS) return 1;
	if(!s->tangent){
		if((size_t)s->n_vars > SIZE_MAX / sizeof(double) / (ns + 1)) return 1;
		s->tangent = ASC_NEW_ARRAY_CLEAR(double, (size_t)s->n_vars * (ns + 1));
		s->pre = ASC_NEW_ARRAY_CLEAR(double *, s->n_vars);
		s->pairs = ASC_NEW_ARRAY_CLEAR(int, s->n_master);
		if(!s->tangent || !s->pre || !s->pairs) return 1;
		for(int i = 0; i < sys->n_y; ++i){
			if(!sys->ydot[i]) continue;
			s->pairs[var_mindex(sys->y[i])] = var_mindex(sys->ydot[i]) + 1;
			++s->n_diff;
		}
		for(int m = 0; m < s->n_vars; ++m){
			if(s->columns[m].kind == PARAMETER) ida_sens_row(s, m)[s->columns[m].index] = 1;
		}
	}
	IntegratorSensitivityEvent *e = s->release ? prev : new_event(s);
	if(!e) return 1;
	s->last_boundary = s->release ? NULL : bnd;
	if(!s->release){
		e->time = t;
		e->direction = roots[root];
		s->iteration = 0;
		s->action_capacity = 0;
		s->real_reset = 0;
	}
	double *clock = ida_sens_row(s, s->time_index);
	memset(clock, 0, ns * sizeof(double));
	clock[ns] = 1;
	for(int i = 0; i < sys->n_y; ++i){
		if(!sys->ydot[i]) continue;
		double *row = ida_sens_row(s, var_mindex(sys->y[i]));
		for(int k = 0; k < ns; ++k) row[k] = NV_Ith_S(s->y[k], i);
		row[ns] = var_value(sys->ydot[i]);
	}
	if(project(sys) || crossing(sys, root, roots[root], e)) return 1;
	for(int i = 0; !s->release && i < r->n_outputs; ++i){
		struct var_variable *out = s->variables[s->outputs[i]];
		e->outputs_before[i] = var_value(out);
		memcpy(e->limit_before + (size_t)i * ns, ida_sens_row(s, s->outputs[i]), ns * sizeof(double));
	}
	/* Transport all rows to the moving root before evaluating any actions. */
	for(int m = 0; m < s->n_vars; ++m){
		double *row = ida_sens_row(s, m);
		for(int k = 0; k < ns; ++k){
			row[k] += row[ns] * e->dt[k];
			if(!isfinite(row[k])) return 1;
		}
	}
	for(int i = 0; !s->release && i < r->n_outputs; ++i){
		double *row = ida_sens_row(s, s->outputs[i]);
		memcpy(e->event_before + (size_t)i * ns, row, ns * sizeof(double));
	}
	ASC_FREE(s->guard_peak);
	s->guard_peak = NULL;
	s->in_event = 1;
	return 0;
}

static int record_action(IntegratorSystem *sys, struct Instance *target){
	struct IdaSensitivity *s = integrator_ida_enginedata(sys)->sens;
	IntegratorSensitivityEvent *e = &s->result->events[s->result->n_events-1];
	if(e->n_actions == s->action_capacity){
		if(s->action_capacity > INT_MAX / 2) return 1;
		int size = s->action_capacity ? 2*s->action_capacity : 4;
		if((size_t)size > SIZE_MAX / sizeof(*e->actions)) return 1;
		IntegratorSensitivityAction *actions = ASC_REALLOC(e->actions, (size_t)size * sizeof(*actions));
		if(!actions) return 1;
		s->action_capacity = size;
		e->actions = actions;
	}
	IntegratorSensitivityAction *a = &e->actions[e->n_actions++];
	a->iteration = s->iteration;
	a->target = WriteInstanceNameString(target, sys->instance);
	return !a->target;
}

int ida_sens_reset(IntegratorSystem *sys, struct Instance *target, struct Instance *context,
		const struct Expr *rhs){
	struct IdaSensitivity *s = integrator_ida_enginedata(sys)->sens;
	if(!s->in_event || record_action(sys, target)) return 1;
	/* Discrete labels select the differentiated path and have no real row. */
	if(!rhs) return 0;
	s->real_reset = 1;
	int m = ida_sens_find(s, target), ns = s->result->n_inputs;
	if(m < 0 || (s->columns[m].kind != MEMORY && (m >= s->n_master || !s->pairs[m]))){
		ERROR_REPORTER_HERE(ASC_USER_ERROR,"Missing sensitivity transfer for the REINIT target");
		return 1;
	}
	double *row = ida_sens_row(s, m);
	if(!s->pre[m]){
		s->pre[m] = ASC_NEW_ARRAY(double, ns+1);
		if(!s->pre[m]) return 1;
		memcpy(s->pre[m], row, ns * sizeof(double));
		s->pre[m][ns] = RealAtomValue(target);
	}
	double value;
	if(integrator_eval_event_expr(rhs, context, &value, seed, s, ns, row, NULL)){
		ERROR_REPORTER_HERE(ASC_USER_ERROR,"Cannot differentiate REINIT at t = %g", integrator_get_t(sys));
		return 1;
	}
	return 0;
}

/* Run after every primal consistency solve, including the final restart.
   A later action at the same moving time can read the new algebraics,
   derivatives and pre values. Keep the clock direction equal to dt for
   every projection and convert to fixed time only on leaving the event. */
int ida_sens_project_event(IntegratorSystem *sys){
	struct IdaSensitivity *s = integrator_ida_enginedata(sys)->sens;
	int ns = s->result->n_inputs, nd = 0;
	if(!s->in_event) return 1;
	for(int m = 0; m < s->n_vars; ++m){
		if(s->pre[m]){
			ASC_FREE(s->pre[m]);
			s->pre[m] = NULL;
		}
		if(s->columns[m].kind == STATE || s->columns[m].kind == DERIVATIVE){
			s->columns[m].kind = CONSTANT;
			ida_sens_row(s, m)[ns] = 0;
		}
	}
	/* Index and incidence may change. A different set of differential
	   coordinates would require an explicit differentiable transfer. */
	for(int i = 0; i < sys->n_y; ++i){
		int m = var_mindex(sys->y[i]);
		int v = sys->ydot[i] ? var_mindex(sys->ydot[i]) : -1;
		if(m < 0 || m >= s->n_master || s->variables[m] != sys->y[i]
				|| s->pairs[m] != v + 1) goto invalid;
		s->columns[m] = (struct Column){STATE, i};
		if(sys->ydot[i]){
			if(v < 0 || v >= s->n_master || s->variables[v] != sys->ydot[i]) goto invalid;
			s->columns[v] = (struct Column){DERIVATIVE, i};
			ida_sens_row(s, m)[ns] = var_value(sys->ydot[i]);
			++nd;
		}
	}
	if(nd != s->n_diff) goto invalid;
	++s->iteration;
	return project(sys);

invalid:
	ERROR_REPORTER_HERE(ASC_USER_ERROR,"Sensitivity restart requires unchanged differential state and derivative pairs");
	return 1;
}

static int restart(IntegratorSystem *sys, void *mem, IntegratorSensitivityEvent *e){
	struct IdaSensitivity *s = integrator_ida_enginedata(sys)->sens;
	int ns = s->result->n_inputs;
	if(ida_sens_check_outputs(s)) return 1;
	for(int i = 0; i < sys->n_y; ++i){
		double *y = ida_sens_row(s, var_mindex(sys->y[i]));
		double *yp = sys->ydot[i] ? ida_sens_row(s, var_mindex(sys->ydot[i])) : NULL;
		for(int k = 0; k < ns; ++k){
			double a = y[k] - y[ns] * e->dt[k];
			double b = yp ? yp[k] - yp[ns] * e->dt[k] : 0;
			if(!isfinite(a) || !isfinite(b)) return 1;
			NV_Ith_S(s->y[k], i) = a;
			NV_Ith_S(s->yp[k], i) = b;
		}
	}
	if(ida_sens_restart(sys, mem) || IDASetSensErrCon(mem, 1)){
		ERROR_REPORTER_HERE(ASC_USER_ERROR,"Unable to restart forward sensitivities at t = %g", e->time);
		return 1;
	}
	return 0;
}

int ida_sens_leave(IntegratorSystem *sys, void *mem, int reconfigured){
	struct IdaSensitivity *s = integrator_ida_enginedata(sys)->sens;
	IntegratorSensitivityResult *r = s->result;
	IntegratorSensitivityEvent *e = &r->events[r->n_events-1];
	int ns = r->n_inputs;
	s->in_event = 0;
	/* Only a surface retained through settling can produce a numerical
	   release. A finite reset off the surface starts a new interval. */
	if(s->last_boundary && !bnd_ida_crossed(s->last_boundary)) s->last_boundary = NULL;
	if(!reconfigured){
		if(s->release) return 0;
		size_t bytes = (size_t)r->n_outputs * ns * sizeof(double);
		memcpy(e->outputs_after, e->outputs_before, r->n_outputs * sizeof(double));
		memcpy(e->limit_after, e->limit_before, bytes);
		memcpy(e->event_after, e->event_before, bytes);
	}else{
		if(restart(sys, mem, e)) return 1;
		int moving = 0, jump = 0;
		for(int k = 0; k < ns; ++k) moving |= e->dt[k] != 0;
		for(int i = 0; i < r->n_outputs; ++i){
			struct var_variable *out = s->variables[s->outputs[i]];
			double *row = ida_sens_row(s, s->outputs[i]);
			e->outputs_after[i] = var_value(out);
			if(!roundoff_equal(e->outputs_before[i], e->outputs_after[i])) jump = 1;
			for(int k = 0; k < ns; ++k){
				size_t j = (size_t)i * ns + k;
				e->event_after[j] = row[k];
				e->limit_after[j] = row[k] - row[ns] * e->dt[k];
				if(!isfinite(e->event_after[j]) || !isfinite(e->limit_after[j])) return 1;
				if(!roundoff_equal(e->limit_before[j], e->limit_after[j])) jump = 1;
			}
		}
		e->ambiguous_sample = moving && jump;
	}
	for(unsigned long i = s->sampled; i && roundoff_equal(r->times[i-1], e->time); --i){
		ida_sens_label_sample(r, i-1);
	}
	return 0;
}
