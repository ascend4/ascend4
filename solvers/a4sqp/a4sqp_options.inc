/* Ordered list shared by the C API and ASCEND parameter indices.
 * Append entries to preserve saved parameter positions. A4SQP_METADATA
 * marks adapter-only or retired settings without C problem storage.
 * Columns: identifier, type, keyword/field, label, page, help, default,
 * bounds or choices (where applicable), pass to the C problem.
 */
A4SQP_OPTION(SCALEOPT,STR,scaleopt,"Scaling option",1,
		"Scaling option for the A4SQP problem view.",
		"ROW_2NORM",((const char *const[]){"AUTO","NONE","ROW_2NORM","ROW_2NORM_T2","ROW_2NORM_T5","ROW_2NORM_T10","ROW_2NORM_T100","ROW_2NORM_F1E-2","ROW_2NORM_F1E-4","RELNOM",NULL}),A4SQP_TRUE)
A4SQP_OPTION(HESS_MODE,STR,hessian,"Hessian model",1,
		"AUTO uses the exact Lagrangian Hessian when available and BFGS otherwise. BFGS uses objective gradients. BFGS_LAGRANGIAN also uses constraint gradients and signed QP multipliers. ASCEND starts with EXACT_OBJ for a one-variable least-squares target with affine residuals and complementary variables.",
		"BFGS",((const char *const[]){"AUTO","BFGS","EXACT_OBJ","EXACT_LAGRANGIAN","BFGS_LAGRANGIAN",NULL}),A4SQP_TRUE)
A4SQP_OPTION(EXACT_LAGRANGIAN_MULTIPLIERS,STR,exact_lagrangian_multipliers,"Exact Hessian multipliers",3,
		"Multiplier source for exact Lagrangian Hessian callbacks: ROW_DUAL_SIGNED, ROW_DUAL, or RECOVERED.",
		"ROW_DUAL_SIGNED",((const char *const[]){"ROW_DUAL_SIGNED","ROW_DUAL","RECOVERED",NULL}),A4SQP_TRUE)
A4SQP_METADATA(TRY_LSQ,STR,try_lsq,"Try least squares",1,
		"LM tries unbounded fits. AUTO also tries LM with variable bounds and enables recovery on eligible fits. GAUSS permits bounds. Projected Newton and continuation require an unbounded fit and a jointly affine block. Continuation requires LAPACK.",
		"LM",lsq_modes,A4SQP_FALSE)
A4SQP_METADATA(LSQ_MAX_ITER,INT,lsq_max_iter,"LSQ maximum iterations",1,
		"Maximum iterations for the least-squares pre-solve; zero reuses max_iter.",
		0,0,1000000,A4SQP_FALSE)
A4SQP_METADATA(LSQ_SCALED_STATIONARITY,BOOL,lsq_scaled_stationarity,"LSQ scaled stationarity",1,
		"Use diagonal J'J scaling to detect candidate fits. The final check uses the original objective gradient in SQP coordinates.",
		0,A4SQP_FALSE)
A4SQP_METADATA(LSQ_LINEAR_SOLVER,STR,lsq_linear_solver,"LSQ linear solver",1,
		"Linear solver for least-squares trial steps: DENSE_QR or NORMAL.",
		"DENSE_QR",((const char *const[]){"DENSE_QR","NORMAL",NULL}),A4SQP_FALSE)
A4SQP_OPTION(LSQ_VARIABLE_PROJECTION,STR,lsq_variable_projection,"LSQ variable projection",1,
		"Eliminate structurally linear variables from recognised unconstrained least-squares objectives: OFF, AUTO, or ON.",
		"OFF",((const char *const[]){"OFF","AUTO","ON",NULL}),A4SQP_FALSE)
A4SQP_OPTION(LSQ_DAMPING_UPDATE,STR,lsq_damping_update,"LSQ damping update",1,
		"Levenberg-Marquardt damping update rule for the least-squares path: NIELSEN, MINPACK, BOLD, or TRUST.",
		"NIELSEN",((const char *const[]){"NIELSEN","MINPACK","BOLD","TRUST",NULL}),A4SQP_FALSE)
