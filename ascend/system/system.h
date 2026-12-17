/*	ASCEND modelling environment
	Copyright (C) 1990 Karl Michael Westerberg
	Copyright (C) 1993 Joseph Zaher
	Copyright (C) 1994 Joseph Zaher, Benjamin Andrew Allan
	Copyright (C) 2006 Carnegie Mellon University

	This program is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2, or (at your option)
	any later version.

	This program is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*//** @defgroup system System Instantiation/Destruction
	System routines for the SLV solver.

	This is the ASCEND version of the system module.
	This provides a means of extracting a solver system
	from an ASCEND instance tree.

	The result is supposed to appear totally instance
	independent, though it is not really, so that
	only the var and rel modules need to know about
	the ascend compiler.

	With any luck the expr, exprman, and relman files leave.
*//*
	by Karl Michael Westerberg and Joseph Zaher
	Created: 2/6/90
	Last in CVS: $Revision: 1.8 $ $Date: 1997/07/18 12:17:26 $ $Author: mthomas $

	04/94 - original version by Joe Zaher
	06/96 - total reimplementation by Ben Allan
*/

#ifndef ASC_SYSTEM_H
#define ASC_SYSTEM_H

#include <ascend/general/platform.h>
#include <stdio.h>
#include "slv_types.h"

/**	@addtogroup system System
	@{
*/

typedef enum SystemBuildMode {
  SYSTEM_BUILD_NORMAL = 0,
  SYSTEM_BUILD_INITIAL = 1
} SystemBuildMode;

ASC_DLLSPEC void system_set_build_mode(SlvBackendToken inst, SystemBuildMode mode);
/**<
	Sets equation inclusion on the instance tree to match the requested build mode.
	Normal mode excludes `INITIAL` equations; initial mode includes them.
 */

ASC_DLLSPEC slv_system_t system_build_with_mode(SlvBackendToken inst, SystemBuildMode mode);
/**<
	Builds a solver system after first setting the instance tree to the requested
	build mode. The instance tree remains in that mode after the call.
 */

ASC_DLLSPEC slv_system_t system_build(SlvBackendToken inst);
/**<
	In ascend, backendtoken is a struct Instance *.
	Visits the instance tree and collects all variables,
	relations, and objective functions into pointer lists.

	This function needs to be called before slv_select_solver, but does not
	need to be re-called if the a new solver is selected. -- JP
*/

struct rel_relation;
/** Build an equation-only system for a subset of the parent's real equations.
 * Solver variables and equations have private lists, incidence, flags and
 * permutations. Other real inputs are borrowed read-only. The underlying
 * model instances (including variable values) are shared. Destroy the child
 * with system_destroy before destroying or reanalysing the parent. */
ASC_DLLSPEC slv_system_t system_build_real_subsystem(slv_system_t parent,
		struct rel_relation *const *rows, int nrows);

ASC_DLLSPEC int system_debug_precheck_dae(SlvBackendToken inst, FILE *fp);
/**<
	Builds a temporary solver system up to the point just before final
	top-level ODE independent-variable validation, then writes a diagnostic
	report describing independents, derivative chains, solver variables and
	solver relations.

	This is intended for debugging cases where system_build() would otherwise
	discard the partially built slv_system_t on failure.
 */

ASC_DLLSPEC void system_destroy(slv_system_t sys);
/**<
	Destroys the latest model formulation.
*/

ASC_DLLSPEC void system_free_reused_mem(void);
/**<
	Deallocates any memory that solvers may be squirrelling away for
	internal reuse. Calling this while any slv_system_t exists
	is likely to be fatal: handle with care.
*/

/* @} */

#endif  /* ASC_SYSTEM_H */
