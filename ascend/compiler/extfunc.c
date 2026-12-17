/*
  ASCEND modelling environment
  Copyright (C) 1990, 1993, 1994 Thomas Guthrie Epperly, Kirk Andre Abbott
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
*//*
  by Kirk Andre Abbott
  Created: July 4, 1994.
  Last in CVS: $Revision: 1.8 $ $Date: 1998/02/05 22:23:26 $ $Author: ballan $
*/

#include "extfunc.h"

#include <ascend/general/ascMalloc.h>
#include <ascend/general/panic.h>
#include <ascend/general/hashpjw.h>
#include <ascend/general/list.h>
#include <ascend/general/table.h>
#include <ascend/general/dstring.h>

#include "symtab.h"
#include "instance_enum.h"
#include "instance_io.h"
#include "extcall.h"
#include "atomvalue.h"
#include "rel_blackbox.h"

/*------------------------------------------------------------------------------
  forward decls and typedefs etc
*/

/* make efdebug 1 if you want spew */
#define EFDEBUG 0

#define EXTFUNCHASHSIZE 31

static struct Table *g_ExternalFuncLibrary = NULL;

/*-----------------------------------------------------------------------------
  BLACK BOX STUFF
*/

int CreateUserFunctionBlackBox(CONST char *name,
  	ExtBBoxInitFunc *init,
  	ExtBBoxFunc *value,
  	ExtBBoxFunc *deriv,
  	ExtBBoxFunc *deriv2,
  	ExtBBoxFinalFunc *final,
  	CONST unsigned long n_inputs,
  	CONST unsigned long n_outputs,
  	CONST char *help,
  	double inputTolerance
){
  struct ExternalFunc *efunc;
  int isNew = 0;
  if(!name || !g_ExternalFuncLibrary){
    return 1;
  }
  efunc = LookupExtFunc(name);
  if(efunc != NULL){
    if(efunc->etype != efunc_BlackBox)return 1;
  /* name has already been seen, so now fill in the details */
    isNew = 0;
  }else{
    isNew = 1;
    efunc = ASC_NEW(struct ExternalFunc);
    asc_assert(efunc!=NULL);
    efunc->help = NULL;
    efunc->name = ASC_STRDUP(SCP(AddSymbol(name)));
  /* CONSOLE_DEBUG("Created new efunc at %p",efunc); */
  /* add or find name in symbol table */
  /* the main symtab owns the string */
  }

  efunc->etype = efunc_BlackBox;
  efunc->n_inputs = n_inputs;
  efunc->n_outputs = n_outputs;
  if (init != NULL) {
    efunc->u.black.initial = init;
  } else {
    efunc->u.black.initial = DefaultExtBBoxInitFunc;
  }
  if(!value){
    efunc->u.black.value = ErrorExtBBoxValueFunc;
  }else{
    efunc->u.black.value = value;
  }
  efunc->u.black.deriv = deriv;
  if(!deriv){ 
    /*
       this needs to be set to NULL, since we will automatically apply
       finite difference if a deriv fn has not explicitly been provided.
    */
    efunc->u.black.deriv = NULL;
  }
  efunc->u.black.deriv2 = deriv2;
  if(!deriv){ 
    efunc->u.black.deriv2 = DefaultExtBBoxFuncDeriv2FD;
  }
  efunc->u.black.final = final;
  if(final != NULL){
    efunc->u.black.final = final;
  }else{
    efunc->u.black.final = DefaultExtBBoxFinalFunc;
  }
  efunc->u.black.inputTolerance = inputTolerance;
  if(help){
    if (efunc->help) ascfree((char *)efunc->help);
    efunc->help = ASC_STRDUP(help);
  }else{
    efunc->help = NULL;
  }

  if(isNew){
  /* CONSOLE_DEBUG("NEW BLACKBOX EFUNC %p ('%s', %lu inputs, %lu outputs, type=%d, value func=%p)"
  	,efunc, name, n_inputs, n_outputs, (int)efunc->etype, value
  ); */
    (void)AddExternalFunc(efunc,1);
  }
  return 0;
}

ExtBBoxInitFunc * GetInitFunc(struct ExternalFunc *efunc){
  asc_assert(efunc!=NULL);
  /* return (ExtBBoxInitFunc*)efunc->u.black.init; */
  return efunc->u.black.initial;
}

ExtBBoxFinalFunc * GetFinalFunc(struct ExternalFunc *efunc){
  asc_assert(efunc!=NULL);
  return efunc->u.black.final;
}

