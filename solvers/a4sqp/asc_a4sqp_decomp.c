/* Native ASCEND PRE and POST reduction. QRSlv does its own block partitioning. */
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
	A4SQP_FREE(d->post_var);
	A4SQP_FREE(d->post_rels);
	A4SQP_FREE(d->vars);
	A4SQP_FREE(d->rels);
	*d = (struct A4SqpDecomp){0};
}

/* Work only on the child's copies. Inactive variables are input values to
 * the subsystem, even if their atoms are free in the parent optimisation. */
static slv_system_t equation_system(slv_system_t parent, struct rel_relation **rows,
		int32 n, const struct A4SqpDecomp *d){
	slv_system_t child = system_build_real_subsystem(parent,rows,n);
	if(!child || !d)return child;
	struct rel_relation **copy = slv_get_solvers_rel_list(child);
	for(int32 i = 0; i < n; ++i){
		const struct var_variable **src = rel_incidence_list(rows[i]);
		struct var_variable **dst = rel_incidence_list_to_modify(copy[i]);
		for(int32 j = 0; j < rel_n_incidences(rows[i]); ++j){
			if(!var_flagbit(src[j],VAR_SVAR))continue; /* borrowed real input */
			int32 k = var_sindex(src[j]);
			var_set_active(dst[j],k >= 0 && k < d->nfree && d->post_var[k]);
		}
	}
	return child;
}

static int solve_equations(slv_system_t parent, struct rel_relation **rows, int32 n,
		real64 tol, int32 *blocks, const struct A4SqpDecomp *post){
	const SlvFunctionsT *qr = solver_engine_named("QRSlv");
	if(!qr){
		package_load("qrslv",NULL);
		qr = solver_engine_named("QRSlv");
		if(!qr)return 1;
	}
	slv_system_t child = equation_system(parent,rows,n,post);
	if(!child)return 1;
	int failed = 1;
	slv_status_t status;
	if(slv_select_solver(child,qr->number) < 0)goto done;
	slv_parameters_t p;
	slv_get_parameters(child,&p);
	for(int i = 0; i < p.num_parms; ++i){
		if(strcmp(p.parms[i].name,"feastol") == 0){
			SLV_PARAM_REAL(&p,i) = fmax(p.parms[i].info.r.low,fmin(SLV_PARAM_REAL(&p,i),tol));
		}else if(post && strcmp(p.parms[i].name,"ignorebounds") == 0){
			/* Obtain the actual POST values before checking limits. QRSlv's
			 * direct solve and Newton steps use separate copies of this flag. */
			SLV_PARAM_BOOL(&p,i) = TRUE;
			p.ignore_bounds = TRUE;
		}
	}
	slv_set_parameters(child,&p);
	if(slv_presolve(child) || slv_get_status(child,&status)
			|| status.struct_singular || status.under_defined || status.over_defined)goto done;
	int err = status.ready_to_solve && slv_solve(child);
	if(slv_get_status(child,&status))goto done;
	if(err || !status.ok || !status.converged){
		const mtx_block_t *partition = slv_get_solvers_blocks(child);
		int32 b = status.block.current_block;
		if(post && !slv_get_solver_interrupt() && b >= 0 && b < partition->nblocks){
			const mtx_range_t range = partition->block[b].row;
			struct rel_relation *r = slv_get_solvers_rel_list(child)[range.low];
			char *name = rel_make_name(child,r);
			ERROR_REPORTER_NOLINE(ASC_USER_ERROR,"QRSlv could not solve POST block %d containing equation '%s'.",
				b+1,name ? name : "?");
			ASC_FREE(name);
		}
		goto done;
	}
	*blocks = status.block.number_of;
	/* Check the eliminated equations in the original model at the final
	 * point, even for directly solved singletons. */
	for(int32 i = 0; i < n; ++i){
		int32 ok = 0;
		real64 residual = relman_eval(rows[i],&ok,TRUE);
		if(!ok || !isfinite(residual) || fabs(residual) > tol){
			if(post){
				char *name = rel_make_name(parent,rows[i]);
				ERROR_REPORTER_NOLINE(ASC_USER_ERROR,"A4SQP could not verify POST equation '%s' (residual %.12g, tolerance %.3g).",
					name ? name : "?",residual,tol);
				ASC_FREE(name);
			}
			goto done;
		}
	}
	failed = 0;
done:
	system_destroy(child);
	return failed;
}

