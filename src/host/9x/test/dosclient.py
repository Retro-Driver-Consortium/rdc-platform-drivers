# SPDX-License-Identifier: GPL-2.0-only
"""Verify that the preprocessed DOS I2C translation unit excludes the HID client."""

import argparse
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory

from ioscan import CORE_INCLUDES, SRC, c_code

SOURCE = SRC / "i2c/i2chid/i2c.c"
CLIENT = re.compile(r"\b(?:try_device|hid_cmd|read_input|reg_read|owner_report|struct\s+hi2c)\b")
GUARD = "#ifndef PLAT_NO_INTREE_I2C\nstatic void owner_report"


def preprocess(source, scratch):
    # Match the build.cmd flags for the DOS i2c.obj.
    flags = ["-q", "-bt=windows", "-mf", "-s", "-zl", "-ox", "-wx",
             "-we", "-zp4", "-ei", "-DPLAT_NO_INTREE_I2C"]
    output = scratch / (source.stem + ".i")
    with output.open("wb") as stream:
        subprocess.run(["wcc386", "-p", *flags, *(f"-I{p}" for p in CORE_INCLUDES),
                        str(source)], cwd=scratch, stdout=stream, check=True)
    return c_code(output.read_text(encoding="ascii"))


def check_client_free(source):
    if not re.search(r"\bi2c_start_owner\s*\(", source):
        raise ValueError("preprocessed DOS I2C source lacks i2c_start_owner")
    found = sorted(set(CLIENT.findall(source)))
    if found:
        raise ValueError("DOS I2C client code: " + ", ".join(found))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scratch", type=Path)
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    with TemporaryDirectory(prefix="dosclient-", dir=args.scratch.resolve()) as directory:
        scratch = Path(directory)
        check_client_free(preprocess(SOURCE, scratch))
        if args.self_test:
            source = SOURCE.read_text(encoding="ascii")
            if source.count(GUARD) != 1:
                raise ValueError("DOS I2C client mutation anchor missing or ambiguous")
            mutant = scratch / "i2c-mutant.c"
            mutant.write_text(source.replace(GUARD, "#if 1\nstatic void owner_report"),
                              encoding="ascii")
            try:
                check_client_free(preprocess(mutant, scratch))
            except ValueError as error:
                if not all(name in str(error) for name in ("owner_report", "read_input")):
                    raise
            else:
                raise ValueError("DOS I2C guard mutation escaped")
            print("DOS I2C guard mutation caught")
    print("DOS I2C preprocessed source excludes the HID client")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
