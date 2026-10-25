"""Check CMSlv test teardown after a fatal assertion.

Run after building test/test: python3 -m unittest discover -s test -p test_cmslv_cleanup.py
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(sys.platform.startswith("linux"), "Uses LD_PRELOAD fault injection")
class CmslvCleanup(unittest.TestCase):
    def run_tests(self, env=None):
        return subprocess.run(
            [str(ROOT / "a4"), "cutest", "solver_cmslv.linmassbal_ipopt",
             "solver_cmslv.reinitignore_ipopt"],
            cwd=ROOT, env=env, text=True, capture_output=True, timeout=60,
        )

    def test_fatal_assertion_does_not_abort_the_next_test(self):
        if not shutil.which("cc") or not (ROOT / "test/test").is_file():
            self.skipTest("Requires a C compiler and the built CUnit runner")
        if not all((ROOT / f"solvers/{name}/lib{name}_ascend.so").is_file()
                   for name in ("cmslv", "ipopt", "qrslv", "lrslv")):
            self.skipTest("Requires the CMSlv, IPOPT, QRSlv and LRSlv plugins")

        baseline = self.run_tests()
        baseline_output = baseline.stdout + baseline.stderr
        if "...skipped" in baseline_output:
            self.skipTest("The CMSlv IPOPT path is unavailable at runtime")
        self.assertEqual(baseline.returncode, 0, baseline_output)

        with tempfile.TemporaryDirectory(prefix="ascend-cmslv-cleanup-") as tmp:
            source = Path(tmp) / "fail_build.c"
            library = Path(tmp) / "fail_build.so"
            source.write_text('''
#include <dlfcn.h>
#include <ascend/system/system.h>

/* Fail after compiler initialization and model instantiation. CUnit's fatal
 * assertion must still release that state before it starts the next test. */
slv_system_t system_build(SlvBackendToken root){
    static int first = 1;
    if(first){
        first = 0;
        return NULL;
    }
    typedef slv_system_t (*BuildFn)(SlvBackendToken);
    BuildFn real_build = (BuildFn)dlsym(RTLD_NEXT, "system_build");
    return real_build(root);
}
''')
            compile_result = subprocess.run(
                ["cc", "-shared", "-fPIC", "-I" + str(ROOT), str(source),
                 "-o", str(library), "-ldl"], text=True, capture_output=True,
            )
            self.assertEqual(compile_result.returncode, 0, compile_result.stderr)
            env = dict(os.environ)
            env["LD_PRELOAD"] = str(library) + (
                ":" + env["LD_PRELOAD"] if env.get("LD_PRELOAD") else ""
            )
            result = self.run_tests(env)

        output = result.stdout + result.stderr
        self.assertEqual(result.returncode, 35, output)  # CUE_TEST_FAIL, not SIGABRT
        self.assertIn("sys != NULL", output)
        self.assertIn("Test: reinitignore_ipopt ...passed", output)
        self.assertIn("Current memory usage(byte allocated): 0", output)
        self.assertIn("Current number of blocks: 0", output)


if __name__ == "__main__":
    unittest.main()