/* Protect every free input of an objective or retained inequality. */
static void protect_inputs(struct rel_relation *r, struct var_variable **vars,
		int32 nfree, unsigned char *candidates){
	const struct var_variable **inc = rel_incidence_list(r);
	for(int32 j = 0; j < rel_n_incidences(r); ++j){
		int32 k = var_sindex(inc[j]);
		if(k >= 0 && k < nfree && vars[k] == inc[j])candidates[k] = 0;
	}
}

static void post_candidates(struct A4SqpSystem *sys, int32 neq, int32 nr, int check){
	struct A4SqpDecomp *d = &sys->decomp;
	struct var_variable **vars = slv_get_solvers_var_list(sys->server);
	/* A prior square QRSlv partition puts assigned columns first. When
	 * inputs are released for optimisation the stable sort leaves them
	 * after that prefix. Keep those design choices in OPT. */
	const dof_t *basis = slv_get_dofdata(sys->server);
	int32 limit = d->nfree;
	if(basis->reorder.partition && basis->structural_rank == neq + d->npre
			&& basis->n_cols == basis->structural_rank && basis->n_rows == basis->structural_rank){
		limit = basis->structural_rank;
	}
	for(int32 k = 0; k < limit; ++k){
		d->post_var[k] = d->column[k] >= 0 && (check ||
			(a4sqp_core_is_lower_inf(var_lower_bound(vars[k])) && a4sqp_core_is_upper_inf(var_upper_bound(vars[k]))));
	}
	/* All active inequalities follow the equalities in the private list. */
	for(int32 i = neq; i <= nr; ++i){
		struct rel_relation *r = i == nr ? slv_get_obj_relation(sys->server) : d->rels[i];
		if(!r)continue;
		if(check && i < nr && rel_less(r) != rel_greater(r))continue;
		protect_inputs(r,vars,d->nfree,d->post_var);
	}
}

static int uses_post_var(const struct A4SqpDecomp *d, struct rel_relation *r){
	const struct var_variable **inc = rel_incidence_list(r);
	for(int32 j = 0; j < rel_n_incidences(r); ++j){
		int32 k = var_sindex(inc[j]);
		if(var_flagbit(inc[j],VAR_SVAR) && k >= 0 && k < d->nfree && d->post_var[k])return 1;
	}
	return 0;
}

/* Hold protected inputs constant in a private equation system. Keep the
 * underdetermined part in SQP, then keep every equation needed by an
 * excess row. Only the remaining square part can be solved independently.
 * QRSlv performs the actual block triangularisation at the returned point. */
