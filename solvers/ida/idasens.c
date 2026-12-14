/* Analytic forward sensitivities for index-one DAEs.
   GPL-2.0-or-later, as for the ASCEND IDA wrapper. */
#include "idasensimpl.h"
#include "idaanalyse.h"
#include "idaboundary.h"

#include <ascend/integrator/samplelist.h>
#include <ascend/linear/linsolqr.h>
#include <ascend/system/bndman.h>
#include <ascend/system/relman.h>
#include <ascend/system/slv_client.h>
#include <ascend/utilities/error.h>
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

int ida_sens_find(struct IdaSensitivity *s, const struct Instance *inst){
	for(int i = 0; i < s->n_vars; ++i){
		if(var_instance(s->variables[i]) == inst) return i;
	}
	return -1;
}

static int state_index(IntegratorSystem *sys, struct Instance *inst){
	for(int i = 0; i < sys->n_y; ++i){
		if(var_instance(sys->y[i]) == inst) return i;
	}
	return -1;
}

int ida_sens_check_outputs(struct IdaSensitivity *s){
	for(int i = 0; i < s->result->n_outputs; ++i){
		enum Kind kind = s->columns[s->outputs[i]].kind;
		if(kind != STATE && kind != MEMORY){
			ERROR_REPORTER_HERE(ASC_USER_ERROR,"Sensitivity output %d is absent in the active mode", i);
			return 1;
		}
	}
	return 0;
}

double ida_sens_scale(struct var_variable *v){
	double a = fabs(var_nominal(v));
	if(!isfinite(a) || a == 0) a = fabs(var_value(v));
	return (isfinite(a) && a > 0) ? a : 1.0;
}

/* Resolve identities before mutating the model. Parameter inputs may occur
   only in INITIAL. Restrict them to real, fixed solver variables in this
   system, excluding time and event memory. */
