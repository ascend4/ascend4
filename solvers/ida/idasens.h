/* Forward sensitivities for the IDA integrator. GPL-2.0-or-later. */
#ifndef ASC_IDASENS_H
#define ASC_IDASENS_H

#include "idatypes.h"

IntegratorSolveForwardFn ida_sens_solve;
IntegratorInitialiseFn ida_sens_initial;
int ida_sens_start(IntegratorSystem *sys, void *mem, N_Vector y0);
int ida_sens_get_ic(IntegratorSystem *sys, void *mem);
int ida_sens_restart(IntegratorSystem *sys, void *mem);
int ida_sens_sample(IntegratorSystem *sys, void *mem, unsigned long sample, realtype t);
int ida_sens_enter(IntegratorSystem *sys, void *mem, realtype t, const int *roots);
IntegratorReinitFn ida_sens_reset;
int ida_sens_leave(IntegratorSystem *sys, void *mem, int reconfigured);
int ida_sens_check_endpoint(IntegratorSystem *sys, int at_start);

#endif
