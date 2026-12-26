"""Build and run the checked SMBus adapter against a fake grant owner."""
import os
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
SCRATCH = Path("E:/rdc-usb-scratch")
KITS = SCRATCH / "kits"
OUT = SCRATCH / "platbind2" / "F1-build"


def run(*args, env=None):
    args = [str(arg) for arg in args]
    print(subprocess.list2cmdline(args), flush=True)
    result = subprocess.run(args, cwd=OUT, env=env, timeout=60,
                            creationflags=subprocess.CREATE_NO_WINDOW,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, errors="replace")
    if result.stdout:
        print(result.stdout, end="", flush=True)
    print("exit", result.returncode, flush=True)
    return result.returncode


def run_tests(*command, env=None):
    if sys.argv[1:] == ["--review"]:
        failed = False
        for case in range(1, 11):
            print(f"Review case {case}", flush=True)
            failed |= bool(run(*command, case, env=env))
        return int(failed)
    return run(*command, env=env)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    os.chdir(OUT)
    env = dict(os.environ, TEMP=str(OUT), TMP=str(OUT))
    watcom = KITS / "watcom"
    binnt = watcom / "binnt64"
    wat = dict(env, WATCOM=str(watcom), INCLUDE=str(watcom / "h") + ";" + str(watcom / "h/nt"),
               PATH=str(binnt) + ";" + env["PATH"])
    adapter = HERE.parent / "plat_smb_bus.c"
    test = HERE / "tsmb.c"
    result = 0
    for src in (test, adapter):
        flags = ["-s", "-zl", "-ox"] if src == adapter else []
        result |= run(binnt / "wcc386.exe", "-bt=nt", "-mf", "-w4", "-we",
                      *flags, "-i=" + str(ROOT / "include"),
                      "-fo=" + src.stem + ".obj", src, env=wat)
    failed = bool(result)
    if not result:
        link = OUT / "tsmb.lnk"
        link.write_bytes(b"system nt\r\nname tsmb.exe\r\n"
                         b"file tsmb.obj,plat_smb_bus.obj\r\n")
        result = run(binnt / "wlink.exe", "@tsmb.lnk", env=wat)
        if not result:
            result = run_tests(OUT / "tsmb.exe", env=wat)
        failed |= bool(result)

    msvc = KITS / "MSVC600"
    vc = msvc / "VC98"
    nt = dict(env, PATH=str(vc / "Bin") + ";" +
              str(msvc / "Common/MSDev98/Bin") + ";" + env["PATH"],
              INCLUDE=str(KITS / "ntddk/inc") + ";" + str(vc / "Include"))
    failed |= bool(run(vc / "Bin/CL.EXE", "/nologo", "/c", "/TC", "/W4",
                       "/WX", "/Zl", "/Gz", "/Zp8", "/Oxs",
                       "/I" + str(ROOT / "include"),
                       "/Foadapter-msvc.obj", adapter, env=nt))

    def linux(path):
        return "/mnt/e" + path.as_posix()[2:]

    wsl = ["wsl", "--exec", "env", "TMPDIR=" + linux(OUT)]
    flags = ["-std=c89", "-pedantic", "-Wall", "-Wextra", "-Werror"]
    probe = OUT / "m32.c"
    probe.write_bytes(b"#include <stdio.h>\r\nint main(void) { return 0; }\r\n")
    for mode in ("-m64", "-m32"):
        if mode == "-m32" and run(*wsl, "gcc", mode, linux(probe),
                                  "-o", linux(OUT / "m32")):
            print("SKIP gcc -m32 (multilib probe failed)")
            continue
        exe = linux(OUT / ("tsmb" + mode))
        result = run(*wsl, "gcc", mode, "-pthread", *flags, "-I" + linux(ROOT / "include"),
                     linux(test), linux(adapter), "-o", exe)
        if not result:
            result = run_tests("wsl", "--exec", exe)
        failed |= bool(result)
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
