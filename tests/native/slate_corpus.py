"""Run each Slate corpus test with its own verified inputs and fresh receipt."""

import argparse
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


TESTS = Path(__file__).resolve().parents[1]
TOOLS = TESTS.parent / "tools" / "qualification"


def generated(case, binary, work):
    assets = work / "assets"
    report = work / "replay.json"
    command = [sys.executable, TOOLS / "native_v10_corpus.py",
               "--manifest", TESTS / "native" / "corpus_v10_manifest.json",
               "--assets", assets, "--report", report]
    subprocess.run([*command, "--mode", "prepare"], check=True)
    if case == "corpus_integrity":
        return
    subprocess.run([binary, assets, report], check=True)
    if case == "corpus_reconcile":
        subprocess.run([*command, "--mode", "reconcile"], check=True)


def external(case, binary, work):
    source = TESTS / "external_source_corpus"
    assets = source / "documents"
    integrity = work / "integrity.json"
    args = ["--manifest", source / "manifest.json", "--assets", assets]
    subprocess.run([sys.executable, TOOLS / "external_pdf_corpus.py",
                    *args, "--report", integrity], check=True)
    if case == "external_integrity":
        return
    if case in ("opaque_gs", "external_clip_stroke"):
        subprocess.run([binary, assets], check=True)
        return
    report = work / "replay.json"
    subprocess.run([binary, assets, report], check=True)
    if case.endswith("_reconcile"):
        checker = ("native_v10_external_remaining.py" if case == "external_remaining_reconcile"
                   else "native_v10_external_reconcile.py")
        subprocess.run([sys.executable, TOOLS / checker, *args,
                        "--integrity", integrity, "--receipt", report], check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("case", choices=(
        "corpus_integrity", "corpus_replay", "corpus_reconcile", "external_integrity",
        "external_replay", "external_reconcile", "external_remaining",
        "external_remaining_reconcile", "external_clip_stroke", "opaque_gs"))
    parser.add_argument("binary", nargs="?", type=Path)
    args = parser.parse_args()
    if not args.case.endswith("_integrity") and args.binary is None:
        parser.error("a replay executable is required")
    # Slate supports independent filters but has no CTest-style setup fixtures.
    with TemporaryDirectory(dir=Path.cwd(), prefix="corpus-") as directory:
        run = generated if args.case.startswith("corpus_") else external
        run(args.case, args.binary, Path(directory))
