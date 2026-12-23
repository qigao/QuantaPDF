"""Restore the native libraries using the same manifest and triplet as CI."""

import json
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def main(host):
    platforms = json.loads((ROOT / "slates/toolchains.json").read_text(encoding="utf-8"))["platforms"]
    candidate, = platforms[host]["toolchains"]
    triplet = candidate["vcpkgTriplet"]
    installed = ROOT / candidate["vcpkgRoot"]
    subprocess.run(["vcpkg", "install", "--triplet", triplet, "--host-triplet", triplet,
                    f"--x-install-root={installed}"],
                   cwd=ROOT, check=True)
    info = json.loads((installed / triplet / "share/qpdf/vcpkg.spdx.json").read_text(encoding="utf-8"))
    if not any(pkg["name"] == "qpdf" and pkg.get("versionInfo") == "12.4.0" for pkg in info["packages"]):
        sys.exit(f"Expected qpdf 12.4.0 in {installed / triplet}")
    for port in ("qpdf", "libjpeg-turbo", "zlib"):
        notice = installed / triplet / "share" / port / "copyright"
        if not notice.is_file():
            sys.exit(f"Missing notice: {notice}")


if __name__ == "__main__":
    main(sys.argv[1])
