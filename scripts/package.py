#!/usr/bin/env python3
"""Create a portable source archive, excluding dependencies and machine state."""
import gzip
import hashlib
import json
from pathlib import Path
import sys
import tarfile

ROOT = Path(__file__).resolve().parents[1]
epoch = json.loads((ROOT / "dependencies.lock.json").read_text())["source_date_epoch"]
names = ["README.md", "LICENSE", "LICENSES", "Makefile", "build.sh", ".gitignore", ".gitattributes",
         "requirements-build.txt", "dependencies.lock.json", "firmware", "scripts", "tests", "patches", "via", "docs",
         "updater", ".github"]
paths = []
for name in names:
    path = ROOT / name
    paths.extend(path.rglob("*") if path.is_dir() else [path])
destination = ROOT / "dist/k1max-ansi-rgb-source.tar.gz"
destination.parent.mkdir(exist_ok=True)
with destination.open("wb") as raw, gzip.GzipFile(filename="", mode="wb", fileobj=raw, mtime=epoch) as compressed:
    with tarfile.open(mode="w", fileobj=compressed) as archive:
        for path in sorted(paths):
            if not path.is_file() or "__pycache__" in path.parts or path.suffix == ".pyc": continue
            info = archive.gettarinfo(str(path), arcname="k1max-ansi-rgb/" + str(path.relative_to(ROOT)))
            info.uid = info.gid = 0
            info.uname = info.gname = ""
            info.mtime = epoch
            info.mode = 0o755 if path.name == "build.sh" else 0o644
            with path.open("rb") as source: archive.addfile(info, source)
destination.chmod(0o644)
checksums = destination.parent / "SHA256SUMS"
existing = checksums.read_text().splitlines() if checksums.exists() else []
manager = destination.parent / "K1MaxManager.exe"
existing = [line for line in existing if line.split()[-1] not in (destination.name, manager.name)]
if manager.is_file():
    existing.append(hashlib.sha256(manager.read_bytes()).hexdigest() + "  " + manager.name)
existing.append(hashlib.sha256(destination.read_bytes()).hexdigest() + "  " + destination.name)
sys.path.insert(0, str(ROOT / "scripts"))
import patch_radio  # noqa: E402
for artifact in sorted(destination.parent.glob(Path(patch_radio.OUTPUT_NAME).stem + ".*")):
    if artifact.suffix not in (".bin", ".json"): continue
    existing = [line for line in existing if line.split()[-1] != artifact.name]
    existing.append(hashlib.sha256(artifact.read_bytes()).hexdigest() + "  " + artifact.name)
checksums.write_text("\n".join(existing) + "\n")
print(destination)