ExtBBoxFunc *GetValueFunc(struct ExternalFunc *efunc){
  asc_assert(efunc!=NULL);
  AssertMemory(efunc->etype);

  /* CONSOLE_DEBUG("GETVALUEFUNC efunc = %p, type = %d",efunc,(int)efunc->etype); */
  asc_assert(efunc->etype == efunc_BlackBox);
  return efunc->u.black.value;
}

double GetValueFuncTolerance(struct ExternalFunc *efunc){
  asc_assert(efunc!=NULL);
  asc_assert(efunc->etype == efunc_BlackBox);
  return efunc->u.black.inputTolerance;
}

ExtBBoxFunc *GetDerivFunc(struct ExternalFunc *efunc){
  asc_assert(efunc!=NULL);
  asc_assert(efunc->etype == efunc_BlackBox);
  return efunc->u.black.deriv;
}

ExtBBoxFunc *GetDeriv2Func(struct ExternalFunc *efunc){
  asc_assert(efunc!=NULL);
  asc_assert(efunc->etype == efunc_BlackBox);
  return efunc->u.black.deriv2;
}

int DefaultExtBBoxInitFunc(struct BBoxInterp *interp,
                            struct Instance *data,
                            struct gl_list_t *arglist
){
  (void)arglist;
  (void)data;
#if EFDEBUG
  CONSOLE_DEBUG("Default do-nothing DefaultExtBBoxInitFunc called.");
#endif
  interp->user_data = NULL;
  return 0;
}

int ErrorExtBBoxValueFunc(
  	struct BBoxInterp *interp,
  	int ninputs,
  	int noutputs,
  	double *inputs,
  	double *outputs,
  	double *jacobian
){
  (void)interp;
  (void)ninputs;
  (void)noutputs;
  (void)inputs;
  (void)outputs;
  (void)jacobian;
  CONSOLE_DEBUG("Do-nothing ErrorExtBBoxValueFunc called.\nBlackbox writer is an idiot or memory corrupted.");
  return -1;
}

void DefaultExtBBoxFinalFunc(struct BBoxInterp *interp){
#if EFDEBUG
  CONSOLE_DEBUG("Default do-nothing DefaultExtBBoxFinalFunc called.");
#endif
  (void)interp;
}

int DefaultExtBBoxFuncDeriv2FD(
  	struct BBoxInterp *interp,
  	int ninputs,
  	int noutputs,
  	double *inputs,
  	double *outputs,
  	double *jacobian
){
#if EFDEBUG
  CONSOLE_DEBUG("Braindead DefaultExtBBoxFuncDeriv2FD called.");
#endif
  (void)interp;
  (void)ninputs;
  (void)noutputs;
  (void)inputs;
  (void)outputs;
  (void)jacobian;

  ERROR_REPORTER_HERE(ASC_PROG_WARNING,"2nd partials merely a dream, returning -1");
  return -1; /* FIXME */
}

/*------------------------------------------------------------------------------
  GLASS BOX STUFF
*/

#if 0
int CreateUserFunctionGlassBox(CONST char *name,
  	       ExtEvalFunc *init,
  	       ExtEvalFunc **value,
  	       ExtEvalFunc **deriv,
  	       ExtEvalFunc **deriv2,
  	       ExtEvalFunc *final,
  	       CONST unsigned long n_inputs,
  	       CONST unsigned long n_outputs,
  	       CONST char *help)
{
  struct ExternalFunc *efunc;
  int isNew = 0;
  if (name == NULL) {
    return 1;
  }
  efunc = LookupExtFunc(name);
  if (efunc != NULL) {    /* name was pre-loaded -- just update the info */
    isNew = 0;
  } else {
    isNew = 1;
    efunc = ASC_NEW(struct ExternalFunc);
    asc_assert(efunc!=NULL);
    efunc->help = NULL;
    efunc->name = ASC_STRDUP(SCP(AddSymbol(name)));
  /* add or find name in symbol table */
  /* the main symtab owns the string */
  }

  efunc->etype = efunc_GlassBox;
  efunc->n_inputs = n_inputs;
  efunc->n_outputs = n_outputs;
  efunc->u.glass.initial = init;
  efunc->u.glass.value = value;
  efunc->u.glass.deriv = deriv;
  efunc->u.glass.deriv2 = deriv2;
  efunc->u.glass.final = final;
  if (help) {
    if (efunc->help) ascfree((char *)efunc->help);
    efunc->help = ASC_STRDUP(help);
  } else {
    efunc->help = NULL;
  }

  if (isNew) {
    (void)AddExternalFunc(efunc,1);
  }
  return 0;
}


/*
 * GlassBox relations in particular register not just
 * a single function but rather a pointer to a jump table
 * of functions. There will be a jump table ptr for each
 * of value, deriv, deriv2.
 */