static int prepare(IntegratorSystem *sys, struct IdaSensitivity *s, long i0, long i1){
	const IntegratorSensitivityRequest *q = s->request;
	struct var_variable **vars = slv_get_master_var_list(sys->system);
	struct rel_relation **rels = slv_get_master_rel_list(sys->system);
	int nv = slv_get_num_master_vars(sys->system);
	int nu = slv_get_num_master_unattached(sys->system);
	int nr = slv_get_num_master_rels(sys->system);
	int width = 1;
	double time;
	double start = samplelist_get(sys->samples, i0);

	if(!sys->x || !sys->y || !sys->ydot){
		ERROR_REPORTER_HERE(ASC_USER_ERROR,"Analyse the IDA system before requesting sensitivities");
		return 1;
	}
	time = integrator_get_t(sys);
	if(!isfinite(time) || !isfinite(start)
			|| fabs(time - start) > 16 * DBL_EPSILON * fmax(1.0, fabs(start))){
		ERROR_REPORTER_HERE(ASC_USER_ERROR,"Set the model time to the first requested sensitivity sample");
		return 1;
	}
	for(long i = i0 + 1; i <= i1; ++i){
		double next = samplelist_get(sys->samples, i);
		if(!isfinite(next) || next <= time){
			ERROR_REPORTER_HERE(ASC_USER_ERROR,"Sensitivity sample times must be finite and increasing");
			return 1;
		}
		time = next;
	}
	if(ida_refresh_event_roots(sys) || nu > INT_MAX - nv || s->result->n_inputs == INT_MAX) return 1;
	if(strcmp(SLV_PARAM_CHAR(&sys->params, IDA_PARAM_CALCIC), "YA_YDP")){
		ERROR_REPORTER_HERE(ASC_USER_ERROR,"Forward sensitivities require calcic=YA_YDP");
		return 1;
	}
	if(q->n_initial && integrator_has_initial_relations(sys)){
		ERROR_REPORTER_HERE(ASC_USER_ERROR,"Select fixed parameters of INITIAL instead of a solved initial state");
		return 1;
	}
	for(int i = 0; i < nr; ++i){
		int n = rel_n_incidences(rels[i]);
		if(n > width) width = n;
	}
	IntegratorIdaData *d = integrator_ida_enginedata(sys);
	for(int i = 0; i < d->nbnds; ++i){
		if(bnd_kind(d->bndlist[i]) != e_bnd_rel) continue;
		int n = rel_n_incidences(bnd_rel(bnd_real_cond(d->bndlist[i])));
		if(n > width) width = n;
	}
	s->n_master = nv;
	s->n_vars = nv + nu;
	s->variables = ASC_NEW_ARRAY(struct var_variable *, s->n_vars);
	if(!s->variables) return 1;
	memcpy(s->variables, vars, nv * sizeof(*vars));
	if(nu) memcpy(s->variables + nv, slv_get_master_unattached_list(sys->system), nu * sizeof(*vars));
	s->time_index = ida_sens_find(s, var_instance(sys->x));
	if(s->time_index < 0) return 1;
	s->vars = ASC_NEW_ARRAY(struct var_variable *, width);
	s->partials = ASC_NEW_ARRAY(double, width);
	s->scale = ASC_NEW_ARRAY(realtype, s->result->n_inputs);
	s->outputs = ASC_NEW_ARRAY(int, q->n_outputs);
	s->columns = ASC_NEW_ARRAY_CLEAR(struct Column, s->n_vars);
	if(!s->vars || !s->partials || !s->scale || !s->outputs || !s->columns) return 1;
	for(int m = 0; m < s->n_vars; ++m){
		if(var_flags(s->variables[m]) & VAR_DISCRETE) s->columns[m].kind = MEMORY;
	}

	for(int k = 0; k < q->n_parameters; ++k){
		int j = ida_sens_find(s, q->parameters[k]);
		if(j < 0 || j == s->time_index || !var_fixed(s->variables[j])
				|| state_index(sys, q->parameters[k]) >= 0
				|| (var_flags(s->variables[j]) & (VAR_SVAR | VAR_DERIV | VAR_DISCRETE
						| VAR_INTEGER | VAR_BINARY | VAR_SEMICONT)) != VAR_SVAR){
			ERROR_REPORTER_HERE(ASC_USER_ERROR,"Sensitivity parameter %d must be a fixed real solver variable", k);
			return 1;
		}
		if(s->columns[j].kind == PARAMETER){
			ERROR_REPORTER_HERE(ASC_USER_ERROR,"Repeated sensitivity parameter at index %d", k);
			return 1;
		}
		s->columns[j] = (struct Column){PARAMETER, k};
		s->result->input_values[k] = var_value(s->variables[j]);
		s->scale[k] = ida_sens_scale(s->variables[j]);
	}
	for(int k = 0; k < q->n_initial; ++k){
		int i = state_index(sys, q->initial_states[k]);
		if(i < 0 || !sys->ydot[i]){
			ERROR_REPORTER_HERE(ASC_USER_ERROR,"Initial input %d must be a prescribed differential state", k);
			return 1;
		}
		for(int j = 0; j < k; ++j){
			if(q->initial_states[j] == q->initial_states[k]){
				ERROR_REPORTER_HERE(ASC_USER_ERROR,"Repeated initial input at index %d", k);
				return 1;
			}
		}
		s->result->input_values[q->n_parameters + k] = var_value(sys->y[i]);
		s->scale[q->n_parameters + k] = ida_sens_scale(sys->y[i]);
	}
	for(int i = 0; i < q->n_outputs; ++i){
		int m = ida_sens_find(s, q->outputs[i]);
		if(m < 0 || (s->columns[m].kind != MEMORY && state_index(sys, q->outputs[i]) < 0)){
			ERROR_REPORTER_HERE(ASC_USER_ERROR,"Sensitivity output %d must be an active state, algebraic variable or real event memory", i);
			return 1;
		}
		s->outputs[i] = m;
	}
	return 0;
}

