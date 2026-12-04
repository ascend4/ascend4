# Initial Hessian scaling in A4SQP

Keep the identity scale on the first BFGS update when the objective gradient is identical at the two endpoints. In the experimental Lagrangian-BFGS solver, this recovered DISC2, added CHACONN1, and preserved every independently confirmed pass of the earlier prototype. ACOPR30 returned the identical point with the identical evaluation count. The evidence supports this rule for the **opt-in Lagrangian update**. The shipped objective-only update already has this behavior when its objective gradient is constant.

## Why the scale matters

Every BFGS run in the main comparison starts its first QP with the identity Hessian in scaled variable coordinates. At the first usable secant the current solver can replace that identity with `γI`, where `γ = yᵀy / sᵀy`, before applying the damped rank-two update. Here `s` is the accepted displacement. The Lagrangian prototype computes `y` from the change in the objective gradient plus the change in constraint gradients weighted by fixed physical QP multipliers. [Earlier experiment](CUTEST_BFGS_SECANT_EXPERIMENT.md)

CHACONN1 minimizes the height of a maximum of nonlinear functions. DISC2 minimizes a disc radius. Both objectives are linear in the CUTEst variables. Their objective gradients stay constant while the constraint gradients change. On the first attempt the Lagrangian secant gives an initial scalar of **536 on CHACONN1** and **1,569 on DISC2**. Multiplying the entire identity by that scalar makes steps in other directions expensive on the evidence of one observed step. Keeping the identity still lets the rank-two update incorporate the observed Lagrangian curvature. The rule uses exact componentwise equality of the scaled objective gradients, so it needs neither a tuning threshold nor knowledge of the objective's algebraic form.

## Results

At commit `4d2f855c`, each variant used the previous study's starts, scaling, restoration, polishing and limits of 200 major iterations per attempt, 2,000 iterations per QP and 30 seconds per prebuilt problem. AUTO scaling can retry from the original start. Major iteration counts describe the final attempt and CUTEst evaluation counts cover the entire invocation. The audit re-evaluated every reported pass in original CUTEst units. An audited pass requires a repository-classified pass, maximum violation at most 1e-5, and independently fitted sign-constrained stationarity error at most 1e-5 with activity tolerance 1e-6. ACOPP57 timed out in all broad runs. Its longer rerun gave identical endpoints with both Lagrangian rules.

| Broad 160 variant | Reported passes | Audited passes | Jacobian calls, 159 completed problems |
| --- | ---: | ---: | ---: |
| Shipped objective BFGS | 99 | 98 | 380,680 |
| Previous Lagrangian BFGS | 105 | 103 | 391,234 |
| **Identity when the objective gradient stays constant** | **107** | **105** | **379,962** |
| Use the objective secant to choose the scalar | 107 | 104 | 380,842 |
| Use directional curvature, sᵀy / sᵀs | 103 | 101 | 404,010 |
| Cap the scalar to avoid first-step Powell damping | 106 | 103 | 459,730 |
| Combine that cap with the constant-gradient rule | 108 | 105 | 376,912 |

The cap limits γ to five times the directional curvature. This follows from the existing Powell threshold of 0.2. Its extra reported success on DEMBO7 has a signed stationarity error of 185 at each of the three tested activity tolerances. The simpler rule avoids that false success. The two directional scalar fits are related to the two-point secant approximations of Barzilai and Borwein. [Original paper](https://doi.org/10.1093/imanum/8.1.141)

| Default SIF start | Old → new reported iterations | Old → new unscaled stationarity | New unscaled violation | Old → new CUTEst Jacobian calls |
| --- | ---: | ---: | ---: | ---: |
| CHACONN1 | 200 → 83 | 0.0324 → below LP resolution | 7.47e-12 | 16,278 → 2,708 |
| DISC2 | 200 → 93 | 0.0701 → 2.29e-6 | 2.91e-11 | 20,418 → 14,190 |
| ACOPR30 | 184 → 184 | 4.68e-6 → 4.68e-6 | 2.08e-13 | 17,172 → 17,172 |

CHACONN1 reached objective 1.952224494 and DISC2 reached 1.562500000. Relative to the shipped solver, CHACONN1 is a new solve and DISC2 recovers an existing solve. Shipped BFGS solves DISC2 in 31 iterations and 1,250 Jacobian calls. ACOPP14, ACOPP30 and ACOPR14 still exhaust 200 iterations. BT12 is still a regression against shipped BFGS. The total reduction in Jacobian calls comes mostly from CHACONN1 and DISC2. Across the 103 previously audited passes, the calls increased slightly from 38,828 to 39,160.

## Sensitivity checks

- **Nearby starts.** For each of CHACONN1 and DISC2, eight deterministic perturbations used two directions, both signs and relative magnitudes of 1e-4 and 1e-2, clipped to variable bounds. The previous Lagrangian prototype had zero audited passes on both sets. With the constant-gradient rule, CHACONN1 passed the audit on seven of eight. On the eighth the solver reported strict success at objective 2 with signed stationarity error 0.286. DISC2 passed on one of eight. Its default-start recovery remains start-sensitive.
- **Separate problem set.** On the 16 consecutive Hock–Schittkowski problems HS64–HS79, shipped BFGS had six audited passes. Both Lagrangian variants had the same eight. Their total Jacobian calls rose from 35,136 to 40,432 with the constant-gradient rule. Most of the increase was on HS74 and HS75, which exhausted the iteration budget. On the eight common passes, calls rose from 4,338 to 4,404.
- **ACOPR30 work.** Choosing the scalar from the objective secant cut Jacobian calls from 17,172 to 5,682 with audited stationarity 4.92e-6, but lost BT2. A follow-up also used the objective scalar if its predicted directional curvature lay between the observed curvature and five times that value, falling back to the Lagrangian scalar outside that interval and identity for a constant objective gradient. It retained the ACOPR30 saving and BT2 but lost ALLINITC, with higher total Jacobian work than the simple rule.
- **Which initialization matters.** On the seven focal cases, setting the first QP scale to the scaled objective-gradient infinity norm divided by initial trust radius (bounded between 1 and 1e8) lost ACOPR30 and BT2. Using the objective-only secant for the entire first update also lost DISC2 and BT2. Retaining the Lagrangian rank-two update while changing only its initial scalar distinguished the two new passes.
- **Shipped objective-only BFGS.** Applying the directional scalar and the Powell cap separately to this solver gave 94 and 97 audited passes respectively, compared with 98 for the current implementation. The directional variant also timed out on DALLASM at 30 seconds and exhausted the major iterations on a longer rerun. The constant-gradient rule is relevant when constraint curvature enters the secant.

## Reproduction

The local kit is in `~/Download/ascend-acop/scale-study/`. It contains the experimental patch, per-run JSON endpoints, the audited table, 16 additional SIFs and the replay script. The review patch applies on top of the preceding kit's `lagrangian.patch`. Its separate build reproduced classifications, endpoints and derivative counts on all 160 broad and 16 holdout problems. Select the combined update in ASCEND with `OPTION hessian 'BFGS_LAGRANGIAN';` or in the CUTEst runner with `--a4sqp-hessian BFGS_LAGRANGIAN`. The default is `BFGS`.

```sh
bash ~/Download/ascend-acop/scale-study/replay.sh "$PWD"
```

A second script argument may point to an existing build directory from the preceding study containing the decoded cases. Both paths use the saved source archives and the same Ubuntu packages as the [previous study](CUTEST_BFGS_SECANT_EXPERIMENT.md).
