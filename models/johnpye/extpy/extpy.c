/*	ASCEND modelling environment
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
*//**
	@file
	Import handler to provide external python script functionality for ASCEND.
*//*
	by John Pye, Oct 2006
*/

#define PY_SSIZE_T_CLEAN
#include <Python.h>

#include <stdio.h>
#include <string.h>

#include <ascend/general/platform.h>
#include <ascend/utilities/error.h>
#include <ascend/utilities/ascDynaLoad.h>
#include <ascend/general/ospath.h>

#include <ascend/compiler/importhandler.h>

#if defined(_WIN32)
# include <windows.h>
#else
# include <dlfcn.h>
#endif

/* One owned reference for this ASCEND compiler session. All functions
   visible to scripts live in ascpy, so none point into this plugin after
   dlclose. Neither the interpreter nor the GUI belongs to the handler. */
static PyObject *session = NULL;

static char *extpy_filename(const char *partialname){
	if(!partialname)return NULL;
	char *name = ASC_NEW_ARRAY(char,strlen(partialname) + 4);
	strcpy(name,partialname);
	strcat(name,".py");
	return name;
}

/* A plain C host can load this plugin with RTLD_LOCAL. In that case
   _ascpy and other Python extensions need libpython's symbols made global.
   Keep one process-lifetime reference to the runtime we start, independent
   of the plugin. Never finalise a Python host or restart its interpreter. */
static int extpy_start_python(void){
	if(Py_IsInitialized())return 0;
#if defined(_WIN32)
	HMODULE runtime;
	if(!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
			(LPCSTR)Py_InitializeEx,&runtime))return 1;
#else
	Dl_info info;
	if(!dladdr((void *)Py_InitializeEx,&info) || !dlopen(info.dli_fname,RTLD_NOW | RTLD_GLOBAL)){
		return 1;
	}
#endif
	Py_InitializeEx(0);
	if(!Py_IsInitialized())return 1;
	PyEval_SaveThread();
	return 0;
}

/* Report exceptions without PyErr_Print's special handling of SystemExit,
   which would terminate the embedding application. */
static void extpy_error(const char *operation){
	PyObject *type, *value, *trace;
	PyErr_Fetch(&type,&value,&trace);
	ERROR_REPORTER_HERE(ASC_PROG_ERR,"extpy failed to %s",operation);
	if(type){
		PyErr_NormalizeException(&type,&value,&trace);
		PyErr_Display(type,value,trace);
	}
	Py_XDECREF(type);
	Py_XDECREF(value);
	Py_XDECREF(trace);
	PyErr_Clear();
}

static int extpy_import(const struct FilePath *fp, const char *initfunc, const char *partialpath){
	if(Asc_ProcessIsPrivileged()){
		ERROR_REPORTER_HERE(ASC_PROG_ERR,
			"Refusing to run external Python script '%s' while running with privileged or mismatched user/group IDs",
			partialpath);
		return 1;
	}
	if(extpy_start_python()){
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"Unable to initialise Python for extpy");
		return 1;
	}

	PyGILState_STATE state = PyGILState_Ensure();
	if(!session){
		PyObject *ascpy = PyImport_ImportModule("ascpy");
		if(ascpy){
			session = PyObject_CallMethod(ascpy,"_ExtPy","s","extpy");
			Py_DECREF(ascpy);
		}
	}
	char *name = ospath_str(fp);
	PyObject *result = session ? PyObject_CallMethod(session,"_load","s",name) : NULL;
	int failed = result == NULL;
	if(failed)extpy_error(name);
	Py_XDECREF(result);
	ASC_FREE(name);
	PyGILState_Release(state);
	return failed;
}

static int extpy_handler_destroy(struct ImportHandler *handler){
	if(session && Py_IsInitialized()){
		PyGILState_STATE state = PyGILState_Ensure();
		PyObject *result = PyObject_CallMethod(session,"_detach",NULL);
		if(!result)extpy_error("detach Python methods");
		Py_XDECREF(result);
		Py_CLEAR(session);
		PyGILState_Release(state);
	}
	session = NULL;
	return 0;
}

ASC_EXPORT int extpy_register(void){
	struct ImportHandler *handler = ASC_NEW_CLEAR(struct ImportHandler);
	handler->name = "extpy";
	handler->filenamefn = &extpy_filename;
	handler->importfn = &extpy_import;
	handler->unloadfn = NULL; /* no per-file resources */
	handler->destroyfn = &extpy_handler_destroy;
	int result = importhandler_add(handler);
	if(result)ASC_FREE(handler);
	return result;
}