A4SQP_OPTION(LSQ_LAMBDA_INIT,NUM,lsq_lambda_init,"LSQ initial damping",1,
		"Initial Levenberg-Marquardt damping for the least-squares path; zero uses the built-in default.",
		0.0,0.0,1e12,A4SQP_FALSE)
A4SQP_OPTION(HESS_REG,NUM,hess_reg,"Hessian regularization",2,
		"Minimum diagonal margin enforced when regularizing the step Hessian to a convex QP model.",
		1e-8,0.0,1e12,A4SQP_TRUE)
A4SQP_OPTION(HESS_FALLBACK_RATIO,NUM,hess_fallback_ratio,"Exact Hessian fallback ratio",2,
		"Use BFGS when PSD regularization divided by the exact Hessian infinity norm exceeds this ratio. Zero also disables BFGS retries.",
		1.0,0.0,1e12,A4SQP_TRUE)
A4SQP_OPTION(BOUND_PUSH,NUM,bound_push,"Bound push",2,
		"Distance used when projecting an out-of-bounds initial value just inside finite variable bounds.",
		1e-8,0.0,1e3,A4SQP_TRUE)
A4SQP_OPTION(VERBOSITY,INT,verbosity,"Verbosity",2,
		"A4SQP diagnostic verbosity level.",
		0,0,5,A4SQP_TRUE)
A4SQP_OPTION(MAX_ITER,INT,max_iter,"Maximum iterations",1,
		"Maximum major SQP iterations per attempt. After an iteration limit, an exact-objective AUTO solve with supplied variable and row scales can try up to 16 more iterations within this per-attempt limit.",
		200,1,1000000,A4SQP_TRUE)
A4SQP_OPTION(MAX_BACKTRACK,INT,max_backtrack,"Maximum backtracking steps",2,
		"Maximum number of merit line-search backtracking steps per SQP iteration.",
		20,1,100,A4SQP_TRUE)
A4SQP_OPTION(FEAS_TOL,NUM,feas_tol,"Feasibility tolerance",1,
		"Convergence tolerance for maximum scaled relation violation.",
		1e-7,1e-14,1e3,A4SQP_TRUE)
A4SQP_OPTION(STEP_TOL,NUM,step_tol,"Step tolerance",1,
		"Convergence tolerance for physical accepted step norm.",
		1e-7,1e-14,1e3,A4SQP_TRUE)
A4SQP_OPTION(ACCEPTABLE_TOL,NUM,acceptable_tol,"Acceptable tolerance",1,
		"Relaxed feasibility/stationarity tolerance for acceptable solves.",
		1e-5,1e-14,1e3,A4SQP_TRUE)
A4SQP_OPTION(ACCEPTABLE_ITER,INT,acceptable_iter,"Acceptable iterations",1,
		"Number of consecutive acceptable iterations required before accepting a relaxed solve.",
		0,0,10000,A4SQP_TRUE)
A4SQP_OPTION(KKT_CONVERGENCE,BOOL,kkt_convergence,"KKT convergence",2,
		"Check the KKT residual for objective stationarity. Disable to allow convergence on a small constrained step.",
		1,A4SQP_TRUE)
A4SQP_OPTION(MERIT_TOL,NUM,merit_tol,"Merit tolerance",2,
		"Minimum merit decrease regarded as meaningful by the line search.",
		1e-14,0.0,1e3,A4SQP_TRUE)
A4SQP_OPTION(ARMIJO_COEFF,NUM,armijo_coeff,"Armijo coefficient",2,
		"Fraction of predicted merit reduction required by the line search.",
		1e-4,1e-12,0.5,A4SQP_TRUE)