/*
 * The following means:
 * GetValue is a function that returning pointer to array[] of
 * pointer to functions, which take args and return an int.
 *
 * int (*(*GetValueJumpTable(struct ExternalFunc *efunc))[])(args)
 */

ExtEvalFunc **GetValueJumpTable(struct ExternalFunc *efunc)
{
  asc_assert(efunc!=NULL);
  asc_assert(efunc->etype == efunc_GlassBox);
  return efunc->u.glass.value;
}

ExtEvalFunc **GetDerivJumpTable(struct ExternalFunc *efunc)
{
  asc_assert(efunc!=NULL);
  asc_assert(efunc->etype == efunc_GlassBox);
  return efunc->u.glass.deriv;
}

ExtEvalFunc **GetDeriv2JumpTable(struct ExternalFunc *efunc)
{
  asc_assert(efunc!=NULL);
  asc_assert(efunc->etype == efunc_GlassBox);
  return efunc->u.glass.deriv2;
}
#endif

/*------------------------------------------------------------------------------
  EXTERNAL METHOD STUFF
*/

int CreateUserFunctionMethod(CONST char *name
  	       ,ExtMethodRun *run
  	       ,CONST long n_args
  	       ,CONST char *help
  	       ,void *user_data
  		   ,ExtMethodDestroyFn *destroyfn
){
  struct ExternalFunc *efunc;
  struct MethodExternalFunc previous = {0};
  int isNew;
  if (!name || !g_ExternalFuncLibrary) {
    return 1;
  }
  efunc = LookupExtFunc(name);
  isNew = efunc == NULL;
  if (!isNew) {
    if (efunc->etype != efunc_Method) return 1;
    previous = efunc->u.method;
  } else {
    efunc = ASC_NEW(struct ExternalFunc);
    asc_assert(efunc!=NULL);
    efunc->help = NULL;
    efunc->name = ASC_STRDUP(SCP(AddSymbol(name)));
  }
  efunc->etype = efunc_Method;
  efunc->n_inputs = n_args;
  efunc->n_outputs = 0;
  efunc->u.method.run = run;

  efunc->u.method.user_data = user_data;
  efunc->u.method.destroyfn = destroyfn;
  asc_assert(efunc->u.method.user_data==NULL || efunc->u.method.destroyfn!=NULL);

  const char *old_help = efunc->help;
  efunc->help = help ? ASC_STRDUP(help) : NULL;
  if (old_help) ascfree((char *)old_help);

  if (isNew) {
    (void)AddExternalFunc(efunc,1);
  } else if (previous.destroyfn && previous.user_data != user_data) {
    /* Publish the replacement before releasing the old callable. */
    previous.destroyfn(previous.user_data);
  }
  return 0;
}



ExtMethodRun *GetExtMethodRun(struct ExternalFunc *efunc){
  asc_assert(efunc!=NULL);
  asc_assert(efunc->etype == efunc_Method);
  return efunc->u.method.run;
}

void *GetExtMethodUserData(struct ExternalFunc *efunc){
  asc_assert(efunc!=NULL);
  asc_assert(efunc->etype == efunc_Method);
  return efunc->u.method.user_data;
}

/*------------------------------------------------------------------------------
  REGISTRATION AND LOOKUP FUNCTIONS
*/

void DestroyExternalFunc(struct ExternalFunc *efunc){
  struct ExternalFunc *tmp;
  if(efunc && efunc->etype != efunc_ERR){
    /*CONSOLE_DEBUG("DESTROYING EFUNC at %p",efunc);*/
    tmp = efunc;
    if (tmp->name ) ascfree((char *)(tmp->name)); /* we own the string */
    if (tmp->help) ascfree((char *)(tmp->help)); /* we own the string */
    tmp->name = NULL;
    tmp->help = NULL;
    /* might want to set null pointers here depending on etype. */
    if(efunc->etype == efunc_Method){
      if(efunc->u.method.destroyfn){
  		(*efunc->u.method.destroyfn)(efunc->u.method.user_data);
  		efunc->u.method.user_data = NULL;
      }
      asc_assert(efunc->u.method.user_data==NULL);
      /* if you allocate to user_data, you must provide a method for freeing it! */
    }
    tmp->etype = efunc_ERR;
    ascfree(tmp);
  }
}

CONST char *ExternalFuncName(CONST struct ExternalFunc *efunc){
  asc_assert(efunc!=NULL);
  return efunc->name;
}

unsigned long NumberInputArgs(CONST struct ExternalFunc *efunc){
  asc_assert(efunc!=NULL);
  return efunc->n_inputs;
}

unsigned long NumberOutputArgs(CONST struct ExternalFunc *efunc){
  asc_assert(efunc!=NULL);
  return efunc->n_outputs;
}