static int select_post(slv_system_t server, struct A4SqpDecomp *d,
		struct rel_relation **rows, int32 neq){
	if(!memchr(d->post_var,1,d->nfree))return 0;

	slv_system_t child = equation_system(server,rows,neq,d);
	if(!child)return 1;
	struct var_variable **vars = slv_get_solvers_var_list(child);
	struct rel_relation **rels = slv_get_solvers_rel_list(child);
	int32 *free_cols = NULL, *over_cols = NULL, *over_rows = NULL, *fixed = NULL;
	int32 status, dof;
	int result = 1;
	if(!slvDOF_eligible(child,&free_cols))goto done;
	for(int32 *p = free_cols; *p != -1; ++p)var_set_active(vars[*p],FALSE);
	if(!slvDOF_status(child,&status,&dof))goto done;
	if(status == 3 || status == 4){ /* rank deficient or overdetermined */
		if(slvDOF_structsing(child,mtx_FIRST,&over_cols,&over_rows,&fixed))goto done;
		for(int32 *p = over_cols; *p != -1; ++p)var_set_active(vars[*p],FALSE);
		for(int32 *p = over_rows; *p != -1; ++p)rel_set_active(rels[*p],FALSE);
	}

	/* Map back by incidence position. Child indices belong to the child. */
	memset(d->post_var,0,d->nfree);
	int32 n = 0, ne = 0;
	for(int32 i = 0; i < neq; ++i){
		if(!rel_active(rels[i]))continue;
		++ne;
		const struct var_variable **inc = rel_incidence_list(rels[i]);
		const struct var_variable **parent = rel_incidence_list(rows[i]);
		for(int32 j = 0; j < rel_n_incidences(rels[i]); ++j){
			if(!var_flagbit(inc[j],VAR_SVAR) || !var_active(inc[j]))continue;
			int32 k = var_sindex(parent[j]);
			if(k < 0 || k >= d->nfree)goto done;
			if(!d->post_var[k])++n;
			d->post_var[k] = 1;
		}
	}
	result = 0;
	if(n != ne)goto full;
	for(int32 i = 0; i < neq; ++i){
		if(!!rel_active(rels[i]) != uses_post_var(d,rows[i]))goto full;
	}
	d->npost = n;
	goto done;
full:
	/* No verified square remainder. Keep all these equations in OPT. */
	memset(d->post_var,0,d->nfree);
done:
	ASC_FREE(free_cols);
	ASC_FREE(over_cols);
	ASC_FREE(over_rows);
	ASC_FREE(fixed);
	system_destroy(child);
	return result;
}

/* Initially split all non-PRE rows. On a retry only the previous POST
 * rows are eligible, so no prior OPT row can leave the optimisation.
 * The optional retry mask has one entry per original free variable. */
static int partition_post(struct A4SqpSystem *sys, int32 neq, int32 nr, unsigned char *retry, int32 nfree){
	struct A4SqpDecomp *d = &sys->decomp;
	struct var_variable **vars = slv_get_solvers_var_list(sys->server);
	struct rel_relation **rows = retry ? d->post_rels : d->rels;
	unsigned char *candidates = retry ? retry : d->post_var;
	struct A4SqpDecomp next = {.nfree=nfree, .post_var=candidates};
	if(select_post(sys->server,&next,rows,neq) || slv_get_solver_interrupt())return 1;
	if(retry && next.npost >= neq)return 1;

	/* Append to the previous OPT lists. Their original prefixes distinguish
	 * limits that were in POST and still need a final native check. */
	int32 nv = retry ? sys->view.n_var : 0;
	int32 opt = retry ? sys->view.n_rel : 0, post = 0;
	for(int32 k = 0; k < nfree; ++k){
		if(retry ? !d->post_var[k] : d->column[k] < 0)continue;
		d->column[k] = candidates[k] ? -1 : nv;
		if(!candidates[k])d->vars[nv++] = vars[k];
	}
	d->vars[nv] = NULL;
	/* Compact the source list in place. Equalities precede inequalities
	 * in the remaining POST list on every pass. */
	for(int32 i = 0; i < nr; ++i){
		struct rel_relation *r = rows[i];
		if(uses_post_var(&next,r))d->post_rels[post++] = r;
		else d->rels[opt++] = r;
	}
	d->rels[opt] = NULL;
	if(retry){
		memcpy(d->post_var,retry,nfree);
	}else{
		d->initial_vars = nv;
		d->initial_rels = opt;
	}
	d->npost = next.npost;
	d->npost_ineq = post - next.npost;
	d->post_blocks = 0;
	return 0;
}

/* Check all limits at the same point. Collect every finite violation for
 * a single retry. An undefined value cannot identify a limit to enforce. */
