/*
 * Python may retain extpy and its methods after ASCEND unloads the IMPORT
 * plugin. Keep the Python interface here, in the Python-owned extension.
 */
%{
extern "C" {
#include <ascend/compiler/extfunc.h>
}

static int extpy_invoke(struct Instance *context, struct gl_list_t *, void *data){
	if(!Py_IsInitialized())return 1;
	PyGILState_STATE state = PyGILState_Ensure();
	void *previous = importhandler_getsharedpointer("context");
	importhandler_setsharedpointer("context",context);
	PyObject *callback = static_cast<PyObject *>(data);
	// A callback may replace its own registration or invoke another method.
	Py_INCREF(callback);
	PyObject *result = PyObject_CallObject(callback,NULL);
	importhandler_setsharedpointer("context",previous);
	int failed = result == NULL;
	if(failed){
		PyObject *type, *value, *trace;
		PyErr_Fetch(&type,&value,&trace);
		if(type)PyErr_NormalizeException(&type,&value,&trace);
		PyObject *message = value ? PyObject_Str(value) : NULL;
		const char *text = message ? PyUnicode_AsUTF8(message) : NULL;
		PyErr_Clear();
		ERROR_REPORTER_HERE(ASC_PROG_ERR,"Python method failed: %s",text ? text : "unknown error");
		if(type && value)PyErr_Display(type,value,trace);
		Py_XDECREF(message);
		Py_XDECREF(type);
		Py_XDECREF(value);
		Py_XDECREF(trace);
		PyErr_Clear();
	}
	Py_XDECREF(result);
	Py_DECREF(callback);
	PyGILState_Release(state);
	return failed;
}

static int extpy_release(void *data){
	if(Py_IsInitialized()){
		PyGILState_STATE state = PyGILState_Ensure();
		Py_DECREF(static_cast<PyObject *>(data));
		PyGILState_Release(state);
	}
	return 0;
}
%}

%inline %{
static int _register_extpy_method(const char *name, const char *doc, PyObject *pyfunc){
	Py_INCREF(pyfunc);
	int err = CreateUserFunctionMethod(name,extpy_invoke,1,doc,pyfunc,extpy_release);
	if(err)Py_DECREF(pyfunc);
	return err;
}
%}

%pythoncode %{
	import types as _types
	import weakref as _weakref

	class _ExtPy(_types.ModuleType):
		"""One IMPORT session. Python and the browser belong to the host."""
		_active = True

		def getbrowser(self):
			"""Return the host browser, or None if it is unavailable."""
			return Registry._browser() if self._active and Registry._browser else None

		def registermethod(self, fn):
			"""Register a callable for EXTERNAL method calls in ASCEND."""
			if not self._active:
				raise RuntimeError("ASCEND has unloaded extpy")
			if not callable(fn) or not isinstance(getattr(fn, "__name__", None), str):
				raise TypeError("expected a named callable")
			def invoke():
				return fn(Registry().getInstance("context"))
			if _register_extpy_method(fn.__name__, fn.__doc__ or "(no docstring provided)", invoke):
				raise RuntimeError("Unable to register ASCEND method " + fn.__name__)

		def _load(self, filename):
			# Preserve the script conventions without writing into the GUI's
			# __main__ or another script's global variables.
			import sys
			if "extpy" in sys.modules and sys.modules["extpy"] is not self:
				raise ImportError("Another module already owns the name 'extpy'")
			sys.modules["extpy"] = self
			namespace = dict(__name__="__main__", __file__=filename, ascpy=sys.modules[__name__])
			with open(filename, "rb") as source:
				code = compile(source.read(), filename, "exec")
			exec(code, namespace)

		def _detach(self):
			import sys
			self._active = False
			Registry._browser = None
			if sys.modules.get("extpy") is self:
				del sys.modules["extpy"]
%}
