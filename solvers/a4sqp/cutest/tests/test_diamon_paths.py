"""Path boundaries shared by the offline DIAMON experiments."""
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from diamon_study import PowderFit, study_input, study_path
from experiments import diamon_trace


class StudyPathsTest(unittest.TestCase):
    def test_input_roots(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            sifs = root / "data"
            traces = root / "data-traces"
            sifs.mkdir()
            traces.mkdir()
            sif = sifs / "sample.SIF"
            trace = traces / "sample.log"
            sif.touch()
            trace.touch()
            with patch.dict(os.environ, MASTSIF=str(sifs), DIAMON_WORK_DIR=str(traces)):
                self.assertEqual(study_input(sif.name, "MASTSIF"), sif)
                self.assertEqual(study_input(trace, "DIAMON_WORK_DIR"), trace)
                with self.assertRaisesRegex(ValueError, "outside MASTSIF"):
                    PowderFit(Path("..") / traces.name / trace.name, False)
                with self.assertRaisesRegex(ValueError, "outside DIAMON_WORK_DIR"):
                    next(diamon_trace.run(None, sif))
                with self.assertRaisesRegex(ValueError, "outside DIAMON_WORK_DIR"):
                    study_path(sifs, "DIAMON_WORK_DIR")

    def test_symlink_target_is_checked(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            data = root / "data"
            data.mkdir()
            outside = root / "sample.SIF"
            outside.touch()
            link = data / "alias.SIF"
            try:
                link.symlink_to(outside)
            except OSError as exc:
                self.skipTest(f"cannot create symlinks: {exc}")
            with patch.dict(os.environ, MASTSIF=str(data)):
                with self.assertRaisesRegex(ValueError, "outside MASTSIF"):
                    study_input(link, "MASTSIF")


if __name__ == "__main__":
    unittest.main()
