# Python methods in ASCEND

Build `ascpy` and the `extpy` plugin together. [extpytest.a4c](extpytest.a4c)
and [extpytest.py](extpytest.py) show the two imports and the corresponding
`EXTERNAL` call.

Scripts run in the host interpreter. Each script gets its own globals,
including `ascpy`, `__file__` and `__name__ = "__main__"`. Import any helpers
you need explicitly. Earlier versions ran scripts in the application's
main namespace, so one script could accidentally replace another's globals.

- Call `extpy.registermethod(fn)` with a named callable accepting the model
  instance. ASCEND holds a reference until replacement or compiler teardown.
  The instance wrapper borrows the model. Use it only while the model exists.
- Call `extpy.getbrowser()` inside the method. It returns `None` in a
  standalone process. The GUI owns its browser. The registry uses a weak
  reference when possible. For objects without weak reference support,
  clear the strong reference with `ascpy.Registry().set("browser", None)`.
- `Library.clear()` clears models while the compiler and GUI stay alive.
  Loading a script again replaces methods of the same name.

## Teardown

Finish all calls and release model clients before `Asc_CompilerDestroy()`.
The compiler drops registered methods, detaches the Python module and then
closes the native import library. Python references retained by a host are
safe after that point. Old modules return `None` from `getbrowser()` and
reject new registrations. The Python-facing code lives in
[ascxx/extpy.i](../../../ascxx/extpy.i) so it survives plugin unload.

The plugin never finalises Python. A C application without an interpreter
starts one on first script import and reuses it across compiler sessions.
The Python runtime stays loaded for the process lifetime. A host that
manages interpreter shutdown should destroy ASCEND before finalising Python.
This interface assumes a single interpreter and serial ASCEND calls.

Run `./a4 pytest test/test_extpy.py pygtk/test/test_extpy_browser.py` for
the loader and GUI regressions. The native loader checks currently target
Linux.
