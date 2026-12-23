"""Match the Windows DLL's named and ordinal exports against the SDK manifest."""

import argparse
from collections import Counter
from pathlib import Path
import re
import subprocess


def verify_exports(expected, output):
    if (not expected or len(expected) != len(set(expected)) or
            not all(re.fullmatch(r"quantapdf_[A-Za-z0-9_]+", name) for name in expected)):
        raise ValueError("Invalid or duplicate SDK export in the manifest")

    # Count all export records, including those with an ordinal but no name.
    records = output.splitlines().count("Export {")
    names = re.findall(r"^[ \t]*Name:[ \t]+(\S+)[ \t]*$", output, re.MULTILINE)
    actual = Counter(names)
    if records != len(expected) or actual != Counter(expected):
        raise ValueError(
            f"Expected {len(expected)} exports, found {records} records and {len(names)} names. "
            f"Missing {sorted(set(expected) - actual.keys())}, "
            f"extra {sorted(actual.keys() - set(expected))}, "
            f"duplicates {sorted(k for k, count in actual.items() if count > 1)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("library", type=Path)
    args = parser.parse_args()
    expected = args.manifest.read_text(encoding="ascii").splitlines()
    output = subprocess.check_output(
        ["llvm-readobj", "--coff-exports", args.library], text=True, encoding="utf-8")
    verify_exports(expected, output)
    print(f"Verified {len(expected)} exports in {args.library}")


if __name__ == "__main__":
    main()
