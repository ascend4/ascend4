"""Exercise the real IMPORT plugin in disposable compiler processes."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
PLUGIN = ROOT / 'models/johnpye/extpy/libextpy_ascend.so'


def run_child(*args):
    env = os.environ.copy()
    for key, paths in [('LD_LIBRARY_PATH', [ROOT]), ('PYTHONPATH', [ROOT/'ascxx', ROOT/'pygtk'])]:
        env[key] = os.pathsep.join([str(p) for p in paths] + [env.get(key, '')])
    env.update(ASCENDLIBRARY=str(ROOT/'models'), MALLOC_PERTURB_='91', PYTHONMALLOC='debug')
    subprocess.run(args, env=env, cwd=ROOT, check=True, timeout=60)


@unittest.skipUnless(sys.platform.startswith('linux') and PLUGIN.exists()
                     and (ROOT/'ascxx/_ascpy.so').exists(), 'requires Linux, ascpy and extpy')
class ExtPyLifetime(unittest.TestCase):
    def test_standalone(self):
        # No link to either libpython or extpy. Linking either can mask loader bugs.
        cc = shutil.which('cc')
        if not cc:
            self.skipTest('requires a C compiler')
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp)/'embed.c'
            source.write_text('''
#include <assert.h>
#include <ascend/general/platform.h>
#include <ascend/general/ascMalloc.h>
#include <ascend/utilities/ascEnvVar.h>
#include <ascend/compiler/ascCompiler.h>
#include <ascend/compiler/packages.h>
#include <ascend/compiler/extfunc.h>

int main(void){
    for(int i=0; i<3; ++i){
        assert(!Asc_CompilerInit(1));
        assert(!Asc_PutEnv("ASCENDLIBRARY=models"));
        assert(!package_load("johnpye/extpy/extpy",NULL));
        assert(!package_load("johnpye/extpy/extpytest",NULL));
        assert(LookupExtFunc("mypythonmethod"));
        Asc_CompilerDestroy();
        assert(ascmeminuse() == 0);
    }
    return 0;
}
''')
            exe = source.with_suffix('')
            subprocess.run([cc, '-I'+str(ROOT), str(source), '-L'+str(ROOT), '-lascend',
                            '-o', str(exe)], check=True)
            run_child(exe)

    def test_python_host(self):
        run_child(sys.executable, __file__, 'host')

    def test_method_context(self):
        run_child(sys.executable, __file__, 'methods')


def check_methods():
    import ascpy

    library = ascpy.Library()
    library.load('johnpye/extpy/extpytest.a4c')
    model_type = library.findType('extpytest')
    sim = model_type.getSimulation('extpytest', True)
    method = next(m for m in model_type.getMethods() if str(m.getName()) == 'pythonthing')
    assert float(sim.getModel().x_2) == 2
    import extpy
    registry = ascpy.Registry()
    calls = []

    def mypythonmethod(model):
        # Replace this registration while it is still in use, then recurse.
        def mypythonmethod(inner):
            assert inner.thisown and inner.isModel()
            calls.append('inner')

        extpy.registermethod(mypythonmethod)
        sim.run(method)
        assert registry.getInstance('context').isModel()
        assert registry.getSimulation('sim').getModel().isModel()
        calls.append('outer')

    extpy.registermethod(mypythonmethod)
    sim.run(method)
    assert calls == ['inner', 'outer']

    def failing(model):
        raise ValueError('expected callback failure')

    failing.__name__ = 'mypythonmethod'
    extpy.registermethod(failing)
    case = unittest.TestCase()
    with case.assertRaises(RuntimeError):
        sim.run(method)
    with case.assertRaises(RuntimeError):
        registry.getInstance('context')
    with case.assertRaises(RuntimeError):
        registry.getSimulation('sim')


def check_host():
    import ctypes
    import gc
    import weakref
    import ascpy

    # CDLL releases the GIL, as can a native caller.
    lib = ctypes.CDLL(str(ROOT/'libascend.so'))
    lib.Asc_CompilerDestroy.restype = None
    lib.package_load.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
    registry = ascpy.Registry()

    class Browser:
        pass

    previous = None
    for _ in range(2):
        assert lib.Asc_CompilerInit(1) == 0
        assert lib.Asc_PutEnv(b"ASCENDLIBRARY=models") == 0
        browser = Browser()
        registry.set('browser', browser)
        for _ in range(2):
            assert lib.package_load(b'johnpye/extpy/extpy', None) == 0
            assert lib.package_load(b'johnpye/extpy/extpytest', None) == 0
        import extpy
        assert extpy.getbrowser() is browser
        assert 'mypythonmethod' not in globals()
        if previous:
            assert previous is not extpy and previous.getbrowser() is None
        previous = extpy
        del browser
        assert extpy.getbrowser() is None
        browser = Browser()
        registry.set('browser', browser)
        assert extpy.getbrowser() is browser

        def register():
            def method(model):
                pass
            extpy.registermethod(method)
            return weakref.ref(method)

        first = register()
        last = register()
        gc.collect()
        assert first() is None and last() is not None
        old_register = extpy.registermethod
        assert str(PLUGIN) in Path('/proc/self/maps').read_text()
        lib.Asc_CompilerDestroy()
        gc.collect()
        assert str(PLUGIN) not in Path('/proc/self/maps').read_text()
        assert 'extpy' not in sys.modules and last() is None
        assert extpy.getbrowser() is None
        with unittest.TestCase().assertRaises(RuntimeError):
            old_register(register)


if __name__ == '__main__':
    if sys.argv[1:] == ['host']:
        check_host()
    elif sys.argv[1:] == ['methods']:
        check_methods()
    else:
        unittest.main()