int ida_sens_solve(IntegratorSystem *sys, long i0, long i1,
		const IntegratorSensitivityRequest *q, IntegratorSensitivityResult *r){
	IntegratorIdaData *d = integrator_ida_enginedata(sys);
	struct IdaSensitivity s = {.request = q, .result = r};
	int status = 1;
	if(d->sens || prepare(sys, &s, i0, i1)) goto cleanup;
	d->sens = &s;
	/* A previous solve cannot supply the derivatives for a new request. */
	sys->initial_mode_prepared = 0;
	status = integrator_solve(sys, i0, i1);
	d->sens = NULL;
	if(status) sys->initial_mode_prepared = 0;

cleanup:
	if(s.y) N_VDestroyVectorArray(s.y, r->n_inputs);
	if(s.yp) N_VDestroyVectorArray(s.yp, r->n_inputs);
	if(s.pre){
		for(int m = 0; m < s.n_vars; ++m) ASC_FREE(s.pre[m]);
	}
	ASC_FREE(s.pre);
	ASC_FREE(s.pairs);
	ASC_FREE(s.guard_peak);
	ASC_FREE(s.variables);
	ASC_FREE(s.tangent);
	ASC_FREE(s.columns);
	ASC_FREE(s.outputs);
	ASC_FREE(s.scale);
	ASC_FREE(s.vars);
	ASC_FREE(s.partials);
	ASC_FREE(s.initial);
	return status;
}

/* The usual IDA Jacobian filter excludes fixed parameters. Here we need
   their partials as well, and compute each row just once for all inputs. */
int ida_sens_gradient(struct IdaSensitivity *s, struct rel_relation *rel, int32 *n){
	const var_filter_t all = {VAR_SVAR, VAR_SVAR};
	if(relman_diff3(rel, &all, s->partials, s->vars, n, TRUE)) return 1;
	for(int j = 0; j < *n; ++j){
		if(!isfinite(s->partials[j])) return 1;
	}
	return 0;
}

/* Share a scaled sparse factorization across all directions, at startup
   and for each projection of the differentiated event constraints. */
int ida_sens_linear_solve(mtx_matrix_t matrix, int n, int nrhs, double *values, const double *scale){
	mtx_region_t region;
	linsolqr_system_t ls;
	int status = 1;
	region.row.low = region.col.low = 0;
	region.row.high = region.col.high = n - 1;
	ls = linsolqr_create_default();
	if(!ls) return 1;
	linsolqr_set_matrix(ls, matrix);
	linsolqr_set_region(ls, region);
	for(int k = 0; k < nrhs; ++k){
		linsolqr_add_rhs(ls, values + (size_t)k * n, FALSE);
	}
	if(linsolqr_prep(ls, linsolqr_fmethod_to_fclass(linsolqr_fmethod(ls)))
			|| linsolqr_reorder(ls, &region, linsolqr_rmethod(ls))
			|| linsolqr_factor(ls, linsolqr_fmethod(ls)) || linsolqr_rank(ls) != n) goto cleanup;
	for(int k = 0; k < nrhs; ++k){
		double *rhs = values + (size_t)k * n;
		if(linsolqr_solve(ls, rhs) || linsolqr_copy_solution(ls, rhs, rhs)) goto cleanup;
		for(int j = 0; j < n; ++j){
			rhs[j] *= scale[j];
			if(!isfinite(rhs[j])) goto cleanup;
		}
	}
	status = 0;

cleanup:
	if(ls) linsolqr_destroy(ls);
	return status;
}

/* At the converged INITIAL solution, solve I_u du = -I_p with one sparse
   factorization and one RHS per parameter. Scale the unknowns by their
   nominals and each row by its largest scaled coefficient. */
