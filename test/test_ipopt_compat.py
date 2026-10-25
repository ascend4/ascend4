"""Check IPOPT callback types in C and C++, including the pre-3.14 ABI.

Run: python3 -m unittest discover -s test -p test_ipopt_compat.py
"""
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
HEADERS = (
    ROOT / "solvers/ipopt/ipopt_compat.h",
    ROOT / "models/johnpye/fprops/ipopt_compat.h",
)

CALLBACKS = """
static AscIpoptBool f(ipindex n, ipnumber *x, AscIpoptBool fresh,
                     ipnumber *value, UserDataPtr data){ return 1; }
static AscIpoptBool g(ipindex n, ipnumber *x, AscIpoptBool fresh,
                     ipindex m, ipnumber *value, UserDataPtr data){ return 1; }
static AscIpoptBool jac(ipindex n, ipnumber *x, AscIpoptBool fresh,
                       ipindex m, ipindex nnz, ipindex *rows, ipindex *cols,
                       ipnumber *values, UserDataPtr data){ return 1; }
static AscIpoptBool h(ipindex n, ipnumber *x, AscIpoptBool fresh,
                     ipnumber factor, ipindex m, ipnumber *lambda,
                     AscIpoptBool new_lambda, ipindex nnz, ipindex *rows,
                     ipindex *cols, ipnumber *values, UserDataPtr data){ return 1; }
Eval_F_CB check_f = f;
Eval_Grad_F_CB check_grad = f;
Eval_G_CB check_g = g;
Eval_Jac_G_CB check_jac = jac;
Eval_H_CB check_h = h;
"""


@unittest.skipUnless(shutil.which("cc") or shutil.which("c++"), "Requires a C/C++ compiler")
class IpoptCompatibility(unittest.TestCase):
    def compile_callbacks(self, flags):
        for compiler, suffix in (("cc", ".c"), ("c++", ".cpp")):
            if not shutil.which(compiler):
                continue
            for header in HEADERS:
                with self.subTest(compiler=compiler, header=header):
                    result = subprocess.run(
                        [compiler, "-x", "c++" if suffix == ".cpp" else "c",
                         "-fsyntax-only", "-Wall", "-Werror"] + flags + ["-"],
                        input='#include "' + str(header) + '"\n' + CALLBACKS,
                        text=True, capture_output=True,
                    )
                    self.assertEqual(result.returncode, 0, result.stderr)

    def fixture(self, version, number, index, boolean):
        # Independent API declarations ensure both return and argument types
        # match the library ABI, particularly int versus bool and wide indices.
        with tempfile.TemporaryDirectory(prefix="ascend-ipopt-compat-") as tmp:
            directory = Path(tmp)
            (directory / "IpoptConfig.h").write_text(version)
            (directory / "IpStdCInterface.h").write_text(
                '#include "IpoptConfig.h"\n' +
                "#include <stdbool.h>\n" +
                f"typedef double {number};\n" +
                f"typedef {index[1]} {index[0]};\n" +
                ("typedef int Bool;\n" if boolean == "Bool" else "") +
                "typedef void *UserDataPtr;\n" +
                f"typedef {boolean} (*Eval_F_CB)({index[0]}, {number} *, "
                f"{boolean}, {number} *, UserDataPtr);\n" +
                "typedef Eval_F_CB Eval_Grad_F_CB;\n" +
                f"typedef {boolean} (*Eval_G_CB)({index[0]}, {number} *, "
                f"{boolean}, {index[0]}, {number} *, UserDataPtr);\n" +
                f"typedef {boolean} (*Eval_Jac_G_CB)({index[0]}, {number} *, "
                f"{boolean}, {index[0]}, {index[0]}, {index[0]} *, "
                f"{index[0]} *, {number} *, UserDataPtr);\n" +
                f"typedef {boolean} (*Eval_H_CB)({index[0]}, {number} *, "
                f"{boolean}, {number}, {index[0]}, {number} *, {boolean}, "
                f"{index[0]}, {index[0]} *, {index[0]} *, {number} *, UserDataPtr);\n"
            )
            self.compile_callbacks(["-I" + tmp])

    def test_pre_314_callbacks(self):
        self.fixture("#define IPOPT_VERSION_MAJOR 3\n#define IPOPT_VERSION_MINOR 13\n",
                     "Number", ("Index", "int"), "Bool")

    def test_legacy_without_version_macros(self):
        self.fixture("", "Number", ("Index", "int"), "Bool")

    def test_modern_wide_indices_without_legacy_aliases(self):
        self.fixture("#define IPOPT_VERSION_MAJOR 3\n#define IPOPT_VERSION_MINOR 14\n",
                     "ipnumber", ("ipindex", "long long"), "bool")

    @unittest.skipUnless(shutil.which("pkg-config"), "Requires pkg-config")
    def test_installed_ipopt(self):
        result = subprocess.run(["pkg-config", "--cflags", "ipopt"],
                                text=True, capture_output=True)
        if result.returncode:
            self.skipTest("IPOPT is not installed")
        self.compile_callbacks(shlex.split(result.stdout))


if __name__ == "__main__":
    unittest.main()
