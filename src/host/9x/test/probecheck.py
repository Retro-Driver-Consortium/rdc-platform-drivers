# probecheck.py <image> <map> [--self-test]: both files must exclude the probe.
import re
import sys
from pathlib import Path

ENCODINGS = ("ascii", "utf-16le", "utf-16be")


def probe_markers():
    source = Path(__file__).resolve().parents[1] / "vxd" / "devnode_probe.c"
    # Keep the probe's definitions prefixed so suffixed Watcom symbols and
    # the source names can both be checked without matching generic names.
    symbols = set(re.findall(r"\b(?:devnode_probe_|probe_|PROBE_)\w+\b",
                             source.read_text(encoding="ascii")))
    return ("PLAT_TEST_DEVNODE_PROBE_MARKER", "devnode_probe.obj", "probe_synced", *sorted(symbols))


def matching_markers(data, markers):
    data = data.lower()
    for marker in markers:
        if any(marker.lower().encode(encoding) in data for encoding in ENCODINGS):
            yield marker


def self_test(markers):
    for encoding in ENCODINGS:
        if list(matching_markers("PLATI2C probe:".encode(encoding), markers)):
            raise ValueError(f"{encoding} generic release string rejected")
    mutations = 0
    for marker in markers:
        for encoding in ("ascii", "utf-16le", "utf-16be"):
            # Exercise mixed case, no BOM, and a marker at an odd byte offset.
            data = b"\xff" + marker.swapcase().encode(encoding) + b"\xff"
            if marker not in matching_markers(data, markers):
                raise ValueError(f"{encoding} mutation escaped for {marker}")
            mutations += 1
    print(f"Probe check: {mutations}/{mutations} ASCII and UTF-16 mutations caught")


def main(args):
    self_testing = args[-1:] == ["--self-test"]
    paths = args[:-1] if self_testing else args
    if len(paths) != 2:
        print("Probe check: supply both the VxD and its link map", file=sys.stderr)
        return 2
    try:
        markers = probe_markers()
        found = False
        for path in paths:
            for marker in matching_markers(Path(path).read_bytes(), markers):
                print(f"Probe check: {path} contains {marker}")
                found = True
        if self_testing:
            self_test(markers)
        return int(found)
    except (OSError, ValueError) as exc:
        print(f"Probe check: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