static int check_post_limits(struct A4SqpSystem *sys, real64 tol, unsigned char *candidates, int32 nfree){
	const struct A4SqpDecomp *d = &sys->decomp;
	struct var_variable **vars = slv_get_solvers_var_list(sys->server);
	char message[256];
	int violations = 0;
	for(int32 k = 0; k < nfree; ++k){
		if(!d->post_var[k])continue;
		real64 x = var_value(vars[k]), lo = var_lower_bound(vars[k]), hi = var_upper_bound(vars[k]);
		if(isfinite(x) && lo <= x && x <= hi)continue;
		char *name = var_make_name(sys->server,vars[k]);
		if(!isfinite(x) || !(lo <= hi))sys->status.calc_ok = FALSE;
		if(candidates && isfinite(x) && lo <= hi){
			candidates[k] = 0;
			snprintf(message,sizeof(message),"EXPAND: POST variable '%s' has value %.17g outside [%.17g, %.17g].",
				name ? name : "?",x,lo,hi);
			a4sqp_report_progress(&sys->params,message);
		}else{
			ERROR_REPORTER_NOLINE(ASC_USER_ERROR,"A4SQP POST variable '%s' has value %.17g outside [%.17g, %.17g].",
				name ? name : "?",x,lo,hi);
		}
		ASC_FREE(name);
		++violations;
		if(slv_get_solver_interrupt())return violations;
	}
	for(int32 i = d->npost; i < d->npost + d->npost_ineq; ++i){
		struct rel_relation *r = d->post_rels[i];
		int32 ok = 0;
		real64 residual = relman_eval(r,&ok,TRUE);
		real64 violation = rel_less(r) ? residual : -residual;
		if(ok && isfinite(residual) && violation <= tol)continue;
		char *name = rel_make_name(sys->server,r);
		++violations;
		if(!ok || !isfinite(residual)){
			ERROR_REPORTER_NOLINE(ASC_USER_ERROR,"A4SQP could not evaluate POST inequality '%s'.",name ? name : "?");
			sys->status.calc_ok = FALSE;
		}else if(candidates){
			protect_inputs(r,vars,nfree,candidates);
			snprintf(message,sizeof(message),"EXPAND: POST inequality '%s' is violated by %.12g (tolerance %.3g).",
				name ? name : "?",violation,tol);
			a4sqp_report_progress(&sys->params,message);
		}else{
			ERROR_REPORTER_NOLINE(ASC_USER_ERROR,"A4SQP POST inequality '%s' is violated by %.12g (tolerance %.3g).",
				name ? name : "?",violation,tol);
		}
		ASC_FREE(name);
		if(slv_get_solver_interrupt())return violations;
	}
	return violations;
}

static void bound_start(struct var_variable *v){
	real64 x = var_value(v), lo = var_lower_bound(v), hi = var_upper_bound(v);
	if(lo <= hi && (x < lo || x > hi))var_set_value(v,x < lo ? lo : hi);
}

/* The core applies numerical infinity thresholds and scaled tolerances.
 * Recheck promoted limits in model units using the returned OPT values.
 * No property calls or derivative evaluations are needed here. */
static int verify_promoted_limits(struct A4SqpSystem *sys, real64 tol){
	const struct A4SqpView *v = &sys->view;
	int failed = 0;
	for(int32 i = sys->decomp.initial_vars; i < v->n_var; ++i){
		real64 x = v->var_value[i], lo = v->var_lower[i], hi = v->var_upper[i];
		if(isfinite(x) && lo <= x && x <= hi)continue;
		char *name = var_make_name(sys->server,v->vars[i]);
		const char *hint = "";
		if(x < lo && lo <= SLV_PARAM_REAL(&sys->params,A4SQP_PARAM_NLP_LOWER_BOUND_INF)){
			hint = " Check nlp_lower_bound_inf.";
		}else if(x > hi && hi >= SLV_PARAM_REAL(&sys->params,A4SQP_PARAM_NLP_UPPER_BOUND_INF)){
			hint = " Check nlp_upper_bound_inf.";
		}
		ERROR_REPORTER_NOLINE(ASC_USER_ERROR,
			"A4SQP EXPAND variable '%s' is still outside [%.17g, %.17g] at %.17g.%s",
			name ? name : "?",lo,hi,x,hint);
		ASC_FREE(name);
		if(!isfinite(x))sys->status.calc_ok = FALSE;
		failed = 1;
	}
	for(int32 i = sys->decomp.initial_rels; i < v->n_rel; ++i){
		if(v->rel_kind[i] != A4SQP_REL_KIND_INEQUALITY)continue;
		struct rel_relation *r = v->rels[i];
		real64 violation = rel_less(r) ? v->rel_residual[i] : -v->rel_residual[i];
		if(violation <= tol)continue;
		char *name = rel_make_name(sys->server,r);
		ERROR_REPORTER_NOLINE(ASC_USER_ERROR,
			"A4SQP EXPAND inequality '%s' is still violated by %.12g (tolerance %.3g in model units).",
			name ? name : "?",violation,tol);
		ASC_FREE(name);
		failed = 1;
	}
	return failed;
}

