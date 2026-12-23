"""Offline checks for the Windows SDK export table comparison."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools" / "qualification"))
from check_exports import verify_exports


class ExportTableTests(unittest.TestCase):
    expected = ["quantapdf_open", "quantapdf_close"]
    opened = "Export {\n  Ordinal: 1\n  Name: quantapdf_open\n}\n"
    closed = "Export {\n  Ordinal: 2\n  Name: quantapdf_close\n}\n"

    def test_exact_names_in_either_order(self):
        verify_exports(self.expected, self.closed + self.opened)

    def test_extra_ordinal_only_record(self):
        with self.assertRaisesRegex(ValueError, "3 records"):
            verify_exports(self.expected, self.opened + self.closed + "Export {\n  Ordinal: 3\n}\n")

    def test_missing_duplicate_and_unexpected_names(self):
        for second in ("", self.opened, self.closed.replace("quantapdf_close", "other")):
            with self.subTest(second=second), self.assertRaisesRegex(ValueError, "quantapdf_close"):
                verify_exports(self.expected, self.opened + second)

    def test_invalid_manifest(self):
        for names in ([], ["other"], self.expected * 2):
            with self.subTest(names=names), self.assertRaisesRegex(ValueError, "manifest"):
                verify_exports(names, self.opened + self.closed)


if __name__ == "__main__":
    unittest.main()
