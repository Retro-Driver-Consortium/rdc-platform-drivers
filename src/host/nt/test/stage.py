# stage.py - lay the modules and host headers out under WINUSB's paths, as
# layout.txt maps them, checking each file's hash before it is copied.
#   python stage.py                  build out/host/nt/stage from layout.txt
#   python stage.py <snapshot-dir>   also check the unchanged files against the snapshot
import hashlib
import os
import shutil
import sys


def sha(b):
    return hashlib.sha256(b).hexdigest()


def to_lf(b):
    return b.replace(b"\r\n", b"\n")


def read(path):
    try:
        with open(path, "rb") as f:
            return f.read()
    except IOError as e:
        sys.exit("cannot read %s: %s" % (path, e))


here = os.path.dirname(os.path.abspath(__file__))          # .../src/host/nt/test
root = os.path.abspath(os.path.join(here, "..", "..", "..", ".."))
layout = os.path.join(here, "layout.txt")
stage = os.path.join(root, "out", "host", "nt", "stage")
snapshot = sys.argv[1] if len(sys.argv) > 1 else None

entries = []
destinations = set()
with open(layout, "r") as f:
    for n, line in enumerate(f, 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        if len(parts) < 3:
            sys.exit("layout.txt:%d: expected <repo path> <winusb path> <sha>" % n)
        destination = os.path.normpath(parts[1]).replace("\\", "/").lower()
        if destination in destinations:
            sys.exit("layout.txt:%d: duplicate destination %s" % (n, parts[1]))
        destinations.add(destination)
        entries.append((parts[0], parts[1], parts[2], len(parts) > 3))

fails = 0
for repo_path, win_path, want, changed in entries:
    got = sha(to_lf(read(os.path.join(root, repo_path))))
    if got != want:
        print("FAIL hash %s (layout.txt says %s, the file is %s)" % (repo_path, want, got))
        fails += 1
    if snapshot and not changed:
        snap_lf = sha(to_lf(read(os.path.join(snapshot, win_path))))
        if snap_lf != want:
            print("FAIL snapshot %s (layout.txt says %s, the snapshot is %s)" %
                  (win_path, want, snap_lf))
            fails += 1

if fails:
    sys.exit("%d hash check(s) failed" % fails)

# the tree is made afresh, so a file dropped from layout.txt cannot be found there
if os.path.isdir(stage):
    if os.path.realpath(stage) != os.path.abspath(stage):
        sys.exit("redirected NT stage: " + stage)
    shutil.rmtree(stage)
for repo_path, win_path, want, changed in entries:
    dst = os.path.join(stage, win_path)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    with open(dst, "wb") as f:
        f.write(to_lf(read(os.path.join(root, repo_path))))

print("staged %d files under %s" % (len(entries), stage))
