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

#endif
