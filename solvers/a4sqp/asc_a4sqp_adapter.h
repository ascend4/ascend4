/*
 * A4SQP slv_system_t adapter.
 */

#ifndef ASC_A4SQP_ASCEND_H
#define ASC_A4SQP_ASCEND_H

#include <ascend/system/slv_client.h>

struct A4SqpSystem;
struct A4SqpView;

int asc_a4sqp_build_view(struct A4SqpSystem *sys, slv_system_t server);
/* Only the unscaled values are valid until completion at the same point. */
int a4sqp_view_capture_values(struct A4SqpSystem *sys, slv_system_t server, int safe);
int a4sqp_view_capture_derivatives(struct A4SqpSystem *sys, int safe);
int asc_a4sqp_complete_view(struct A4SqpSystem *sys);

#endif