int ida_sens_initial(IntegratorSystem *sys){
	IntegratorIdaData *d = integrator_ida_enginedata(sys);
	struct IdaSensitivity *s = d->sens;
	const int np = s->request->n_parameters;
	struct var_variable **vars = slv_get_solvers_var_list(sys->system);
	struct rel_relation **rels = slv_get_solvers_rel_list(sys->system);
	const int nv = slv_get_num_solvers_vars(sys->system);
	const int nr = slv_get_num_solvers_rels(sys->system);
	const int n = slv_count_solvers_rels(sys->system, &d->rfilter);
	double *scale = NULL;
	mtx_matrix_t matrix = NULL;
	int row = 0, col = 0, status = 1;

	if(np <= 0 || n <= 0 || n != slv_count_solvers_vars(sys->system, &d->vfilter)
			|| (size_t)n > SIZE_MAX / sizeof(double) / np) goto cleanup;
	s->n_initial_unknowns = n;
	s->initial = ASC_NEW_ARRAY_CLEAR(double, (size_t)n * np);
	scale = ASC_NEW_ARRAY(double, n);
	matrix = mtx_create();
	if(!s->initial || !scale || !matrix) goto cleanup;
	mtx_set_order(matrix, n);
	for(int i = 0; i < nv; ++i){
		if(!var_apply_filter(vars[i], &d->vfilter)) continue;
		int j = var_mindex(vars[i]);
		if(s->columns[j].kind == PARAMETER) goto cleanup;
		s->columns[j] = (struct Column){INITIAL_UNKNOWN, col};
		scale[col++] = ida_sens_scale(vars[i]);
	}
	for(int i = 0; i < nr; ++i){
		int32 count;
		double norm = 0;
		if(!rel_apply_filter(rels[i], &d->rfilter)) continue;
		if(ida_sens_gradient(s, rels[i], &count)) goto cleanup;
		for(int j = 0; j < count; ++j){
			struct Column c = s->columns[var_mindex(s->vars[j])];
			if(c.kind == INITIAL_UNKNOWN){
				s->partials[j] *= scale[c.index];
				norm = fmax(norm, fabs(s->partials[j]));
			}
		}
		if(norm == 0 || !isfinite(norm)) goto cleanup;
		for(int j = 0; j < count; ++j){
			struct Column c = s->columns[var_mindex(s->vars[j])];
			if(c.kind != INITIAL_UNKNOWN && c.kind != PARAMETER) continue;
			double value = s->partials[j] / norm;
			if(!isfinite(value)) goto cleanup;
			if(c.kind == INITIAL_UNKNOWN && value != 0){
				mtx_coord_t coord = {row, c.index};
				mtx_fill_value(matrix, &coord, value);
			}else if(c.kind == PARAMETER){
				s->initial[(size_t)c.index * n + row] -= value;
			}
		}
		++row;
	}

	status = ida_sens_linear_solve(matrix, n, np, s->initial, scale);
cleanup:
	if(matrix) asc_mtx_destroy(matrix);
	ASC_FREE(scale);
	if(status) ERROR_REPORTER_HERE(ASC_USER_ERROR,"Cannot differentiate INITIAL. Check for singular or undefined derivatives");
	return status;
}

/* IDAS calls this with its trial state. A Newton matrix F_y + cj F_ydot
   would discard the independent coefficients needed for the tangent. */
static int residual(int ns, realtype t, N_Vector y, N_Vector yp, N_Vector res,
		N_Vector *sy, N_Vector *syp, N_Vector *sr, void *user_data,
		N_Vector tmp1, N_Vector tmp2, N_Vector tmp3){
	IntegratorSystem *sys = user_data;
	IntegratorIdaData *d = integrator_ida_enginedata(sys);
	struct IdaSensitivity *s = d->sens;
	integrator_set_t(sys, t);
	integrator_set_y(sys, NV_DATA_S(y));
	integrator_set_ydot(sys, NV_DATA_S(yp));
	for(int i = 0; i < d->nrels; ++i){
		int32 count;
		if(ida_sens_gradient(s, d->rellist[i], &count)) return 1;
		for(int k = 0; k < ns; ++k) NV_Ith_S(sr[k], i) = 0;
		for(int j = 0; j < count; ++j){
			struct Column c = s->columns[var_mindex(s->vars[j])];
			double a = s->partials[j];
			if(c.kind == PARAMETER){
				NV_Ith_S(sr[c.index], i) += a;
			}else if(c.kind == STATE || c.kind == DERIVATIVE){
				N_Vector *v = c.kind == STATE ? sy : syp;
				for(int k = 0; k < ns; ++k){
					NV_Ith_S(sr[k], i) += a * NV_Ith_S(v[k], c.index);
				}
			}
		}
		for(int k = 0; k < ns; ++k){
			if(!isfinite(NV_Ith_S(sr[k], i))) return 1;
		}
	}
	return 0;
}