A4SQP_OPTION(ELASTIC_PENALTY,NUM,elastic_penalty,"Elastic penalty",1,
		"Linear penalty used for lower and upper elastic QP slacks and the merit function.",
		A4SQP_QP_DEFAULT_ELASTIC_PENALTY,1e-12,1e12,A4SQP_TRUE)
A4SQP_OPTION(ELASTIC_PENALTY_GROWTH,NUM,elastic_penalty_growth,"Elastic penalty growth",2,
		"Multiplier applied when the core detects saturated elastic-QP duals while infeasibility remains.",
		10.0,1.0,1e6,A4SQP_TRUE)
A4SQP_OPTION(ELASTIC_PENALTY_MAX,NUM,elastic_penalty_max,"Maximum elastic penalty",2,
		"Upper bound for automatic elastic/merit penalty increases.",
		1e8,1e-12,1e16,A4SQP_TRUE)
A4SQP_OPTION(FILTER_ACCEPT,BOOL,filter_accept,"Filter-lite acceptance",2,
		"Permit feasibility-improving constrained steps that reduce merit but fail the predicted-reduction ratio.",
		0,A4SQP_TRUE)
A4SQP_OPTION(FILTER_MARGIN,NUM,filter_margin,"Filter-lite margin",2,
		"Required fractional constraint-violation reduction for filter-lite acceptance.",
		1e-4,0.0,0.999999,A4SQP_TRUE)
A4SQP_OPTION(SECOND_ORDER_CORRECTION,BOOL,second_order_correction,"Second-order correction",3,
		"Try the linearised constraints without elastic variables first and correct infeasible SQP trials before backtracking. ASCEND enables this for direct products of two nonnegative variables constrained to zero.",
		0,A4SQP_TRUE)
A4SQP_OPTION(SOC_MAX_ITER,INT,soc_max_iter,"SOC maximum corrections",3,
		"Maximum feasibility-correction sweeps applied to a regular SQP trial step when second_order_correction is enabled. ASCEND starts with eight sweeps for direct complementarity products.",
		2,0,20,A4SQP_TRUE)
A4SQP_OPTION(TRUST_RADIUS_INIT,NUM,trust_radius_init,"Initial trust radius",2,
		"Initial scaled infinity-norm trust-region radius for the primal SQP step.",
		1.0,1e-12,1e12,A4SQP_TRUE)
A4SQP_OPTION(TRUST_RADIUS_MIN,NUM,trust_radius_min,"Minimum trust radius",2,
		"Minimum scaled trust-region radius before A4SQP gives up shrinking the QP step.",
		1e-6,1e-12,1e12,A4SQP_TRUE)
A4SQP_OPTION(TRUST_RADIUS_MAX,NUM,trust_radius_max,"Maximum trust radius",2,
		"Maximum scaled trust-region radius for the primal SQP step.",
		100.0,1e-12,1e12,A4SQP_TRUE)
A4SQP_OPTION(TRUST_SHRINK,NUM,trust_shrink,"Trust shrink factor",2,
		"Factor applied to the trust radius after QP or agreement failure.",
		0.25,1e-6,0.999999,A4SQP_TRUE)
A4SQP_OPTION(TRUST_GROW,NUM,trust_grow,"Trust grow factor",2,
		"Factor applied to the trust radius after a good boundary-active step.",
		2.0,1.000001,1e6,A4SQP_TRUE)
A4SQP_OPTION(TRUST_ACCEPT,NUM,trust_accept,"Trust acceptance ratio",2,
		"Minimum actual-to-predicted merit reduction ratio required for line-search acceptance.",
		0.0,-1e6,1e6,A4SQP_TRUE)
A4SQP_OPTION(TRUST_GOOD,NUM,trust_good,"Trust good ratio",2,
		"Actual-to-predicted merit reduction ratio that triggers trust-region growth when the step is trust-active.",
		0.75,-1e6,1e6,A4SQP_TRUE)
