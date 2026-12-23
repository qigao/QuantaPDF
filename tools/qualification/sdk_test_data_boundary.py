#!/usr/bin/env python3
"""Fail-closed, offline audit: licensed original-source PDFs remain test-only.

Inspect the staged SDK directory, including files absent from the package
metadata. Check the original TeXample PDF by content even if it was renamed.
"""
from __future__ import annotations

import argparse
import hashlib
from pathlib import Path
import stat
import sys

SOURCE_SHA256 = "f691ff46e64353ad285a5ddf24c82b956de67b5a6b3ed7d244167a301f36a284"
SOURCE_FILENAME = "texample.intersecting-rings-v1.pdf"
SOURCE_BYTES = 1396
MAX_ENTRIES = 16384
MAX_PDF_BYTES = 64 * 1024 * 1024
REQUIRED_NOTICE = (
    "Dominique Wuertz",
    "TeXample",
    "CC BY-SA 4.0",
    "https://creativecommons.org/licenses/by-sa/4.0/",
)


class SDKDataBoundaryError(ValueError):
    """The installed SDK cannot prove test-data and license isolation."""


def _reject(message: str) -> None:
    raise SDKDataBoundaryError(message)


def _file_sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        while True:
            chunk = stream.read(65536)
            if not chunk:
                break
            digest.update(chunk)
    return digest.hexdigest()


def _is_link(info) -> bool:
    # Directory junctions also redirect traversal on Windows.
    return stat.S_ISLNK(info.st_mode) or bool(
        sys.platform == "win32" and info.st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT)


def installed_files(prefix: Path):
    # Bound both directory traversal and the set of case-insensitive path names.
    pending = [prefix]
    seen = set()
    while pending:
        directory = pending.pop()
        for path in directory.iterdir():
            if len(seen) >= MAX_ENTRIES:
                _reject("installed tree exceeds the entry budget")
            relative = path.relative_to(prefix).as_posix()
            if any(ord(c) < 32 or ord(c) == 127 for c in relative):
                _reject("control-bearing installed path")
            normalized = relative.casefold()
            if normalized in seen:
                _reject("duplicate installed path: " + relative)
            seen.add(normalized)
            info = path.lstat()
            if _is_link(info):
                _reject("symlinked SDK entry: " + relative)
            if stat.S_ISDIR(info.st_mode):
                pending.append(path)
            elif stat.S_ISREG(info.st_mode):
                yield path, "/" + normalized, info.st_size
            else:
                _reject("unsupported SDK entry: " + relative)


def check_install_tree(prefix: Path) -> dict:
    if not prefix.is_dir() or _is_link(prefix.lstat()):
        _reject("SDK prefix missing or symlinked")
    notice_path = None
    license_path = None
    scanned_pdfs = 0
    entries = 0
    for path, normalized, size in installed_files(prefix):
        entries += 1
        if ("/external_source_corpus/" in normalized or
                normalized.endswith("/" + SOURCE_FILENAME) or
                normalized.endswith("/texample-cc-by-sa-4.0-notice.txt")):
            _reject("test-only licensed original leaked into installed SDK: " + str(path))

        if normalized.endswith("/quantapdf/third_party.md"):
            if notice_path is not None:
                _reject("duplicate SDK third-party notice")
            notice_path = path
        elif normalized.endswith("/quantapdf/license"):
            if license_path is not None:
                _reject("duplicate SDK project license")
            license_path = path

        # Check all installed files, regardless of suffix. Renaming the
        # unmodified PDF to .dat/.bin must not bypass the source exclusion.
        # Hash only files with the exact known size to keep this bounded.
        if normalized.endswith(".pdf"):
            if size > MAX_PDF_BYTES:
                _reject("installed PDF exceeds audit budget: " + str(path))
            scanned_pdfs += 1
        if size == SOURCE_BYTES:
            if _file_sha256(path) == SOURCE_SHA256:
                _reject("renamed original TeXample PDF installed in SDK: " + str(path))

    if notice_path is None or license_path is None:
        _reject("SDK lacks installed THIRD_PARTY.md or LICENSE")
    if notice_path.stat().st_size > 256 * 1024:
        _reject("SDK third-party notice too large")
    try:
        notice = notice_path.read_text(encoding="utf-8")
    except UnicodeError as exc:
        _reject(f"SDK third-party notice is not valid UTF-8: {exc}")
    for phrase in REQUIRED_NOTICE:
        if phrase not in notice:
            _reject("installed license notice lacks attribution: " + phrase)
    return {
        "result": "test_only_pdf_excluded",
        "installed_entries": entries,
        "pdf_entries_checked": scanned_pdfs,
        "third_party_notice": "verified",
        "source_pdf_installed": False,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("prefix", type=Path)
    args = parser.parse_args()
    try:
        result = check_install_tree(args.prefix)
    except (OSError, SDKDataBoundaryError) as exc:
        print("SDK source license boundary rejected: " + str(exc), file=sys.stderr)
        return 2
    print("[sdk-data-boundary] " + result["result"] +
          f" entries={result['installed_entries']}" +
          f" pdfs_scanned={result['pdf_entries_checked']}" +
          " THIRD_PARTY=verified source_pdf_installed=false")
    return 0


if __name__ == "__main__":
    sys.exit(main())
