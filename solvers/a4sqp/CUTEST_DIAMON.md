# DIAMON powder diffraction fits

A structure-aware reference method meets the original CUTEst stationarity threshold on **seven of eight names from the published starts**, across two choices of regularization. Those seven names represent five distinct fits. The remaining fit, DMN37143LS, reaches the same threshold after estimating its initial peak centres from its own observations. Two fixed-centre fits also reproduce with derivatives supplied by CUTEst within 200 reduced steps and 30 seconds each. The C driver subsequently verified six names (four distinct fits) under one common policy within the benchmark time and iteration limits. A standalone public-CUTEst-only driver also passed those six names with automatically discovered columns. [Public element-Hessian experiments](#projected-newton-using-only-public-cutest-calls)

The shared A4SQP `CONTINUATION` mode now reproduces six CUTEst passes and solves native DIAMON2DLS from its published start. [Shared-core continuation results](#continuation-in-the-shared-core)

Both exact-Hessian columns in the 160-case overview verify six of the eight names with automatic discovery. The default LM policy passed zero of the eight names in the paired replay. [Matched-policy results](#matched-area-penalties-and-schedules) [160-case matrix](CUTEST_PROGRESS_160.md#problem-outcomes) · [Experiment](cutest/diamon_study.py)

## What is being refined?

The SIFs credit Aaron Parsons at Diamond Light Source's I14 Hard X-ray Nanoprobe. Each fits 4,643 observed intensities with 33 Lorentzian peaks. For scan coordinate $x_i$, peak area $a_j$, half-width $w_j$ and centre $p_j$, the objective is

$$
F = \sum_i \left(\sum_j \frac{a_j}{\pi}\frac{w_j}{(x_i-p_j)^2+w_j^2} - y_i\right)^2.
$$

The 66-variable problems fix the centres. The 99-variable problems also refine them. The observed intensities can differ between the fixed- and free-centre files, including DIAMON2DLS versus DIAMON3DLS. The aliases DIAMON2DLS/DMN15102LS and DIAMON3DLS/DMN15103LS have identical numerical data and default starts within each pair. [Fixed-centre SIF](https://github.com/ralna/SIF/blob/master/DIAMON2DLS.SIF) · [Free-centre SIF](https://github.com/ralna/SIF/blob/master/DIAMON3DLS.SIF)

The connection to Rietveld refinement is the fit to the measured powder profile, including overlapping peaks. Rietveld refinement ties calculated reflection intensities to a crystallographic structure. These SIFs give each peak its own area and width. They contain no atomic coordinates, structure factors or lattice parameters. An engineering description is **whole-profile fitting with independent Lorentzian peaks**. [Rietveld's original paper](https://doi.org/10.1107/S0021889869006558)

## Endpoint comparison

All objectives below are the original sum of squares. The gradient column is the largest absolute component of the full, unscaled CUTEst objective gradient at the selected prototype endpoint. All variables are free, so this is the independent stationarity test. The acceptable threshold is 1e-5. The A4SQP column is the audited Lagrangian BFGS run at revision `bd678bd5`. The IPOPT column is a fresh limited-memory run with 200 iterations on the predecoded problem. Every IPOPT run stopped at its iteration limit.

| SIF names | A4SQP objective | IPOPT objective | Reference objective | Reference gradient | Reduced trial steps | Penalty |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| DIAMON2DLS / DMN15102LS | 392.46 | 2,775,621 | 329.40045 | 3.66e-6 | 111 | All variables |
| DIAMON3DLS / DMN15103LS | 228.59 | 511,336 | 80.33257 | 3.82e-6 | 408 | Weights |
| DMN15332LS | 195.92 | 1,304.82 | 122.07071 | 1.42e-6 | 185 | All variables |
| DMN15333LS | 111.05 | 341.07 | 57.11796 | 1.40e-6 | 255 | All variables |
| DMN37142LS | 158.58 | 287.46 | 100.67756 | 4.85e-6 | 517 | Weights |
| DMN37143LS | 318.54 | 323.25 | 110.10450 | 5.90e-6 | 244 | Anchored, data-seeded centres |

The historical matrix gives five amber cells to limited-memory IPOPT. The fresh CUTEst gradient norms for the six rows above were 2.19, 129,315, 16.08, 106.80, 15.90 and 30.53 respectively. Even the smallest exceeds the acceptable tolerance by over five orders of magnitude. The historical comparator timings included setup and decoding. SLSQP and CONOPT also have zero classified passes across these eight rows in the historical matrix. [Benchmark contract and outcomes](CUTEST_PROFILE_MATRIX_160.md)

## Where progress stalls

- **The first few orders of magnitude are cheap.** At the DIAMON2DLS start, refitting just the 33 weights at the supplied widths takes the objective from 3,557,547 to 586.86 in one linear least-squares solve. The stock A4SQP path spends 20 joint Levenberg–Marquardt iterations, hands off at 393.74, then spends 200 SQP iterations reaching 392.46 with gradient 12.27. Raising the LM cap to 200 yielded 384.92 with gradient 6.81. The same cap timed out on DIAMON3DLS. [Earlier LSQ experiment](CUTEST_LSQ_DENSE_QR_EXPERIMENT.md)
- **A one-off weight adjustment is insufficient.** I fed the rank-revealing conditional weight fit back into the ordinary A4SQP driver and retained the normal LM/SQP options. All six distinct fits still missed stationarity. DIAMON2DLS ended at 404.03 with gradient 28.76. DIAMON3DLS improved to 203.58 but its gradient was 492. Updating the weights as the peak shapes move is materially different from supplying a better initial weight vector.
- **Some parameters are weakly identified.** Over a scan spanning only 4.06 coordinate units, a peak with a half-width of 183 looks nearly constant. Its area and width can grow together with little change in the predicted intensity. Overlapping peaks can also carry large, cancelling signed areas. The DMN15332LS reference point has an area of 7,085. A small raw gradient is evidence of first-order stationarity. Establishing unique physical peak parameters or a globally best fit would require more evidence.
- **DMN37143LS starts with almost no peaks on the scan.** All 33 `START1 POSIT` values equal the corresponding `WEIGHT` values. Only one centre falls in the sampled interval [1.8197, 5.8778]. The starting weight matrix has numerical rank 9 out of 33 at NumPy's default tolerance. The published-start continuations missed stationarity. For the separate engineering experiment, I smoothed the observations, selected the 33 most prominent separated local maxima, then allowed every centre to move. This produced the last row of the table. The SIF's alternate start and solution records were never used to initialize these fits. [DMN37143LS SIF](https://github.com/ralna/SIF/blob/master/DMN37143LS.SIF)

## What helped and what belongs in A4SQP

At every trial set of widths and centres, the prototype solves for the weights by rank-revealing least squares. It uses the exact curvature of the reduced objective, including the residual second derivatives and the response of the optimal weights to a shape change. A trust region controls the nonlinear step. The widths start positive and use log coordinates. A negative width gives the same peak after reversing the area sign. Objective and stationarity checks always use the original SIF coordinates.

A decreasing quadratic penalty keeps nearly dependent peak columns from immediately acquiring huge cancelling coefficients. The weights-only variant augments the conditional weight fit with a ridge penalty. The all-variable variant also penalizes widths and free centres. The anchored variant instead penalizes width and centre displacement from the initialization, with the published starting width 0.02 as the scale. After each stage, the prototype tests the full original gradient and stops the continuation if it meets tolerance. The reported fit excludes the penalty. We tested the same weights-only and all-variable schedules on all six distinct published starts. Weights-only met tolerance on four distinct fits, all-variable on three, with two in common. The table selects a successful variant per case. [Reference implementation](cutest/diamon_study.py)

In a separate replay, the decoded CUTEst Jacobian supplied the weight block and column norms, and CUTEst supplied the original gradient and exact objective Hessian. With the all-variable schedule, DIAMON2DLS took 111 trial steps and 12.12 seconds wall time. DMN15332LS took 198 and 26.51 seconds. Each ran under an external 30-second timeout, including process startup. Both reproduced the listed objectives and passed independent reevaluation. These are standalone prototype runs. The experiment explicitly supplies the affine block and the positive-width transformation. Several other fits used more than 200 steps.

The first experiment identified A4SQP's **existing variable-projection path** as the integration point. The native ASCEND DIAMON2DLS model already requested automatic variable projection. The original CUTEst adapter built a batched residual Jacobian and left the LSQ projection descriptor empty. There is now a concrete two-case test for exposing a verified affine block to that interface, reusing its factorization, and trying decreasing regularization with exact reduced curvature when the objective Hessian is available. The original-gradient check should govern the handoff. The single-refit and extended-LM controls give little support for a global change to initialization or iteration limits. Peak finding belongs with model initialization. [Native model](../../models/test/a4sqp/diamon2dls.a4c) · [LSQ interface](a4sqp_lsq.h) · [CUTEst adapter](cutest/a4sqp_main.c)

## Running variable projection in the A4SQP CUTEst driver

The C driver can now take an explicit jointly affine block through `--lsq-affine-vars`. The list contains decoded variable names. For the eight powder problems, the SIF establishes joint affinity of `WEIGHT1` through `WEIGHT33` for every permitted shape. The adapter obtains the offset and the weight matrix from residuals and their derivatives with those weights set to zero. The ordinary benchmark profile supplies no declaration. A projected success also requires an original-coordinate gradient check before the driver reports strict or acceptable convergence. [CUTEst driver](cutest/a4sqp_main.c) · [Runner](cutest/run_a4sqp_cutest.py)

**Projection with the existing Levenberg–Marquardt solver reduced objectives but gave zero additional DIAMON passes.** At the usual 20-iteration LSQ cap, DIAMON2DLS reached 337.42 before handoff, compared with 393.74 without projection. DMN15332LS reached 142.59 versus 214.47. On DMN15332LS the final full gradient was 2.10e8, despite the better objective. DMN37143LS rejects the singular weight block at the start and recovers the ordinary LM run. In the shared LSQ core, every derivative column now reuses the same pivoted QR factorization. Trial points only pay for the reduced Jacobian when derivatives are requested. With matched builds, the full projected LM plus SQP runs shortened from 25.5 to 9.6 seconds on DIAMON2DLS and 13.7 to 3.1 on DMN15332LS, at identical LSQ handoff objectives. [Shared LSQ core](a4sqp_lsq.c)

**Exact reduced curvature plus decreasing regularization gave five verified names across two policies, representing three distinct fits.** The optional C experiment takes its affine block from the driver, obtains the objective Hessian and residual Jacobian from CUTEst, and performs rank-revealing conditional weight fits. It uses an invertible `sinh` coordinate for every nonlinear variable, with units from the magnitude of its starting value and a floor of 1e-8. Both signs are reachable. It uses no peak formula, width labels, secondary starts or peak finding. Both policies ran on every name. One penalizes all original variables and allows 50 trials per continuation stage. The other penalizes only the weights and allows 25 trials per stage. The comparison therefore also varies the continuation schedule. Each process had 30 seconds, at most 200 reduced trial steps, and the original CUTEst starting vector. [Experimental C implementation](cutest/experiments/projected_newton.c)

| Case | Weights only | All variables | Objective at selected pass | Original gradient | Trials | Wall seconds |
| --- | --- | --- | ---: | ---: | ---: | ---: |
| DIAMON2DLS | Pass | Pass | 329.90462 | 6.87e-6 | 70 | 7.2 |
| DMN15102LS | Pass | Pass | 329.90462 | 6.87e-6 | 70 | 7.2 |
| DIAMON3DLS | Pass | Timeout | 114.95080 | 4.91e-6 | 141 | 25.3 |
| DMN15103LS | Pass | Timeout | 114.42925 | 7.66e-6 | 142 | 26.8 |
| DMN15332LS | Timeout | Pass | 107.73785 | 2.24e-6 | 150 | 12.7 |
| DMN15333LS | Timeout | Timeout | — | — | — | — |
| DMN37142LS | Timeout | Timeout | — | — | — | — |
| DMN37143LS | Timeout | Timeout | — | — | — | — |

The table selects the weights-only endpoint where both policies pass. A separate CUTEst process recomputed every returned objective and gradient from the dumped vector. All five successes stopped in the projected pre-solve at the acceptable threshold of 1e-5. Timeout covers the whole driver, including any SQP fallback. The two 3D aliases have identical input arrays but different operation order in the generated derivative code, and reached different stationary points. These opt-in results do not enter the default 160-case counts.

Seven smaller controls were BARD, BOX3, BOXBODLS, GAUSSIAN and GAUSS1LS through GAUSS3LS. Each exact projected policy verified all seven. Ordinary LM verified six. Projected LM gained GAUSS2LS and lost GAUSS1LS, also verifying six. Projection on BOXBODLS changed the objective from 9,771.5 to 1,168.01 with either projected method. Both endpoints pass the original gradient check. These cases support exposing the affine structure and retaining ordinary LM as a fallback. They also show why a global default needs more evidence.

The new native ASCEND regression fits two numerator coefficients and two nonlinear denominator coefficients in six iterations. The A4SQP CUnit suite had 35 passes, three existing skips, and zero failures. On the full native DIAMON2DLS model, an isolated build with allocation tracing disabled finished 60 LM iterations and handed off to SQP at objective 189.696. The run reached the 120-second limit. This early exact reduced-Hessian experiment ran in the CUTEst driver. [Native regression](../../models/test/a4sqp/lsq_basic.a4c)

To run ordinary projected LM on a rebuilt CUTEst package, pass the weight names explicitly.

```sh
python3 solvers/a4sqp/cutest/run_a4sqp_cutest.py DIAMON2DLS \
  --try-lsq LM --lsq-affine-vars "$(seq -s, -f 'WEIGHT%g' 33)"
```

The exact experiment links a separate driver with GNU ld's `--wrap=a4sqp_lsq_solve` and system LAPACK. The replay bundle at `~/Download/ascend-acop/diamon-vp-study.tar.gz` includes build and run commands, original vectors, independent audits and the paired controls. Ubuntu packages `gcc`, `gfortran` and `liblapack-dev` suffice for the additional compilation against the existing decoded toolkit and A4SQP library.

## Matched area penalties and schedules

One configuration of the experimental C driver passed **five of eight names (three of six distinct fits)** and all seven smaller controls. It regularizes all variables on the fine schedule. The original starts, the 200 reduced-trial cap, the 30-second whole-driver limit and the independent full-gradient threshold of 1e-5 apply throughout. The controls and the three remaining powder fits were run after choosing the policy on DIAMON3DLS and DMN15332LS.

The table gives the independently recomputed gradient infinity norm when a run passed. Each grid used the same stage cap and trust-radius reset for all three penalties. The unpenalized control held the penalty at zero throughout and retained the corresponding stage boundaries. “Timeout” includes any ordinary SQP fallback.

| Penalty | Schedule | DIAMON3DLS | DMN15332LS |
| --- | --- | ---: | ---: |
| None | Fine, 25 trials/stage | Timeout | 0.00377, failed |
| Areas | Fine, 25 | 4.91e-6 | Timeout |
| All variables | Fine, 25 | 2.72e-6 | 7.95e-6 |
| None | Coarse, 50 | Timeout | 0.00441, failed |
| Areas | Coarse, 50 | Timeout | 6.39e-6 |
| All variables | Coarse, 50 | Timeout | 2.24e-6 |

The common policy reached objective 119.61977 on DIAMON3DLS in 140 trials and 107.04257 on DMN15332LS in 151. The areas-only coarse run on DMN15332LS was faster (119 trials) and reached a higher stationary objective (110.48432). DIAMON2DLS and DMN15102LS passed in 75 trials, and DMN15103LS in 140. DMN15333LS, DMN37142LS and DMN37143LS timed out.

Interchanging just the per-stage caps gave a second control. With all-variable regularization on DIAMON3DLS, the coarse grid with 25 trials and the fine grid with 50 both timed out. Only the fine grid *and* 25-trial cap passed within 30 seconds. On DMN15332LS, all four grid/cap combinations passed in 134–158 trials. These are deadline-sensitive outcomes.

### Which variables stall?

The trace records the solver's original CUTEst gradient and parameter vector after conditional refits at stage entries and accepted shape changes. The offline analysis reconstructs each area matrix from the SIF, cross-checks the sum of squares against CUTEst, and computes its singular values. It uses the raw area columns and a relative rank cutoff of `max(m,n) × machine epsilon`. [Trace analysis](cutest/experiments/diamon_trace.py)

* DIAMON3DLS and DMN15332LS start with full-rank area matrices and condition numbers of 2.69 and 3.23. The severe ambiguity on these runs develops **as the shapes move**. At the last unpenalized fine-schedule point on DIAMON3DLS, the largest area derivative was 8.7e-9, the largest width derivative was 479 and the largest centre derivative was 4,337. Peak 31 dominated both shape derivatives.
* On DMN15332LS the unpenalized fine run reached objective 106.27319, lower than the successful all-variable fine run. Its area gradient was 2.0e-8 but width 11 still had derivative 0.00377. The area matrix condition number was 1.73e7. Peaks 21 and 29 dominated the least observable area combination. With the common passing policy the condition number was 8.99e4.
* DMN37143LS is different. Its area matrix starts at numerical rank 9 of 33. Even the last recorded common-policy point had rank 13. For the other two remaining failures, the last traced area gradients were already below 1e-5. DMN15333LS still had width and centre gradients of 0.0069 and 0.0057. DMN37142LS exhausted all 200 reduced trials with a width gradient of 2.6.

### Factoring the area Jacobian directly

The conditional area fit already uses pivoted QR. The change is in the **width-and-centre Newton step**. That step needs the response of the best-fit areas to a change of shape. The original experiment computed it by solving with the area-by-area block of the exact objective Hessian. For a jointly affine block that matrix is $M^T M$, where $M$ is the weighted area Jacobian augmented with the square-root penalty rows. Its condition number is the square of the condition number of $M$. The alternative computes the right singular vectors and singular values of $M$ directly and applies the inverse curvature along its resolved directions. It uses the same objective, conditional fit, continuation schedule, and trust-region step. [Experimental solver](cutest/experiments/projected_newton.c)

On DMN15333LS this produced a new independently verified pass at objective **81.88469**, gradient **6.85e-6**, in **116 trials and 22.17 seconds** with tracing disabled. The data-only area matrix at that point had condition number 1.70e10. The Hessian-block run timed out at a lower objective of 69.48 but had a width gradient of 0.0069 at its last traced point. The trajectories found different fits. A pass certifies original-coordinate stationarity at the returned fit.

| Trace-free SVD run, common fine all-variable policy | Trials | Original objective | Original gradient |
| --- | ---: | ---: | ---: |
| DIAMON2DLS / DMN15102LS | 75 / 75 | 329.90484 | 3.74e-6 / 3.74e-6 |
| DIAMON3DLS / DMN15103LS | 140 / 140 | 119.61977 | 2.79e-6 / 2.76e-6 |
| DMN15332LS | 157 | 107.04257 | 7.95e-6 |
| DMN15333LS | 116 | 81.88469 | 6.85e-6 |

Both remaining names, DMN37142LS and DMN37143LS, timed out in the trace-free rerun. The seven smaller controls all passed the independent audit.

The experimental wrapper selects this algorithm with `A4SQP_VP_SCHUR=svd`, together with `A4SQP_VP_EXPERIMENT=all` and `A4SQP_VP_SCHEDULE=fine`. The reference Hessian-block path remains available for comparison. The two methods use different numerical rank tests: pivoted QR with relative cutoff 1e-14 on the Hessian block, versus singular values with cutoff 1e-13 on the augmented Jacobian. As a control, a 1e-7 cutoff on the directly factorized Jacobian (comparable to 1e-14 after squaring) timed out on DMN15333LS. Its final traced centre derivative was 0.0352. This result supports retaining weak but numerically resolved directions as well as factoring the Jacobian directly.

### Native ASCEND check

A diagnostic build confirmed that ASCEND selects exactly `weight[1]` through `weight[33]` in DIAMON2DLS. Its 4,643-by-33 data matrix had numerical rank 33 and condition number 3.23 at the published start. The native pilot used the existing projected LM solver, three stages of 20 LM iterations, and at most one fallback SQP iteration per stage. Both arms restarted the solver from the preceding native endpoint. One arm temporarily added squared area residuals with coefficients corresponding to penalties 1, 0.01 and 0. The other used the original objective in all three stages. This model gives every area a nominal of 1.

| Native pilot at final stage | Original objective | Max. area derivative | Max. width derivative | Area matrix condition number |
| --- | ---: | ---: | ---: | ---: |
| Original objective in all stages | 186.44078 | 0.888 | 14,354 | 1.00e6 |
| Decreasing area penalty | 295.20751 | 1.75 | 86.8 | 391 |

A separate decoded CUTEst process evaluated both final native vectors. Direct evaluation of the ASCEND data Jacobian supplied the condition numbers. Stabilizing the areas improved conditioning and reduced the largest width derivative, but the control found the better fit and neither endpoint reached stationarity. Immediately before the final SQP handoff, the area/width gradient maxima were 1.0e-7 and 3,929 in the control, versus 1.1e-10 and 9.88 with the decreasing penalty. The linear solve had already fitted the areas accurately in both cases. The single SQP iteration then slightly lowered each objective while increasing its gradient. These results give no basis for making an area penalty the native default.

The matched-study bundle at `~/Download/ascend-acop/diamon-matched-study.tar.gz` contains the replay scripts, complete traces and spectra, independently evaluated endpoints, native stage comparisons and CUnit results.

## Cost of numerical structure detection through the public API

A separate discovery experiment used only the public scalar objective, gradient and analytical Hessian. It tested for coordinates in which the objective is conditionally quadratic. These counts cover discovery alone, from immediately after CUTEst setup through the joint check. Times are local medians of three runs. CUTEST_ureport counts a combined value/gradient call in both columns. There were zero direct residual-vector requests. The cost of any internal model evaluations needed to produce derivatives is included in wall time.

| Problem | Objective evaluations | Gradient evaluations | Hessian evaluations | Time | Discovery outcome |
| --- | ---: | ---: | ---: | ---: | --- |
| DIAMON2DLS | 5 | 104 | 3 | 458 ms | 33 candidates passed both joint checks |
| DIAMON3DLS | 5 | 137 | 3 | 922 ms | 33 candidates passed both joint checks |
| BROWNDEN | 1 | 5 | 1 | 0.020 ms | No individual candidates |
| COATING | 3 | 271 | 2 | 2.70 ms | All 134 passed individually. The first joint check rejected the block |

The full scan stops testing each coordinate at its first failed perturbation. It visits every coordinate before deciding whether to attempt joint validation. Its first joint check reevaluates the original objective, gradient and Hessian, so caching that baseline would save one call of each on runs reaching this check.

An alternative screen tried symmetric perturbations of at most three distinct coordinates, drawn without replacement with a fixed seed. It stopped at the first coordinate consistent with a quadratic. Including the baseline, it used at most seven gradient calls and requested neither objective values nor Hessians. DIAMON2DLS gave a hit in five calls (12 ms), and DIAMON3DLS in three (10 ms). COATING gave a hit in three, despite failing the joint test. The screen can also miss sparse blocks. These timings measure the screen by itself. A hit still requires discovery and validation. This experiment does not run in the standard A4SQP solve. Scripts, per-run counts and timing logs are in `~/Download/ascend-acop/diamon-detection-cost.tar.gz`.

## Projected Newton using only public CUTEst calls

A standalone driver starts from the published scalar problem, discovers the affine columns with `CUTEST_ueh`, and performs conditional area fits and reduced Newton steps with public objective derivatives. A fresh CUTEst process checks each returned endpoint. The driver uses the earlier fine all-variable continuation schedule, 200 reduced trials, a 30-second whole-process deadline and an unscaled gradient tolerance of 1e-5. The standard 160-case matrix measures the normal solver entry point. These are separate experimental runs.

The discovery step queries the element storage size before allocating it. It selects coordinates with nonnegative diagonal entries across groups, checks the joint block for rank at most one in every group, then checks quadratic objective and linear gradient predictions along two joint displacements. On the family this took four values, four gradients, one element Hessian and two Hessian-vector products. With fresh derivatives for each product, CUTEst reported three Hessian evaluations in total. COATING and BROWNDEN stopped after one element Hessian. So did BARD, BOX3, BOXBODLS and GAUSS1LS through GAUSS3LS, where earlier experiments with explicitly declared affine columns succeeded. A missed block is a realistic outcome of discovery.

### Which information matters during the solve?

At fixed shapes let $g_a(0)$ denote the area gradient at zero areas. For a quadratic area objective the penalized stationary equation is $(H_{aa}+2\mu I)a=-g_a(0)$. This eliminates any need for a signed residual vector, but the numerical accuracy depends on how the left-hand side is factored and how accurately the gradient supplies the right-hand side. The pilot tried a direct eigensolve on the assembled block and an SVD of the taller factor recovered from the group Hessians. Both allowed up to two refinement steps using fresh scalar gradients.

At the published start of DMN15333LS, both methods matched the explicit residual QR fit to approximately 15 digits in the areas. At the previously verified endpoint the unpenalized area Jacobian had condition number 1.70e10. With those shapes held fixed, QR gave objective 81.88469178. The assembled-block solve (relative eigenvalue cutoff 1e-14) gave 2415.73796. The element-factor solve (relative singular-value cutoff 1e-13) recovered 81.88469178 and differed from the QR areas by 5.2e-14 in relative norm. The objective was independently recomputed using the original CUTEst problem. This fixed-shape result tests the inner solve alone.

A second dependency is step scaling for widths and centres. The explicit-residual driver uses residual Jacobian column norms. Substituting the square root of the absolute objective Hessian diagonal in that driver caused both DIAMON2DLS and DMN15333LS to miss the deadline. For DIAMON2DLS the projected phase exhausted its 200 trials. For a public-only approximation, the pilot took the three strongest area derivatives in each measurement and used the mixed area/shape Hessian entries to estimate each shape derivative. Two ratios had to agree. On these models a shape changes only one peak coefficient, so the other two ratios can cancel the unknown row sign when computing a column norm. Insufficient agreement uses diagonal scaling for the affected column. Across all width/centre column norms at the start and reference endpoint of DIAMON2DLS and DMN15333LS, the estimates agreed with explicitly evaluated norms to within 4.4e-16 relative error. This is a model-dependent numerical hint used only for step scaling.

On the six distinct fits, discovery followed by assembled-block solves and diagonal shape scaling passed DMN15332LS alone. Rebuilding the area factor with the same scaling also passed that case alone. Rebuilding the factor and estimating shape scales passed DIAMON2DLS and DMN15332LS. Reusing the reduced derivatives and eigensystem when only the trust radius changed brought DIAMON3DLS within the deadline. In the measured DIAMON3DLS run this took 128 trials and 24.99 seconds. The matching explicit-residual reference passed four distinct fits, including DMN15333LS.

The cached derivative run on DMN15333LS converged in 168 trials and 32.06 seconds in an extended diagnostic. Summing consecutive group triangles with identical variable lists before scattering into the assembled Hessian reduced work but still missed the deadline. Requesting gradient and element Hessian together through `CUTEST_ugreh` brought the same trajectory under 30 seconds. Three independent process runs took 28.72, 28.70 and 28.72 seconds. Each endpoint had objective 68.96666896 and independently evaluated gradient norm 3.35e-6. The earlier explicit-residual driver reached a different stationary point, objective 81.88469178. The public experiment still uses the continuation policy developed on this family.

| Original scalar CUTEst problem | Trials | Seconds | Original objective | Original gradient infinity norm |
| --- | ---: | ---: | ---: | ---: |
| DIAMON2DLS | 75 | 7.75 | 329.90484 | 3.74e-6 |
| DMN15102LS | 75 | 7.71 | 329.90484 | 3.74e-6 |
| DIAMON3DLS | 128 | 22.22 | 119.61977 | 2.83e-6 |
| DMN15103LS | 129 | 22.26 | 119.61977 | 2.72e-6 |
| DMN15332LS | 142 | 13.73 | 107.04257 | 7.95e-6 |
| DMN15333LS | 168 | 28.72 | 68.96667 | 3.35e-6 |
| DMN37142LS | 200 | 18.46 | 102.97294 | 0.221 |
| DMN37143LS | At least 150 | 30.01 | Timed out | — |

### Storage and the native solver interface

On a 99-variable family member `CUTEST_udimse` reported 4,643 groups, 22,982,850 upper-triangular values and 459,657 variable indices. The values alone occupy 175.3 MiB. The public driver peaked near 394 MiB RSS. By comparison, all 4,643 signed Jacobian rows at 99 doubles per row occupy 3.51 MiB, the 33 area columns occupy 1.17 MiB and one assembled Hessian triangle needs 38.7 KiB. Each measurement involves every peak. Structural zero compression within the measurement buys little. On COATING the same size query reported just 2,772 element values for 134 variables over 252 groups. The element format is much cheaper when each group involves few variables.

The ASCEND system LSQ view already provides weights, signed residuals, sparse residual Jacobian rows and a structurally identified jointly affine set for recognised expressions. Keep those model properties shared. The A4SQP LSQ problem now has an optional exact objective Hessian callback. Both frontends supply it, and the experimental CUTEst driver consumes it. The native Gauss–Newton and LM modes still use the residual Jacobian. The shared core now implements a reduced Newton step for both frontends. [Core results](#reduced-newton-in-the-shared-a4sqp-core) Conditional fitting, rank selection, QR/SVD and step acceptance belong in that core. Keep group-curvature inference as a CUTEst adapter experiment. A shared element-Hessian API would be worth revisiting for a solver that can use small groups on general partially separable objectives. For larger sparse NLPs, the existing HiGHS QP interface already accepts sparse Hessian columns. The exact-Hessian assembly still builds a dense temporary and the LSQ code allocates dense normal, damping and projected-Jacobian workspaces. For generally sparse NLPs, build the Hessian sparsity pattern from relation incidence once and accumulate into it, then measure factorization fill and peak RSS as the model grows. For tall dense fits such as DIAMON, factor the area columns directly. A row-block QR could reduce working storage while retaining the conditioning advantage. The native LSQ row evaluator allocates a gradient over every objective variable and filters out current numerical zeros. A reusable sparse pattern would have to come from expression incidence, since a derivative can vanish at one iterate and reappear at the next. [Shared LSQ view](../../ascend/system/lsq.h) · [Exact Hessian assembly](a4sqp_hessian.c) · [LSQ storage](a4sqp_lsq.c) · [HiGHS interface](a4sqp_qp_highs.c)

The reproduction bundle in `~/Download/ascend-acop/diamon-public-projection.tar.gz` includes the C sources, replay scripts, per-run counters, process memory, original-coordinate audits and fixed-shape comparisons. In this CUTEst build, calling the dense Hessian routine after an element Hessian in the same workspace caused a crash in the scratch probe. The standalone prototype used a short-lived subprocess for discovery. The integrated driver now reloads the CUTEst workspace in-process. All timed runs include discovery.

## Reduced Newton in the shared A4SQP core

The opt-in `PROJECTED_NEWTON` mode evaluates the unpenalized objective throughout the solve. It refits the affine variables by pivoted QR, eliminates their curvature from the exact objective Hessian and backtracks along a damped Newton direction. ASCEND identifies the affine block from the residual expressions. The CUTEst runs below explicitly declared the affine variables and used the ordinary driver linked to the core, without the experimental wrapper. The separate `CONTINUATION` mode adds the prototype’s schedule, trust region and coordinate change. [Solver options](../../A4SQP.md) · [Core implementation](a4sqp_lsq.c)

The comparison used the published starts, identical affine declarations, 200 LSQ iterations, a 30-second whole-process limit, strict tolerance `1e-7` and acceptable tolerance `1e-5`. Each reported endpoint was evaluated in a fresh CUTEst process using the original objective. The gradient columns include every original variable. The LM column includes the normal SQP handoff on its two unsuccessful runs. All seven Newton endpoints came directly from the LSQ phase.

| Problem | Projected LM final gradient | Reduced Newton final gradient | Newton iterations |
| --- | ---: | ---: | ---: |
| BARD | 7.58e-8 | 3.79e-10 | 8 |
| BOX3 | 3.03e-8 | 8.41e-8 | 7 |
| BOXBODLS | 6.41e-7 | 4.43e-11 | 6 |
| GAUSS1LS | 1.09e-4 | 1.56e-8 | 5 |
| GAUSS2LS | 1.72e-7 | 1.49e-9 | 6 |
| GAUSS3LS | 1.71e-7 | 1.24e-7 | 9 |
| DMN15332LS | 1.99e8 | 2.42e-8 | 147 |

DMN15332LS reached objective 116.78961942. On DIAMON2DLS the LSQ phase used all 200 iterations and handed off at objective 215.13221395 and gradient 0.501. The process reached its deadline. DIAMON3DLS, DMN15333LS, DMN37142LS and DMN37143LS also reached the deadline. The two alias names were omitted. This gives one verified pass among the six distinct diffraction fits for the unpenalized core method.

For a direct frontend comparison, the native DIAMON2DLS model ran from `set_start1`. Its detected block comprised the 33 areas. At the second accepted Newton step a fresh CUTEst process measured objective 580.8377120329969 and gradient 30602.3236088015 on the native vector. The CUTEst frontend reached 580.8377120329974 and 30602.3236088014 at the same step. A native 30-second run accepted four steps and ended above tolerance. This separates agreement on the step itself from convergence of the whole fit.

The CUnit regression checks a scalar and a two-variable reduced Newton step against central differences of independently derived profile gradients. It covers indefinite curvature, non-unit weights, a constant residual large enough to mask an improvement in the rounded objective, singular fits, evaluation failures and rejected trials. A native ASCEND regression solves the rational-fit model with projection and exact curvature. Run both from the repository root.

```sh
./a4 cutest -- --on-error=fail solver_a4sqp.a4sqp_projected_newton_step solver_a4sqp.a4sqp_projected_newton_native
```

## Continuation in the shared core

Both frontends now call the same implementation. The native model supplies signed residuals, their Jacobian, the exact objective Hessian and the structurally identified affine block. The CUTEst runs explicitly declared the 33 areas. The core fits them by pivoted QR and uses the SVD of the augmented affine Jacobian for the reduced curvature. It penalizes all variables on the fine schedule `1, .01, 1e-4, 1e-6, 1e-7, 1e-8, 1e-9, 1e-10, 0`. The nonlinear step uses sinh coordinates, Jacobian column scaling and a trust region. All stopping gradients and reported objectives use the original unpenalized problem. [Implementation](a4sqp_lsq_continuation.c)

The CUTEst runs used the published start, the ordinary driver, a shared 200-trial cap across stages, a 30-second whole-process deadline and a full-gradient acceptance threshold of `1e-5`. Each successful vector was independently evaluated in a fresh CUTEst process.

| CUTEst name | Reduced trials | Original objective | Full gradient infinity norm |
| --- | ---: | ---: | ---: |
| DIAMON2DLS | 75 | 329.90484117 | 3.74e-6 |
| DMN15102LS | 75 | 329.90484117 | 3.74e-6 |
| DIAMON3DLS | 140 | 119.61976863 | 2.79e-6 |
| DMN15103LS | 140 | 119.61976863 | 2.76e-6 |
| DMN15332LS | 157 | 107.04257363 | 7.95e-6 |
| DMN15333LS | 116 | 81.88469178 | 6.85e-6 |
| DMN37142LS | 200 before SQP handoff | Timed out | — |
| DMN37143LS | — | Timed out | — |

**Native DIAMON2DLS** started at `set_start1` with both widths and areas free. ASCEND reported convergence on trial 75 at penalty `1e-8`. Independent CUTEst evaluation of the saved native vector gave objective 329.9048411652308 and full gradient norm 3.7418540623e-6. This meets the configured acceptable threshold. The native run took 446.81 seconds and peaked at 339 MiB RSS with allocation tracing disabled. The CUTEst run took 6.98 seconds. The native timing includes model instantiation and the solve. A second full run through the model method below converged on trial 75 in 445.37 seconds. Timing the native exact Hessian routine directly accounted for 407.73 seconds across 74 calls, or 91.5% of that run.

### Which parts made a difference?

Three diagnostic builds changed only the penalty or the free-coordinate map. The zero-penalty builds set every stage's `mu` to zero and kept the stage boundaries and radius resets. The linear-coordinate builds used `x_j = u_j v_j`, adjusted the chain rule accordingly and kept the trust region and the per-coordinate step cap. All four configurations used SVD for the affine curvature and the same published start. The table gives the full original gradient norm at the LSQ endpoint before any SQP handoff. Every unsuccessful entry used all 200 trials.

| CUTEst fit | Penalty and sinh | Zero penalty, sinh | Penalty, linear coordinates | Zero penalty, linear coordinates |
| --- | ---: | ---: | ---: | ---: |
| DIAMON2DLS | **3.74e-6** | **3.88e-6** | 829 | 817 |
| DIAMON3DLS | **2.79e-6** | 9.86e3 | 38.5 | 149 |
| DMN15333LS | **6.85e-6** | 315 | 132 | 1.75 |

DIAMON2DLS converged in 66 trials with the sinh map and zero penalty. A fresh process verified objective 329.9043132242 and gradient norm 3.88e-6. The coordinate map made the difference on this fit under these controls. DIAMON3DLS and DMN15333LS needed both ingredients to pass within the trial budget. The trust-region policy was held fixed throughout this comparison.

### Reproduction

Reproduce the native solve in a LAPACK-enabled build with

```sh
./a4 run models/test/a4sqp/diamon2dls.a4c -r use_a4sqp_continuation --progress
```

The regression below checks the first penalized step against a finite difference of an independently derived profile gradient in sinh coordinates. It checks full unpenalized stationarity, iteration limits, early exit and error handling, and solves a native problem with dependent affine columns and a negative nonlinear coordinate.

```sh
./a4 cutest -- --on-error=fail solver_a4sqp.a4sqp_lsq_continuation
```

## Blind CUTEst fallback and memory limits

A paired replay of the in-process driver on the predecoded 160 problems used the exact Lagrangian profile and switched only the driver policy between `--try-lsq LM` and `--try-lsq AUTO`. Both policies used the published starts, a 30-second process limit, a 200-iteration SQP limit and the existing independent original-coordinate audit. AUTO received no problem names or variable names as hints. The runner still defaults to LM.

| LSQ policy | Classified passes | Independently verified | Verified diffraction names |
| --- | ---: | ---: | ---: |
| LM | 132/160 | 131/160 | 0/8 |
| AUTO | 138/160 | 137/160 | 6/8 |

AUTO retained every verified LM pass. It added DIAMON2DLS, DMN15102LS, DIAMON3DLS, DMN15103LS, DMN15332LS and DMN15333LS. These represent four distinct fits. The six full gradient norms ranged from 2.76e-6 to 7.95e-6. All six used the ordinary 20 LM iterations followed by 75 to 157 continuation trials out of the remaining 180. DMN37142LS exhausted the shared budget and DMN37143LS timed out.

Only nine problems reached discovery. Eight diffraction problems passed the block checks. FBRAIN3LS declined after one element-Hessian call and continued with its ordinary SQP handoff. GBRAINLS solved during LM. The other 151 cases, including GBRAINLS, incurred zero discovery evaluations. For a candidate block, validation costs four signed-residual and two dense Jacobian evaluations. The info message after a successful continuation prints the explicit block and direct options for subsequent solves. [Runner options and gates](cutest/README.md)

**The large allocation belongs to CUTEst structure discovery.** The in-process estimate for DIAMON3DLS was 354.3 MiB. A 256 MiB budget rejected the probe before any Hessian or validation call. With the default 512 MiB budget, the driver identified 33 affine variables and finished in 25.1 seconds at objective 119.61976863 and full gradient norm 2.79e-6. A separate successful replay peaked at 490.2 MiB RSS for the entire process, including the LM and CUTEst state. The budget covers the estimated probe workspace. Native ASCEND supplies the affine block from its model expression.

Two details matter when reusing the CUTEst driver. First, assembly uses one-based end pointers. One spare row-index slot and two spare value slots avoided a final resize that had spilled a 570 MiB Fortran scratch file in the memory-limited prototype. Second, in a direct replay on DIAMON2DLS and DIAMON3DLS, repeated dense Hessian calls after an element Hessian crashed in the same workspace. After termination and fresh setup, both dense matrices matched the dense-only control bit for bit on each case. The driver now retains the LM point, releases the probe buffers and calls `CUTEST_uterminate` and `CUTEST_usetup` after every attempted element-Hessian evaluation. The driver carries evaluation counters and timings across that reset.

DIAMON2DLS fault-injection tests checked the vector actually delivered to SQP. A 1 MiB budget rejection, failure to allocate the triangle, an allocation error returned by the element-Hessian routine, and failure to allocate the validation Jacobian all preserved the 66 LM coordinates bit for bit. Only the latter two required a fresh workspace. A forced setup error stopped the driver before it could call SQP and returned the saved LM point when requested. The allocation regression also passed AddressSanitizer, UndefinedBehaviorSanitizer and leak checking. [Allocation regression](cutest/tests/test_discover.c) · [Full-solve regression](cutest/tests/test_discovery_workspace.py)

## Reproduction of the standalone Python fit

The standalone fit uses the Ubuntu packages `python3-numpy` and `python3-scipy`. Set `MASTSIF` to the directory containing the original SIFs and `DIAMON_WORK_DIR` to the directory for traces and endpoints. Both default to the current directory. The tools accept relative paths under the corresponding directory and absolute paths within it. Run the following commands from the repository root.

```sh
export MASTSIF="$HOME/Download/ascend-acop/broad160-sif"
export DIAMON_WORK_DIR=/tmp/diamon-fit
study=solvers/a4sqp/cutest/diamon_study.py
export OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1
python3 "$study" --penalty all --save . DIAMON2DLS.SIF DMN15332LS.SIF DMN15333LS.SIF
python3 "$study" --penalty weights --save . DIAMON3DLS.SIF DMN37142LS.SIF
python3 "$study" --penalty anchored --seed-centres --save . DMN37143LS.SIF
```

The companion bundle at `~/Download/ascend-acop/diamon-study.tar.gz` contains endpoint vectors for all eight SIF names, the independent CUTEst audits, IPOPT and A4SQP outputs, continuation traces and the two decoded-derivative replays. Its README includes build and verification commands for an existing decoded toolkit using `gcc` and `gfortran`.
