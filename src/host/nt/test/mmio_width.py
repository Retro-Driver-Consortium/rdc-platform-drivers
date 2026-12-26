# SPDX-License-Identifier: GPL-2.0-only
"""Check legacy NT assembly listings for narrowed volatile register reads."""

import re
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory

import build as nt_build


NAME = "Legacy NT MMIO width"

SOURCE = re.compile(r"^; (\d+)\s*:\s?(.*)$")
PROCEDURE = re.compile(r"^(\S+)\s+(PROC|ENDP)\b")
NARROW = re.compile(r"\b(BYTE|WORD)\s+PTR\s+([^,;]+)", re.I)
STACK = re.compile(r"\b(?:esp|ebp)\b", re.I)


def volatile_pointer(types):
    return re.compile(r"\b(?=[\w\s]*\bvolatile\b[\w\s]*\*)"
                      r"(?:(?:const|volatile)\s+)*(?:" + types + r")"
                      r"(?:\s+(?:const|volatile))*\s*\*")


VOL32 = volatile_pointer(
    r"RDCU_U32|ULONG|LONG|u32|s32|DWORD|UINT32|INT32|uint32_t|int32_t|"
    r"(?:(?:un)?signed\s+)?(?:long(?:\s+int)?|int)|unsigned|signed")
VOL16 = volatile_pointer(
    r"RDCU_U16|USHORT|SHORT|u16|s16|WORD|UINT16|INT16|uint16_t|int16_t|"
    r"(?:(?:un)?signed\s+)?short(?:\s+int)?")


def listing_hits(listing):
    function = None
    source = []
    after_instruction = False
    for line in listing:
        marker = SOURCE.match(line)
        if marker:
            if after_instruction:
                source.clear()
            source.append(marker.groups())
            after_instruction = False
            continue
        procedure = PROCEDURE.match(line)
        if procedure:
            symbol, directive = procedure.groups()
            function = re.sub(r"^_|@\d+$", "", symbol) if directive == "PROC" else None
            if function is None:
                source.clear()
        if function and source and line.startswith("\t"):
            after_instruction = True
            operands = [width.upper() for width, address in NARROW.findall(line.split(";", 1)[0])
                        if not STACK.search(address)]
            if operands:
                expanded = " ".join(code.strip() for _, code in source)
                if VOL32.search(expanded) or ("BYTE" in operands and VOL16.search(expanded)):
                    lines = source[0][0]
                    if len(source) > 1:
                        lines += "-" + source[-1][0]
                    yield "%s preprocessed line %s: %s\n    %s" % (
                        function, lines, line.strip(), expanded)


def compile_error(phase, result):
    output = (result.stderr + result.stdout).splitlines()
    errors = [line for line in output if "error" in line.lower()]
    return "%s failed (exit %d): %s" % (phase, result.returncode, "\n".join(errors or output[-3:]))


def scan_source(source, directory, defines):
    env = nt_build.env()
    flags = nt_build.flags
    pp_flags = [flag for flag in flags if flag != "/c"]
    pp_flags += [*defines, *nt_build.include_flags(directory)]
    result = subprocess.run([nt_build.cl, "/EP", *pp_flags, source],
                            cwd=directory, env=env, capture_output=True, text=True)
    if result.returncode:
        return [compile_error("preprocessing", result)]

    # MSVC 6.0 stops emitting source markers past approximately line 32767.
    lines = [line for line in result.stdout.splitlines() if line.strip()]
    if not lines or len(lines) > 32767:
        return ["cannot reliably list %d preprocessed lines" % len(lines)]
    preprocessed = Path(directory, "scan.c")
    preprocessed.write_text("\n".join(lines) + "\n")
    assembly = preprocessed.with_suffix(".asm")
    assembly.unlink(missing_ok=True)
    cc_flags = [flag for flag in flags if not flag.startswith("-D")]
    result = subprocess.run([nt_build.cl, *cc_flags, "/Zd", "/FAs", preprocessed.name],
                            cwd=directory, env=env, capture_output=True, text=True)
    if result.returncode:
        return [compile_error("assembly compile", result)]
    with assembly.open(errors="replace") as listing:
        return list(listing_hits(listing))


def check(output_dir):
    if not Path(nt_build.cl).is_file():
        return False, "MSVC 6.0 compiler missing at " + nt_build.cl

    # Scan shared units once per set of image defines. Preprocess with the
    # same feature selection as the linked image before auditing its listing.
    scanned = set()
    problems = []
    with TemporaryDirectory(prefix="mmio-width-", dir=output_dir) as directory:
        for image in nt_build.IMAGES:
            nt_build.write_version_header(image, directory)
            defines = nt_build.image_defines(image.name)
            for folder, name in nt_build.image_sources(image):
                unit = (folder, name, defines)
                if unit in scanned:
                    continue
                scanned.add(unit)
                path = Path("src", folder, name)
                try:
                    hits = scan_source(Path(nt_build.root, path), directory, defines)
                except OSError as error:
                    hits = [str(error)]
                problems.extend("%s: %s" % (path.as_posix(), hit) for hit in hits)

    summary = "%d legacy compilation units" % len(scanned)
    if problems:
        return False, summary + "\n  " + "\n  ".join(problems)
    return True, summary
