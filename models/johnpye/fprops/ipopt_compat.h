/* IPOPT C interface compatibility.
 * Keep in sync with solvers/ipopt/ipopt_compat.h in the ASCEND tree.
 * This copy allows standalone FPROPS builds without ASCEND headers.
 */
#ifndef ASC_IPOPT_COMPAT_H
#define ASC_IPOPT_COMPAT_H

#include <IpoptConfig.h>
#include <IpStdCInterface.h>

#if defined(IPOPT_VERSION_MAJOR) && (IPOPT_VERSION_MAJOR > 3 \
    || (IPOPT_VERSION_MAJOR == 3 && IPOPT_VERSION_MINOR >= 14))
/* Since 3.14, Number and Index are deprecated and callbacks use bool. */
typedef bool AscIpoptBool;
#else
/* Preserve the original callback ABI, including the int-sized Bool. */
typedef Number ipnumber;
typedef Index ipindex;
typedef Bool AscIpoptBool;
#endif

#endif