struct A4SqpPostValue {
	struct var_variable *var;
	real64 value;
};

enum A4SqpPostResult asc_a4sqp_postsolve(struct A4SqpSystem *sys){
	struct A4SqpDecomp *d = &sys->decomp;
	struct var_variable **vars = slv_get_solvers_var_list(sys->server);
	int expand = strcmp(SLV_PARAM_CHAR(&sys->params,A4SQP_PARAM_DECOMP),"EXPAND") == 0;
	real64 tol = SLV_PARAM_REAL(&sys->params,A4SQP_PARAM_FEAS_TOL);
	if(slv_get_solver_interrupt())return A4SQP_POST_FAILED;
	if(d->expansions && verify_promoted_limits(sys,tol))return A4SQP_POST_FAILED;
	const int32 npost = d->npost, nfree = d->nfree;
	if(!npost)return A4SQP_POST_OK;
	const int32 nr = npost + d->npost_ineq;
	struct A4SqpPostValue *saved = A4SQP_NEW_ARRAY(struct A4SqpPostValue,npost);
	real64 *residuals = A4SQP_NEW_ARRAY(real64,nr);
	unsigned char *candidates = expand ? A4SQP_NEW_ARRAY(unsigned char,nfree) : NULL;
	enum A4SqpPostResult result = A4SQP_POST_FAILED;
	if(!saved || !residuals || (expand && !candidates)){
		ERROR_REPORTER_NOLINE(ASC_PROG_ERR,"A4SQP could not save the POST values.");
		goto done;
	}
	if(expand)memcpy(candidates,d->post_var,nfree);
	/* Pair each saved value with its variable before changing any starts.
	 * Rollback then needs neither the current POST mask nor a packed offset. */
	int32 n = 0;
	for(int32 k = 0; k < nfree; ++k){
		if(!d->post_var[k])continue;
		if(n == npost)goto inconsistent;
		saved[n++] = (struct A4SqpPostValue){vars[k],var_value(vars[k])};
	}
	if(n != npost)goto inconsistent;
	for(int32 i = 0; i < nr; ++i)residuals[i] = rel_residual(d->post_rels[i]);
	/* QRSlv checks the starting point even with ignorebounds enabled. */
	for(int32 i = 0; i < npost; ++i)bound_start(saved[i].var);
	int failed = solve_equations(sys->server,d->post_rels,npost,tol,&d->post_blocks,d);
	int violations = 0;
	if(failed)sys->status.calc_ok = FALSE;
	else if(!slv_get_solver_interrupt())violations = check_post_limits(sys,tol,candidates,nfree);
	if(violations && expand && sys->status.calc_ok && !slv_get_solver_interrupt()){
		/* Use QRSlv's calculated values as the next starting point. Project
		 * violated bounds only after evaluating every inequality. */
		for(int32 i = 0; i < npost; ++i)bound_start(saved[i].var);
		if(!partition_post(sys,npost,nr,candidates,nfree)){
			char message[192];
			++d->expansions;
			snprintf(message,sizeof(message),
				"decomp EXPAND retry=%d violations=%d added_vars=%d opt_vars=%d opt_rels=%d post=%d post_ineq=%d",
				d->expansions,violations,npost-d->npost,nfree-d->npre-d->npost,
				sys->view.n_rel+nr-d->npost-d->npost_ineq,d->npost,d->npost_ineq);
			a4sqp_report_progress(&sys->params,message);
			result = A4SQP_POST_EXPANDED;
			goto done;
		}
		if(!slv_get_solver_interrupt()){
			ERROR_REPORTER_NOLINE(ASC_USER_ERROR,"A4SQP could not expand OPT to enforce the violated POST limits.");
		}
	}
	if(failed || violations || slv_get_solver_interrupt()){
		for(int32 i = 0; i < npost; ++i)var_set_value(saved[i].var,saved[i].value);
		for(int32 i = 0; i < nr; ++i)rel_set_residual(d->post_rels[i],residuals[i]);
		if(!slv_get_solver_interrupt()){
			ERROR_REPORTER_NOLINE(ASC_USER_ERROR,
				"A4SQP %s failed the POST check and restored the deferred outputs. %s",
				SLV_PARAM_CHAR(&sys->params,A4SQP_PARAM_DECOMP),
				!sys->status.calc_ok ? "Use OPTION decomp 'PRE' or 'OFF' to keep these equations in the optimisation."
					: expand ? "Use OPTION decomp 'QUICK', 'PRE' or 'OFF'."
					: "Use OPTION decomp 'EXPAND' to retry with violated limits or 'QUICK' to enforce them up front.");
		}
	}else{
		char message[96];
		snprintf(message,sizeof(message),"decomp post=%d post_blocks=%d post_ineq=%d",d->npost,d->post_blocks,d->npost_ineq);
		a4sqp_report_progress(&sys->params,message);
		result = A4SQP_POST_OK;
	}
	goto done;
inconsistent:
	ERROR_REPORTER_NOLINE(ASC_PROG_ERR,"A4SQP POST variable count does not match the partition.");
done:
	A4SQP_FREE(candidates);
	A4SQP_FREE(residuals);
	A4SQP_FREE(saved);
	return result;
}

