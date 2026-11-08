#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-3.0-or-later
"""Cut the Portage distfile <pf>.tar.xz from `git archive HEAD`."""
import argparse
import hashlib
import pathlib
import re
import subprocess
import sys

root = pathlib.Path(__file__).resolve().parent.parent
match = re.search(r"project\(QindaArchive\s+VERSION\s+([0-9.]+)", (root / "CMakeLists.txt").read_text())
if not match:
    sys.exit("cannot read the version from CMakeLists.txt project()")
version = match.group(1)

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--revision", type=int, default=0, help="Portage revision (-rN) in the file name")
parser.add_argument("--output-dir", "-o", default=".", help="directory for the archive (default: current dir)")
args = parser.parse_args()
if args.revision < 0:
    parser.error("revision must be nonnegative")

package = f"qindaarchive-{version}"
filename = package + (f"-r{args.revision}" if args.revision else "") + ".tar.xz"
out_dir = pathlib.Path(args.output_dir).resolve()
out_dir.mkdir(parents=True, exist_ok=True)
destination = out_dir / filename
if destination.exists():
    sys.exit(f"refusing to overwrite {destination}: use a new --revision or another directory")

# git archive emits a tar stream with root "<package>/"; compress it with xz.
git = subprocess.Popen(["git", "-C", str(root), "archive", "--format=tar", f"--prefix={package}/", "HEAD"],
                       stdout=subprocess.PIPE)
with destination.open("wb") as out:
    xz = subprocess.Popen(["xz", "-T1", "-9e", "-c"], stdin=git.stdout, stdout=out)
    git.stdout.close()
    if xz.wait() != 0 or git.wait() != 0:
        destination.unlink(missing_ok=True)
        sys.exit("git archive or xz failed")

data = destination.read_bytes()
print(destination)
print(f"sha256 {hashlib.sha256(data).hexdigest()}")
print(f"size   {len(data)}")