int ida_sens_start(IntegratorSystem *sys, void *mem, N_Vector y0){
	struct IdaSensitivity *s = integrator_ida_enginedata(sys)->sens;
	const IntegratorSensitivityRequest *q = s->request;
	int ns = s->result->n_inputs;
	s->y = N_VCloneVectorArray(ns, y0);
	s->yp = N_VCloneVectorArray(ns, y0);
	if(!s->y || !s->yp) return 1;
	for(int k = 0; k < ns; ++k){
		N_VConst(0, s->y[k]);
		N_VConst(0, s->yp[k]);
	}
	/* Rebuild in the final IDA order. IDACalcIC keeps differential y
	   fixed and computes the other entries from the tangent equations. */
	for(int i = 0; i < sys->n_y; ++i){
		struct Column *c = &s->columns[var_mindex(sys->y[i])];
		if(sys->ydot[i]){
			if(s->initial){
				if(c->kind != INITIAL_UNKNOWN){
					ERROR_REPORTER_HERE(ASC_USER_ERROR,"Differential state missing from INITIAL sensitivity solve");
					return 1;
				}
				for(int k = 0; k < ns; ++k){
					NV_Ith_S(s->y[k], i) = s->initial[(size_t)k * s->n_initial_unknowns + c->index];
				}
			}
			s->columns[var_mindex(sys->ydot[i])] = (struct Column){DERIVATIVE, i};
		}
		*c = (struct Column){STATE, i};
	}
	/* The potentially large INITIAL solve is no longer needed once the
	   differential rows have been transferred to the IDAS vectors. */
	ASC_FREE(s->initial);
	s->initial = NULL;
	for(int k = 0; k < q->n_initial; ++k){
		int i = state_index(sys, q->initial_states[k]);
		if(i < 0 || !sys->ydot[i]) return 1;
		NV_Ith_S(s->y[q->n_parameters + k], i) = 1;
	}
	if(ida_sens_check_outputs(s)) return 1;
	/* Analytic residuals need no mutable IDAS parameter array. The scales
	   enter only the sensitivity error weights, never the returned values. */
	if(IDASensInit(mem, ns, IDA_STAGGERED, residual, s->y, s->yp)
			|| IDASetSensParams(mem, NULL, s->scale, NULL)
			|| IDASensEEtolerances(mem) || IDASetSensErrCon(mem, 1)){
		ERROR_REPORTER_HERE(ASC_USER_ERROR,"Unable to initialize IDAS forward sensitivities");
		return 1;
	}
	return 0;
}

int ida_sens_get_ic(IntegratorSystem *sys, void *mem){
	struct IdaSensitivity *s = integrator_ida_enginedata(sys)->sens;
	if(s->in_event) return 0;
	return IDAGetSensConsistentIC(mem, s->y, s->yp);
}

int ida_sens_restart(IntegratorSystem *sys, void *mem){
	struct IdaSensitivity *s = integrator_ida_enginedata(sys)->sens;
	if(s->in_event) return 0;
	return IDASensReInit(mem, IDA_STAGGERED, s->y, s->yp);
}

int ida_sens_sample(IntegratorSystem *sys, void *mem, unsigned long sample, realtype t){
	struct IdaSensitivity *s = integrator_ida_enginedata(sys)->sens;
	IntegratorSensitivityResult *r = s->result;
	/* Sample zero already contains the consistent initial sensitivities.
	 * Later rows use the same interpolation time as the reported state. */
	if(sample >= r->n_samples || !isfinite(t)) return 1;
	if(sample && IDAGetSensDky(mem, t, 0, s->y) != IDA_SUCCESS){
		ERROR_REPORTER_HERE(ASC_USER_ERROR,"Failed to interpolate forward sensitivities at t = %g", t);
		return 1;
	}
	r->times[sample] = t;
	double *value = r->values + (size_t)sample * r->n_outputs * r->n_inputs;
	for(int j = 0; j < r->n_outputs; ++j){
		int m = s->outputs[j];
		r->output_values[(size_t)sample * r->n_outputs + j] = var_value(s->variables[m]);
		struct Column c = s->columns[m];
		for(int k = 0; k < r->n_inputs; ++k){
			/* Real memory is held constant between crossings and starts
			   independent of the selected inputs. */
			double a = c.kind == MEMORY ? (s->tangent ? ida_sens_row(s, m)[k] : 0)
				: NV_Ith_S(s->y[k], c.index);
			if(!isfinite(a)){
				ERROR_REPORTER_HERE(ASC_USER_ERROR,"Non-finite forward sensitivity at t = %g", t);
				return 1;
			}
			*value++ = a;
		}
	}
	s->sampled = sample + 1;
	r->sample_events[sample] = -1;
	if(r->n_events) ida_sens_label_sample(r, sample);
	return 0;
}