A4SQP_OPTION(TRUST_TINY_ALPHA,NUM,trust_tiny_alpha,"Tiny-alpha trust shrink",2,
		"Accepted regular steps with alpha at or below this value shrink the trust radius toward the accepted step size; zero disables this update.",
		0.0,0.0,1.0,A4SQP_TRUE)
A4SQP_OPTION(TRUST_TINY_RADIUS_FACTOR,NUM,trust_tiny_radius_factor,"Tiny-alpha trust factor",2,
		"Multiplier on accepted scaled step size used as the new trust-radius target after a tiny-alpha accepted step.",
		2.0,1.0,100.0,A4SQP_TRUE)
A4SQP_OPTION(TRUST_QP_RETRIES,INT,trust_qp_retries,"Trust-region retries",2,
		"Maximum number of trust-radius reductions and QP rebuild retries per SQP iteration.",
		5,0,100,A4SQP_TRUE)
A4SQP_OPTION(TRUST_UNCONSTRAINED,BOOL,trust_unconstrained,"Trust unconstrained",2,
		"Apply the scaled trust-region radius and trust retries to unconstrained objective-only problems.",
		0,A4SQP_TRUE)
A4SQP_OPTION(RESTORATION,BOOL,restoration,"Restoration phase",2,
		"Restore feasibility at an infeasible objective-stationary start or after stalled progress. An AUTO retry may use a bounded feasibility LP for equalities.",
		0,A4SQP_TRUE)
	/* Keep the original slot and default for saved ASCEND parameter sets. */
A4SQP_METADATA(ACTIVE_BOUND_RESTORATION,BOOL,active_bound_restoration,"Active-bound restoration (obsolete)",3,
		"Retained for compatibility. This option has no effect.",
		1,A4SQP_TRUE)
A4SQP_OPTION(ACTIVE_BOUND_RELEASE,BOOL,active_bound_release,"Active-bound release probe",3,
		"Enable the experimental core probe that releases a stationarity-blocking active bound before a short restoration attempt.",
		0,A4SQP_TRUE)
A4SQP_OPTION(REDUCED_GRADIENT_POLISH,BOOL,reduced_gradient_polish,"Reduced-gradient polish",3,
		"Enable an experimental feasible-point reduced-gradient polish followed by restoration.",
		0,A4SQP_TRUE)
A4SQP_OPTION(REDUCED_GRADIENT_POLISH_MODE,STR,reduced_gradient_polish_mode,"Reduced-gradient polish mode",3,
		"FALLBACK polishes stalled feasible points and may try a final Newton step for equality constraints with exact curvature. ON enables iteration-level reduced-gradient polishing. OFF disables both.",
		"OFF",((const char *const[]){"OFF","FALLBACK","ON",NULL}),A4SQP_TRUE)
A4SQP_OPTION(RESTORATION_TRIGGER_ITER,INT,restoration_trigger_iter,"Restoration trigger",2,
		"Number of consecutive materially infeasible non-improving iterations before restoration steps are requested; zero uses the conservative default.",
		3,0,10000,A4SQP_TRUE)
A4SQP_OPTION(RESTORATION_MAX_ITER,INT,restoration_max_iter,"Restoration handoff",2,
		"Maximum consecutive restoration iterations before handing back to the regular SQP objective model; zero disables the cap.",
		0,0,10000,A4SQP_TRUE)
A4SQP_OPTION(RESTORATION_IMPROVE,NUM,restoration_improve,"Restoration progress",2,
		"Required fractional maximum-violation improvement to reset the restoration stall counter.",
		1e-3,0.0,0.999999,A4SQP_TRUE)
A4SQP_OPTION(RESTORATION_MARGIN,NUM,restoration_margin,"Restoration acceptance",2,
		"Required fractional constraint-violation reduction for restoration line-search acceptance.",
		1e-4,0.0,0.999999,A4SQP_TRUE)
