"""Exercise the probe destination guard under the build output directory."""

from contextlib import nullcontext
from pathlib import Path
import stat
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from probepath import check_output


class ProbePathTest(unittest.TestCase):
    def setUp(self):
        work = TemporaryDirectory(dir=OUT)
        self.addCleanup(work.cleanup)
        self.parent = Path(work.name)
        self.probe = self.parent / "probe"

    def test_missing_and_nested_ordinary_output(self):
        check_output(self.parent, self.probe)
        nested = self.probe / "vxd" / "nested"
        nested.mkdir(parents=True)
        (nested / "platvxd9x.obj").touch()
        check_output(self.parent, self.probe)

    def test_depth_two_file_symlink(self):
        obj = self.probe / "vxd" / "platvxd9x.obj"
        obj.parent.mkdir(parents=True)
        release = self.parent / "platvxd9x.obj"
        release.touch()
        try:
            obj.symlink_to(release)
        except (OSError, NotImplementedError):
            obj.touch()
            lstat = Path.lstat

            def with_reparse_point(path, *args, **kwargs):
                if path.parts == obj.parts:
                    return SimpleNamespace(
                        st_mode=stat.S_IFREG,
                        st_file_attributes=stat.FILE_ATTRIBUTE_REPARSE_POINT,
                    )
                return lstat(path, *args, **kwargs)

            reparse = patch.object(Path, "lstat", with_reparse_point)
        else:
            self.addCleanup(obj.unlink)
            reparse = nullcontext()
        with reparse, self.assertRaisesRegex(ValueError, r"reparse point at .*platvxd9x\.obj"):
            check_output(self.parent, self.probe)

    def test_nested_resolution_outside_probe(self):
        obj = self.probe / "vxd" / "nested" / "platvxd9x.obj"
        obj.parent.mkdir(parents=True)
        obj.touch()
        outside = self.parent / "platvxd9x.obj"
        outside.touch()
        resolve = Path.resolve

        def with_redirect(path, *args, **kwargs):
            if path.parts == obj.parts:
                return outside
            return resolve(path, *args, **kwargs)

        with patch.object(Path, "resolve", with_redirect):
            with self.assertRaisesRegex(ValueError, "resolves outside the probe directory"):
                check_output(self.parent, self.probe)

    def test_case_alias_or_distinct_siblings(self):
        self.probe.mkdir()
        upper = self.parent / "PROBE"
        if not upper.exists():
            upper.mkdir()
            with self.assertRaisesRegex(ValueError, "outside the expected probe output path"):
                check_output(self.parent, upper)
            check_output(self.parent, self.probe)
            return

        check_output(self.parent, upper)
        # Model two scandir entries on a filesystem that supports distinct case.
        with patch("probepath.os.scandir",
                   return_value=nullcontext([SimpleNamespace(name="probe"),
                                             SimpleNamespace(name="PROBE")])):
            with self.assertRaisesRegex(ValueError, "outside the expected probe output path"):
                check_output(self.parent, upper)


if __name__ == "__main__":
    OUT = Path(sys.argv.pop(1)).resolve(strict=True)
    unittest.main()