/*------------------------------------------------------------------------------
  EXTERNALFUNCLIBRARY TABLE-MANAGEMENT ROUTINES
*/

void InitExternalFuncLibrary(void)
{
  struct Table *result;
  result = CreateTable(EXTFUNCHASHSIZE); /* this isn't destroyed at end. fix.*/
  g_ExternalFuncLibrary = result;
}


int AddExternalFunc(struct ExternalFunc *efunc, int force){
  struct ExternalFunc *found, *tmp;
  char *name;

  asc_assert(efunc!=NULL);
  name = (char *)efunc->name;
  found = (struct ExternalFunc *)LookupTableData(g_ExternalFuncLibrary,name);
  if (found) {		/* function name already exists */
    if (force==0) {
      return 0;
    } else {		/* need to update information */
      tmp = (struct ExternalFunc *)RemoveTableData(g_ExternalFuncLibrary,name);
      DestroyExternalFunc(tmp);
      AddTableData(g_ExternalFuncLibrary,(void *)efunc,name);
      return 1;
    }
  }
  else{			/* need to add function to library */
    AddTableData(g_ExternalFuncLibrary,(void *)efunc,name);
    return 1;
  }
}


struct ExternalFunc *LookupExtFunc(CONST char *funcname)
{
  struct ExternalFunc *found;
  if (!funcname || !g_ExternalFuncLibrary) {
    return NULL;
  }
  found = (struct ExternalFunc *)
    LookupTableData(g_ExternalFuncLibrary,funcname);
  if (found) {
    /* CONSOLE_DEBUG("Found '%s' in ExternalFuncLibrary at %p",funcname,found); */
    return found;
  } else {
    return NULL; /* name not found */
  }
}

struct ExternalFunc *RemoveExternalFunc(char *funcname)
{
  struct ExternalFunc *found;
  if (!funcname) {
    return NULL;
  }
  found = (struct ExternalFunc *)
    RemoveTableData(g_ExternalFuncLibrary,funcname);
  return found;
}


static
void ExternalFuncDestroyFunc(void *efunc)
{
  struct ExternalFunc *local;
  local = (struct ExternalFunc *)efunc;
  if (local){
    DestroyExternalFunc(local);
  }
}

void DestroyExtFuncLibrary(void)
{
  struct Table *library = g_ExternalFuncLibrary;
  if (!library) return;
  /* A method destructor can run arbitrary Python finalizers. */
  g_ExternalFuncLibrary = NULL;
  TableApplyAll(library, (TableIteratorOne)ExternalFuncDestroyFunc);
  DestroyTable(library,0);
}

static
void PrintExtFuncLibraryFunc(void *efunc, void *fp)
{
  struct ExternalFunc *local_efunc = (struct ExternalFunc *)efunc;

  if (local_efunc!=NULL) {
    FPRINTF(fp,"%s\n",ExternalFuncName(local_efunc));
    if (local_efunc->help) {
      FPRINTF(fp,"%s\n",local_efunc->help);
    } else {
      FPRINTF(fp,"No help information available for this function\n");
    }
  }
}

void PrintExtFuncLibrary(FILE *fp){
  if(!fp){
    ERROR_REPORTER_HERE(ASC_PROG_ERR,"Invalid file handle in PrintExtFuncLibrary");
    return;
  }
  TableApplyAllTwo(g_ExternalFuncLibrary, PrintExtFuncLibraryFunc,
  	   (void *)fp);
}

static
void WriteExtFuncString(struct ExternalFunc  *efunc, Asc_DString *dsPtr)
{
  if (efunc!=NULL) {
    Asc_DStringAppend(dsPtr,"{{",2);
    Asc_DStringAppend(dsPtr,ExternalFuncName(efunc),-1);
    Asc_DStringAppend(dsPtr,"} {",3);
    if (efunc->help!=NULL) {
      Asc_DStringAppend(dsPtr,efunc->help,-1);
    } else {
      Asc_DStringAppend(dsPtr,"No help available.",18);
    }
    Asc_DStringAppend(dsPtr,"}} ",3);
  }
}

char *WriteExtFuncLibraryString(void)
{
  char *result;
  Asc_DString ds, *dsPtr;
  dsPtr = &ds;
  Asc_DStringInit(dsPtr);
  TableApplyAllTwo(g_ExternalFuncLibrary,(TableIteratorTwo)WriteExtFuncString,
  	   (void *) dsPtr);
  result = Asc_DStringResult(dsPtr);
  return result;
}

void
TraverseExtFuncLibrary(void (*func)(void *,void *), void *secondparam){
  TableApplyAllTwo(g_ExternalFuncLibrary, func, secondparam);
}
