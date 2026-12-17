/* Native ASCEND PRE reduction. QRSlv does its own block partitioning. */
#define ASC_BUILDING_INTERFACE

#include "asc_a4sqp_internal.h"
#include "asc_a4sqp_diag.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <ascend/compiler/packages.h>
#include <ascend/solver/solver.h>
#include <ascend/solver/slvDOF.h>
#include <ascend/system/relman.h>
#include <ascend/system/system.h>
#include <ascend/system/var.h>
#include <ascend/utilities/error.h>

void asc_a4sqp_clear_decomp(struct A4SqpDecomp *d){
	A4SQP_FREE(d->column);
	A4SQP_FREE(d->vars);
	A4SQP_FREE(d->rels);
	*d = (struct A4SqpDecomp){0};
}

static int solve_pre(slv_system_t parent, struct rel_relation **rows, int32 n,
		real64 tol, int32 *blocks){
	const SlvFunctionsT *qr = solver_engine_named("QRSlv");
	if(!qr){
		package_load("qrslv",NULL);
		qr = solver_engine_named("QRSlv");
		if(!qr)return 1;
	}
	slv_system_t child = system_build_real_subsystem(parent,rows,n);
	if(!child)return 1;
	int failed = 1;
	slv_status_t status;
	if(slv_select_solver(child,qr->number) < 0)goto done;
	slv_parameters_t p;
	slv_get_parameters(child,&p);
	for(int i = 0; i < p.num_parms; ++i){
		if(strcmp(p.parms[i].name,"feastol") == 0){
			SLV_PARAM_REAL(&p,i) = fmax(p.parms[i].info.r.low,fmin(SLV_PARAM_REAL(&p,i),tol));
			slv_set_parameters(child,&p);
			break;
		}
	}
	if(slv_presolve(child) || slv_get_status(child,&status)
			|| status.struct_singular || status.under_defined || status.over_defined)goto done;
	if(status.ready_to_solve && (slv_solve(child) || slv_get_status(child,&status)))goto done;
	if(!status.ok || !status.converged)goto done;
	*blocks = status.block.number_of;
	/* Check the eliminated equations in the original model at the final
	 * point, even for directly solved singletons. */
	for(int32 i = 0; i < n; ++i){
		int32 ok = 0;
		real64 residual = relman_eval(rows[i],&ok,TRUE);
		if(!ok || !isfinite(residual) || fabs(residual) > tol)goto done;
	}
	failed = 0;
done:
	system_destroy(child);
	return failed;
}

/* slv_sort_rels_and_vars has placed included active equalities and free
 * incident solver variables first. slvDOF_eligible marks every free column
 * reachable from an unmatched column through the equality assignment.
 * The complement is determined entirely by the fixed inputs. */
int asc_a4sqp_decompose(struct A4SqpSystem *sys, int32 neq, int32 nfree){
	if(!neq || neq >= nfree)return 0;
	struct A4SqpDecomp *d = &sys->decomp;
	slv_system_t server = sys->server;
	struct rel_relation **rels = slv_get_solvers_rel_list(server);
	struct var_variable **vars = slv_get_solvers_var_list(server);
	int32 *eligible = NULL;
	if(slv_get_solver_interrupt() || !slvDOF_eligible(server,&eligible))return 1;
	d->nfree = nfree;
	d->column = A4SQP_NEW_ARRAY_CLEAR(int32,nfree);
	d->vars = A4SQP_NEW_ARRAY(struct var_variable *,(size_t)nfree+1);
	struct rel_relation **pre = A4SQP_NEW_ARRAY(struct rel_relation *,neq);
	d->rels = A4SQP_NEW_ARRAY(struct rel_relation *,(size_t)slv_get_num_solvers_rels(server)+1);
	real64 *saved = A4SQP_NEW_ARRAY(real64,nfree);
	int result = 1;
	if(!d->column || !d->vars || !pre || !d->rels || !saved)goto discard;
	for(int32 *p = eligible; *p != -1; ++p){
		if(*p < 0 || *p >= nfree)goto discard;
		d->column[*p] = 1;
	}
	int32 nopt = 0;
	for(int32 k = 0; k < nfree; ++k){
		if(d->column[k]){
			d->vars[nopt] = vars[k];
			d->column[k] = nopt++;
		}else{
			d->column[k] = -1;
			saved[k] = var_value(vars[k]);
		}
	}
	d->vars[nopt] = NULL;
	result = 0;
	d->npre = nfree - nopt;
	if(!d->npre)goto discard;

	int32 nr = 0, np = 0;
	for(int32 i = 0; rels[i]; ++i){
		struct rel_relation *r = rels[i];
		if(!rel_active(r) || !rel_included(r))continue;
		/* Always retain inequalities, including constant feasibility checks. */
		int keep = i >= neq;
		const struct var_variable **inc = rel_incidence_list(r);
		for(int32 j = 0; !keep && j < rel_n_incidences(r); ++j){
			int32 k = var_sindex(inc[j]);
			if(k >= 0 && k < nfree && vars[k] == inc[j] && d->column[k] >= 0)keep = 1;
		}
		if(keep)d->rels[nr++] = r;
		else pre[np++] = r;
	}
	d->rels[nr] = NULL;
	/* No reduction for structurally deficient systems. */
	if(np != d->npre)goto discard;
	for(int32 k = 0; k < nfree; ++k){
		if(d->column[k] < 0 && var_lower_bound(vars[k]) > var_upper_bound(vars[k]))goto discard;
	}

	int32 blocks = 0;
	int failed = solve_pre(server,pre,np,SLV_PARAM_REAL(&sys->params,A4SQP_PARAM_FEAS_TOL),&blocks);
	for(int32 k = 0; k < nfree; ++k){
		if(d->column[k] >= 0)continue;
		real64 x = var_value(vars[k]);
		if(!isfinite(x) || !(var_lower_bound(vars[k]) <= x && x <= var_upper_bound(vars[k])))failed = 1;
	}
	if(failed || slv_get_solver_interrupt()){
		for(int32 k = 0; k < nfree; ++k){
			if(d->column[k] < 0)var_set_value(vars[k],saved[k]);
		}
		if(slv_get_solver_interrupt())result = 1;
		else ERROR_REPORTER_HERE(ASC_USER_WARNING,
			"A4SQP could not verify the QRSlv PRE solution. Restoring the full problem.");
		goto discard;
	}
	char message[160];
	snprintf(message,sizeof(message),"decomp pre=%d pre_blocks=%d opt_vars=%d opt_rels=%d",
		np,blocks,nopt,nr);
	a4sqp_report_progress(&sys->params,message);
	goto done;
discard:
	asc_a4sqp_clear_decomp(d);
done:
	ASC_FREE(eligible);
	A4SQP_FREE(pre);
	A4SQP_FREE(saved);
	return result;
}
