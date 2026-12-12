/* Forward derivatives of isolated zero crossings and resets.
   GPL-2.0-or-later, as for the ASCEND IDA wrapper. */
#include "idasensimpl.h"

#include <ascend/compiler/atomvalue.h>
#include <ascend/compiler/exprio.h>
#include <ascend/compiler/instquery.h>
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

/* At the first real assignment of an event, pre and current real
   variables have the same values and moving derivatives. */
static int seed(void *data, const struct Instance *inst, int pre, double *value, int n, double *row){
	struct IdaSensitivity *s = data;
	int m = ida_sens_find(s, inst);
	if(m >= 0) memcpy(row, ida_sens_row(s, m), n * sizeof(double));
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
	e->event_before = ASC_NEW_ARRAY(double, size);
	e->event_after = ASC_NEW_ARRAY(double, size);
	e->limit_before = ASC_NEW_ARRAY(double, size);
	e->limit_after = ASC_NEW_ARRAY(double, size);
	if(!e->dt || !e->event_before || !e->event_after || !e->limit_before || !e->limit_after) return NULL;
	return e;
}

/* The final direction is the physical time derivative on the incoming
   constraint manifold. All other directions here are at fixed time. */
static int crossing(IntegratorSystem *sys, int root, IntegratorSensitivityEvent *e){
	IntegratorIdaData *d = integrator_ida_enginedata(sys);
	struct IdaSensitivity *s = d->sens;
	int ns = s->result->n_inputs;
	double norm = 0, nominal = 0;
	double *g = ASC_NEW_ARRAY_CLEAR(double, ns + 1);
	int status = 1;
	if(!g) return 1;
	if(root < d->nbnds){
		struct bnd_boundary *bnd = d->bndlist[root];
		if(bnd_kind(bnd) != e_bnd_rel){
			ERROR_REPORTER_HERE(ASC_USER_ERROR,"Event at t = %g has no differentiable real guard", e->time);
			goto cleanup;
		}
		e->name = bnd_make_name(sys->system, bnd);
		struct rel_relation *rel = bnd_rel(bnd_real_cond(bnd));
		nominal = fabs(rel_nominal(rel));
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
	e->rate = g[ns];
	double scale = fmax(norm, nominal / ida_sens_scale(sys->x));
	if(!e->name || !isfinite(e->rate) || !isfinite(scale)
			|| e->direction * e->rate <= sqrt(DBL_EPSILON) * scale){
		ERROR_REPORTER_HERE(ASC_USER_ERROR,
			"Non-transverse or ill-conditioned crossing at t = %g (guard rate %g, scale %g)",
			e->time, e->rate, scale);
		goto cleanup;
	}
	for(int k = 0; k < ns; ++k){
		e->dt[k] = -g[k] / e->rate;
		if(!isfinite(e->dt[k])) goto cleanup;
	}
	status = 0;
cleanup:
	ASC_FREE(g);
	return status;
}

static int roundoff_equal(double a, double b){
	return fabs(a - b) <= 128 * DBL_EPSILON * fmax(1, fmax(fabs(a), fabs(b)));
}

static double initial_direction(struct IdaSensitivity *s, int m, int k){
	struct Column c = s->columns[m];
	if(c.kind == STATE) return NV_Ith_S(s->y[k], c.index);
	if(c.kind == DERIVATIVE) return NV_Ith_S(s->yp[k], c.index);
	return c.kind == PARAMETER && c.index == k;
}

static int initial_seed(void *data, const struct Instance *inst, int pre, double *value, int n, double *row){
	struct IdaSensitivity *s = data;
	int m = ida_sens_find(s, inst);
	if(m >= 0){
		for(int k = 0; k < n; ++k) row[k] = initial_direction(s, m, k);
	}
	return 0;
}

/* IDA ignores an initial zero. A parameter perturbation that moves the
   initial point across that zero can change the very first mode. */
static int initial_guard_moves(IntegratorIdaData *d, int i){
	struct IdaSensitivity *s = d->sens;
	int n = s->result->n_inputs;
	if(i < d->nbnds){
		int32 count;
		if(ida_sens_gradient(s, bnd_rel(bnd_real_cond(d->bndlist[i])), &count)) return 1;
		for(int k = 0; k < n; ++k){
			double v = 0;
			for(int j = 0; j < count; ++j){
				int m = variable_index(s, s->vars[j]);
				if(m < 0) return 1;
				v += s->partials[j] * initial_direction(s, m, k);
			}
			if(v != 0) return 1;
		}
		return 0;
	}
	int j = i - d->nbnds;
	double value, *g = ASC_NEW_ARRAY(double, n);
	if(!g) return 1;
	int moves = integrator_eval_event_expr(d->guardroots[j]->guard, d->guardcontexts[j],
			&value, initial_seed, s, n, g, NULL);
	for(int k = 0; !moves && k < n; ++k) moves = g[k] != 0;
	ASC_FREE(g);
	return moves;
}

/* IDA can stop just short of the last zero (e.g. x = 1 - eps at a
   threshold of 1). Never invent a transition or a terminal gradient. */
int ida_sens_check_endpoint(IntegratorSystem *sys, int at_start){
	IntegratorIdaData *d = integrator_ida_enginedata(sys);
	IntegratorSensitivityResult *r = d->sens->result;
	if(!at_start && r->sample_events[r->n_samples-1] >= 0) return 0;
	for(int i = 0; i < d->nroots; ++i){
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
		}
		if(!isfinite(value) || fabs(value) <= 32 * DBL_EPSILON * scale){
			if(at_start && isfinite(value) && !initial_guard_moves(d, i)) continue;
			ERROR_REPORTER_HERE(ASC_USER_ERROR, at_start
				? "An input can change the active guard at initial time %g"
				: "Unresolved guard at final time %g. Extend the interval past the crossing", integrator_get_t(sys));
			return 1;
		}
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
	if(root < 0 || roundoff_equal(t, r->n_events ? r->events[r->n_events-1].time : r->times[0])){
		ERROR_REPORTER_HERE(ASC_USER_ERROR,"Expected a single isolated sensitivity event at t = %g", t);
		return 1;
	}
	if(IDAGetSensDky(mem, t, 0, s->y) != IDA_SUCCESS) return 1;
	if(!s->tangent){
		if((size_t)s->n_vars > SIZE_MAX / sizeof(double) / (ns + 1)) return 1;
		s->tangent = ASC_NEW_ARRAY_CLEAR(double, (size_t)s->n_vars * (ns + 1));
		s->before = ASC_NEW_ARRAY(double, r->n_outputs);
		if(!s->tangent || !s->before) return 1;
		for(int m = 0; m < s->n_vars; ++m){
			if(s->columns[m].kind == PARAMETER) ida_sens_row(s, m)[s->columns[m].index] = 1;
		}
	}
	IntegratorSensitivityEvent *e = new_event(s);
	if(!e) return 1;
	e->time = t;
	e->direction = roots[root];
	double *clock = ida_sens_row(s, s->time_index);
	memset(clock, 0, ns * sizeof(double));
	clock[ns] = 1;
	for(int i = 0; i < sys->n_y; ++i){
		if(!sys->ydot[i]) continue;
		double *row = ida_sens_row(s, var_mindex(sys->y[i]));
		for(int k = 0; k < ns; ++k) row[k] = NV_Ith_S(s->y[k], i);
		row[ns] = var_value(sys->ydot[i]);
	}
	if(project(sys) || crossing(sys, root, e)) return 1;
	for(int i = 0; i < r->n_outputs; ++i){
		struct var_variable *out = sys->y[s->outputs[i]];
		s->before[i] = var_value(out);
		memcpy(e->limit_before + (size_t)i * ns, ida_sens_row(s, var_mindex(out)), ns * sizeof(double));
	}
	/* Transport all rows to the moving root before evaluating any actions. */
	for(int m = 0; m < s->n_vars; ++m){
		double *row = ida_sens_row(s, m);
		for(int k = 0; k < ns; ++k){
			row[k] += row[ns] * e->dt[k];
			if(!isfinite(row[k])) return 1;
		}
	}
	for(int i = 0; i < r->n_outputs; ++i){
		double *row = ida_sens_row(s, var_mindex(sys->y[s->outputs[i]]));
		memcpy(e->event_before + (size_t)i * ns, row, ns * sizeof(double));
	}
	s->in_event = 1;
	s->resets = 0;
	return 0;
}

int ida_sens_reset(IntegratorSystem *sys, struct Instance *target, struct Instance *context,
		const struct Expr *rhs){
	struct IdaSensitivity *s = integrator_ida_enginedata(sys)->sens;
	int m = ida_sens_find(s, target);
	if(s->resets || m < 0 || s->columns[m].kind != STATE){
		ERROR_REPORTER_HERE(ASC_USER_ERROR,
			"Forward sensitivities require at most one differential reset per crossing");
		return 1;
	}
	double value;
	if(integrator_eval_event_expr(rhs, context, &value, seed, s, s->result->n_inputs, ida_sens_row(s, m), NULL)){
		ERROR_REPORTER_HERE(ASC_USER_ERROR,"Cannot differentiate REINIT at t = %g", integrator_get_t(sys));
		return 1;
	}
	++s->resets;
	return 0;
}

/* The fixed-time tangent on the new branch differs from the transported
   derivative by -f+ dt. Recover the dependent rows with the new equations. */
static int restart(IntegratorSystem *sys, void *mem, IntegratorSensitivityEvent *e){
	struct IdaSensitivity *s = integrator_ida_enginedata(sys)->sens;
	int ns = s->result->n_inputs;
	memset(ida_sens_row(s, s->time_index), 0, ns * sizeof(double));
	for(int i = 0; i < sys->n_y; ++i){
		int m = var_mindex(sys->y[i]);
		struct Column c = s->columns[m];
		if(c.kind != STATE || c.index != i || (sys->ydot[i]
				&& (s->columns[var_mindex(sys->ydot[i])].kind != DERIVATIVE
					|| s->columns[var_mindex(sys->ydot[i])].index != i))){
			ERROR_REPORTER_HERE(ASC_USER_ERROR,"Sensitivity restart requires unchanged state coordinates");
			return 1;
		}
		if(!sys->ydot[i]) continue;
		double *row = ida_sens_row(s, m);
		row[ns] = var_value(sys->ydot[i]);
		for(int k = 0; k < ns; ++k) row[k] -= row[ns] * e->dt[k];
	}
	if(project(sys)) return 1;
	for(int i = 0; i < sys->n_y; ++i){
		double *y = ida_sens_row(s, var_mindex(sys->y[i]));
		double *yp = sys->ydot[i] ? ida_sens_row(s, var_mindex(sys->ydot[i])) : NULL;
		for(int k = 0; k < ns; ++k){
			NV_Ith_S(s->y[k], i) = y[k];
			NV_Ith_S(s->yp[k], i) = yp ? yp[k] : 0;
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
	if(!reconfigured){
		size_t bytes = (size_t)r->n_outputs * ns * sizeof(double);
		memcpy(e->limit_after, e->limit_before, bytes);
		memcpy(e->event_after, e->event_before, bytes);
	}else{
		if(restart(sys, mem, e)) return 1;
		int moving = 0, jump = 0;
		for(int k = 0; k < ns; ++k) moving |= e->dt[k] != 0;
		for(int i = 0; i < r->n_outputs; ++i){
			struct var_variable *out = sys->y[s->outputs[i]];
			double *row = ida_sens_row(s, var_mindex(out));
			if(!roundoff_equal(s->before[i], var_value(out))) jump = 1;
			for(int k = 0; k < ns; ++k){
				size_t j = (size_t)i * ns + k;
				e->limit_after[j] = row[k];
				e->event_after[j] = row[k] + row[ns] * e->dt[k];
				if(!isfinite(e->event_after[j])) return 1;
				if(!roundoff_equal(e->limit_before[j], row[k])) jump = 1;
			}
		}
		e->ambiguous_sample = moving && jump;
	}
	if(s->sampled) ida_sens_label_sample(r, s->sampled - 1);
	return 0;
}
