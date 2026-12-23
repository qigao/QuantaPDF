"""Offline unit tests for QuantaPDF's installed-SDK/source-data boundary."""
import hashlib
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools" / "qualification"))
from sdk_test_data_boundary import (  # noqa: E402
    SDKDataBoundaryError, SOURCE_SHA256, check_install_tree
)


class SDKTestDataBoundaryTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.installed = self.root / "prefix" / "share" / "quantapdf"
        self.installed.mkdir(parents=True)
        self.notice = self.installed / "THIRD_PARTY.md"
        self.notice.write_text(
            "Dominique Wuertz — TeXample CC BY-SA 4.0; "
            "https://creativecommons.org/licenses/by-sa/4.0/",
            encoding="utf-8",
        )
        self.license = self.installed / "LICENSE"
        self.license.write_text("QuantaPDF software license", encoding="utf-8")
        self.prefix = self.root / "prefix"

    def rejects(self, message):
        with self.assertRaisesRegex(SDKDataBoundaryError, message):
            check_install_tree(self.prefix)

    def test_only_legal_notices_install(self):
        result = check_install_tree(self.prefix)
        self.assertEqual(result["result"], "test_only_pdf_excluded")
        self.assertEqual(result["installed_entries"], 2)
        self.assertFalse(result["source_pdf_installed"])

    def test_source_filename_leak_rejected(self):
        source = self.installed / "texample.intersecting-rings-v1.pdf"
        source.parent.mkdir(parents=True, exist_ok=True)
        source.touch()
        self.rejects("test-only licensed original")

    def test_source_corpus_path_leak_rejected(self):
        source = self.installed / "tests" / "external_source_corpus" / "other.pdf"
        source.parent.mkdir(parents=True, exist_ok=True)
        source.touch()
        self.rejects("test-only licensed original")

    def test_renamed_real_original_pdf_is_rejected(self):
        original = Path(__file__).parent / "external_source_corpus" / "documents" / (
            "texample.intersecting-rings-v1.pdf"
        )
        data = original.read_bytes()
        self.assertEqual(hashlib.sha256(data).hexdigest(), SOURCE_SHA256)
        renamed = self.root / "prefix" / "share" / "quantapdf" / "renamed.pdf"
        renamed.write_bytes(data)
        self.rejects("renamed original")

    def test_renamed_original_with_non_pdf_extension_rejected(self):
        original = Path(__file__).parent / "external_source_corpus" / "documents" / (
            "texample.intersecting-rings-v1.pdf"
        )
        renamed = self.installed / "source-data.bin"
        renamed.write_bytes(original.read_bytes())
        self.rejects("renamed original")

    def test_non_pdf_file_with_same_length_does_not_false_positive(self):
        blob = self.installed / "ordinary.dat"
        blob.write_bytes(b"x" * 1396)
        check_install_tree(self.prefix)

    def test_an_unrelated_pdf_may_be_installed(self):
        unrelated = self.installed / "other.pdf"
        unrelated.write_bytes(b"%PDF-1.4\n%%EOF\n")
        result = check_install_tree(self.prefix)
        self.assertEqual(result["pdf_entries_checked"], 1)

    def test_missing_third_party_notice_rejected(self):
        self.notice.unlink()
        self.rejects("lacks installed THIRD_PARTY")

    def test_missing_author_attribution_rejected(self):
        self.notice.write_text("CC BY-SA 4.0", encoding="utf-8")
        self.rejects("lacks attribution")

    def test_missing_project_license_rejected(self):
        self.license.unlink()
        self.rejects("lacks installed THIRD_PARTY")

    def test_symlinked_directory_rejected(self):
        alias = self.installed / "alias"
        try:
            alias.symlink_to(self.root, target_is_directory=True)
        except (OSError, NotImplementedError):
            self.skipTest("symlink unavailable")
        self.rejects("symlinked")

    def test_duplicate_notice_rejected(self):
        other = self.prefix / "extra" / "quantapdf"
        other.mkdir(parents=True)
        (other / "THIRD_PARTY.md").write_bytes(self.notice.read_bytes())
        self.rejects("duplicate")

    def test_missing_prefix_rejected(self):
        with self.assertRaisesRegex(SDKDataBoundaryError, "missing"):
            check_install_tree(self.root / "absent")


if __name__ == "__main__":
    unittest.main()