/* slv_sort_rels_and_vars has placed included active equalities and free
 * incident solver variables first. slvDOF_eligible marks every free column
 * reachable from an unmatched column through the equality assignment.
 * The complement is determined entirely by the fixed inputs. */
int asc_a4sqp_decompose(struct A4SqpSystem *sys, int32 neq, int32 nfree){
	const char *mode = SLV_PARAM_CHAR(&sys->params,A4SQP_PARAM_DECOMP);
	if(mode && strcmp(mode,"OFF") == 0)return 0;
	int check = mode && (strcmp(mode,"CHECK") == 0 || strcmp(mode,"EXPAND") == 0);
	int post = check || (mode && strcmp(mode,"QUICK") == 0);
	if(!post && (!mode || strcmp(mode,"PRE") != 0)){
		ERROR_REPORTER_HERE(ASC_USER_ERROR,"Invalid A4SQP decomp value '%s'. Choose OFF, PRE, QUICK, CHECK or EXPAND.",
			mode ? mode : "");
		return 1;
	}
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
	if(!d->npre && !post)goto discard;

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
	if(np != d->npre || nr < neq - np)goto discard;
	for(int32 k = 0; k < nfree; ++k){
		if(d->column[k] < 0 && var_lower_bound(vars[k]) > var_upper_bound(vars[k]))goto discard;
	}

	int32 blocks = 0;
	int failed = np && solve_equations(server,pre,np,SLV_PARAM_REAL(&sys->params,A4SQP_PARAM_FEAS_TOL),&blocks,NULL);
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
	if(post && neq > np){
		result = 1;
		d->post_var = A4SQP_NEW_ARRAY_CLEAR(unsigned char,nfree);
		d->post_rels = A4SQP_NEW_ARRAY(struct rel_relation *,nr);
		if(!d->post_var || !d->post_rels)goto discard;
		post_candidates(sys,neq-np,nr,check);
		if(partition_post(sys,neq-np,nr,NULL,nfree))goto discard;
		result = 0;
	}
	if(!np && !d->npost)goto discard;
	char message[160];
	snprintf(message,sizeof(message),"decomp pre=%d pre_blocks=%d opt_vars=%d opt_rels=%d post=%d post_ineq=%d",
		np,blocks,nopt-d->npost,nr-d->npost-d->npost_ineq,d->npost,d->npost_ineq);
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
