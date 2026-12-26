# SPDX-License-Identifier: GPL-2.0-only
"""Enforce the DOS INIT break address budget from the F baseline."""

import argparse
from pathlib import Path
import struct
import sys

from isrchain import load_listing, require

BASELINE = Path(__file__).with_name("dosresident-baseline.txt")


def check_extent(image, labels, baseline, image_budget):
    require(len(image) <= image_budget,
            f"PLATDRV.SYS has {len(image)} bytes and exceeds the F image budget {image_budget}")
    end = labels["resident_end"]
    init = image[labels["do_init"]:labels["init_fail"]]
    # LES BX,[reqptr]; MOV WORD [ES:BX+0Eh],resident_end;
    # MOV WORD [ES:BX+10h],CS. This is the DOS INIT break address.
    head = b"\xc4\x1e" + struct.pack("<H", labels["reqptr"]) + b"\x26\xc7\x47\x0e"
    tail = b"\x26\x8c\x4f\x10"
    require(init.count(head) == 1, "missing unique DOS INIT break store")
    offset = init.index(head) + len(head)
    require(init[offset:offset + 2] == struct.pack("<H", end) and
            init[offset + 2:offset + 6] == tail, "INIT break differs from resident_end")
    require(0 < end <= baseline, f"resident_end {end} exceeds the F budget {baseline}")
    return end


def check_core_size(size, baseline):
    require(0 < size < baseline, f"PLATCORE.BIN has {size} bytes and must shrink from {baseline}")


def self_test():
    labels = {"resident_end": 256, "reqptr": 20, "do_init": 0, "init_fail": 14}
    image = bytes.fromhex("c4 1e 14 00 26 c7 47 0e 00 01 26 8c 4f 10")
    check_extent(image, labels, 256, 18240)
    for data, budget, expected in ((image, 255, "exceeds"),
                                   (image[:8] + b"\x01" + image[9:], 256, "differs"),
                                   (image.ljust(18241, b"\0"), 256, "image budget")):
        try:
            check_extent(data, labels, budget, 18240)
        except ValueError as error:
            require(expected in str(error), f"wrong mutation failure: {error}")
        else:
            raise ValueError("resident extent mutation escaped")
    check_core_size(255, 256)
    try:
        check_core_size(256, 256)
    except ValueError as error:
        require("must shrink" in str(error), f"wrong mutation failure: {error}")
    else:
        raise ValueError("unchanged core size escaped")
    print("DOS memory budget mutation tests passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, nargs="?")
    parser.add_argument("--core", type=Path)
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        self_test()
    baselines = dict(line.split() for line in BASELINE.read_text(encoding="ascii").splitlines())
    if args.image:
        image, labels, _ = load_listing(args.image)
        baseline = int(baselines["resident_end"])
        end = check_extent(image, labels, baseline, int(baselines["driver_bytes"]))
        print(f"DOS resident_end {end} bytes ({(end + 15) // 16} paragraphs), budget {baseline}")
    if args.core:
        check_core_size(args.core.stat().st_size, int(baselines["core_bytes"]))


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError) as error:
        sys.exit(f"DOS resident extent: {error}")