A4SQP_OPTION(RESTORATION_HANDOFF_REDUCTION,NUM,restoration_handoff_reduction,"Restoration handoff reduction",2,
		"Fractional constraint-violation reduction from restoration entry required before trying the regular SQP objective model again; zero disables improvement-based handoff.",
		0.5,0.0,0.999999,A4SQP_TRUE)
A4SQP_OPTION(RESTORATION_REENTRY_FACTOR,NUM,restoration_reentry_factor,"Restoration re-entry factor",2,
		"Multiplier on the last restoration handoff violation before further restoration re-entry is allowed after repeated handoffs.",
		2.0,1.0,1e6,A4SQP_TRUE)
A4SQP_OPTION(QP_TIME_LIMIT,NUM,qp_time_limit,"QP time limit",3,
		"Per-QP HiGHS time limit in seconds; zero leaves HiGHS unbounded.",
		0.0,0.0,1e12,A4SQP_TRUE)
A4SQP_OPTION(QP_ITERATION_LIMIT,INT,qp_iteration_limit,"QP iteration limit",3,
		"Maximum HiGHS iterations per QP. Set to zero to disable this limit.",
		2000,0,100000000,A4SQP_TRUE)
A4SQP_OPTION(NLP_LOWER_BOUND_INF,NUM,nlp_lower_bound_inf,"NLP lower infinity",3,
		"Values less than or equal to this are treated as absent lower bounds.",
		A4SQP_C_DEFAULT_LOWER_INF,-1e300,0.0,A4SQP_TRUE)
A4SQP_OPTION(NLP_UPPER_BOUND_INF,NUM,nlp_upper_bound_inf,"NLP upper infinity",3,
		"Values greater than or equal to this are treated as absent upper bounds.",
		A4SQP_C_DEFAULT_UPPER_INF,0.0,1e300,A4SQP_TRUE)
A4SQP_OPTION(VARIABLE_SCALE_PRIORITY,STR,variable_scale_priority,"Variable scale priority",1,
		"AUTO prefers supplied nominals. It can rescale weak output columns in ASCEND complementarity problems and infer missing scales on mixed-scale AUTO retries. MODEL disables inference. START prefers starting magnitudes from the first attempt.",
		"AUTO",((const char *const[]){"AUTO","MODEL","START",NULL}),A4SQP_TRUE)
A4SQP_OPTION(CONSTRAINT_PROBE_LIMIT,INT,constraint_probe_limit,"Constraint curvature probe calls",3,
		"Maximum extra Jacobian callbacks per solve on a small constrained exact-objective AUTO retry. Zero disables curvature probes.",
		128,0,100000000,A4SQP_TRUE)
A4SQP_OPTION(FEASIBILITY_START,STR,feasibility_start,"Feasibility start",3,
		"Try a bounded feasibility repair in variables with zero initial objective derivative, followed by a short Lagrangian BFGS solve. FALLBACK waits for a failed first line search. FIRST tries before ordinary SQP. OFF skips the repair.",
		"FALLBACK",((const char *const[]){"OFF","FIRST","FALLBACK",NULL}),A4SQP_TRUE)
A4SQP_METADATA(DECOMP,STR,decomp,"ASCEND decomposition",1,
		"OFF keeps the full problem. PRE solves independent equations once with QRSlv. QUICK adds downstream solves while retaining bounds and inequalities in SQP. CHECK also defers downstream limits and fails if violated. EXPAND starts like CHECK and retries SQP with violated limits and their dependencies.",
		"OFF",((const char *const[]){"OFF","PRE","QUICK","CHECK","EXPAND",NULL}),A4SQP_FALSE)
A4SQP_METADATA(LSQ_FALLBACK_START,STR,lsq_fallback_start,"SQP start after least squares",1,
		"IMPROVED keeps the last accepted fit after a stall or iteration limit. ORIGINAL restarts SQP at the original point. Evaluation errors always restore the original point.",
		"IMPROVED",((const char *const[]){"IMPROVED","ORIGINAL",NULL}),A4SQP_FALSE)
