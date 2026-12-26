"""Compile the public header fixtures with the installed test kits.

Set I2C_BASELINE to an unpacked baseline tree to compare native I2C objects.
"""

import os
from pathlib import Path
import re
import runpy
import shutil
import subprocess
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
INCLUDE = HERE.parent
PCI_DIR = INCLUDE.parent / "src/common/winusb9x"
I2C_PROVIDER_DIR = INCLUDE.parent / "src/common/i2c"
SCRATCH = Path("E:/rdc-usb-scratch")
KITS = SCRATCH / "kits"

# Add header-alone and offsetof fixtures here. Each gets its own object.
SOURCES = ["types_layout.c", "types_calls.c", "smb_layout.c"]
PCI_LINK = ["smb_core_first.c", "smb_public_first.c", "smb_pci_defs.c", "smb_pci_use.c"]
I2C_FLAT = ["i2c_shape_layout.c", "i2c_flat_layout.c", "i2c_logical_layout.c"]
I2C_NT = ["i2c_nt_layout.c", "i2c_logical_layout.c", "i2c_endpoint_layout.c"]
I2C_LOGICAL_CALLS = ["i2c_logical_calls.c", "i2c_logical_tables.c"]
I2C_RUNTIME = ["i2c_validate_test.c", "i2c_validate_other.c", "i2c_validate_tables.c",
               *I2C_LOGICAL_CALLS]
I2C_FORWARDS = {
    "FLAT_PATH": ("src/i2c/i2chid/i2cif.h", "include/i2c/9x/i2cif.h"),
    "BUS_PATH": ("src/i2c/i2chidnt/i2cbus.h", "include/i2c/nt/i2cbus.h"),
    "LEGACY_PATH": ("src/host/nt/i2cif.h", "include/i2c/nt/i2cif.h"),
    "WDM_PATH": ("src/host/nt/wdm/wdmi2c.h", "include/i2c/nt/wdmi2c.h"),
}
PCI_HIDDEN = {"smb_no_enable.c": "pci_enable", "smb_no_wr8.c": "pci_wr8"}


def run(command, cwd, env):
    if Path(command[0]).name.lower() == "wsl.exe":
        cwd = SCRATCH
        command = [command[0], "--cd", str(cwd), *command[1:]]
    return subprocess.run(command, cwd=cwd, env=env, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, errors="replace",
                          creationflags=subprocess.CREATE_NO_WINDOW, timeout=60)


def compile_sources(name, flags, output_flag, directory, env, sources=SOURCES,
                    source_dir=str(HERE) + os.sep):
    directory.mkdir(exist_ok=True)
    failed = 0
    for source in sources:
        obj = Path(source).with_suffix(".obj").name
        command = flags + output_flag(obj) + [source_dir + source]
        result = run(command, directory, env)
        hidden = PCI_HIDDEN.get(source)
        if hidden:
            ok = (result.returncode != 0 and not (directory / obj).exists() and
                  hidden in result.stdout)
        else:
            ok = result.returncode == 0 and (directory / obj).is_file()
        print(f"{'PASS' if ok else 'FAIL'} {name} {source} (exit {result.returncode})")
        if not ok:
            print(result.stdout.strip() or f"Expected object: {obj}")
            failed += 1
    return failed


def link_pci(name, result, directory):
    ok = result.returncode == 0 and (directory / "smb_pci.exe").is_file()
    print(f"{'PASS' if ok else 'FAIL'} {name} PCI link (exit {result.returncode})")
    if not ok:
        print(result.stdout.strip())
    return 0 if ok else 1


def trace_i2c(name, flags, output_flag, preprocess, define, directory, env, path):
    flags = flags + [define + path]
    old, canonical = I2C_FORWARDS[path]
    name += " " + old
    failed = compile_sources(name, flags, output_flag, directory, env, ["i2c_paths.c"])
    result = run(flags + [preprocess, str(HERE / "i2c_paths.c")], directory, env)
    paths = [line.strip() for line in result.stdout.splitlines()
             if line.lstrip().startswith("#") and any(part in line for part in
                                                     ("i2cif.h", "i2cbus.h", "wdmi2c.h"))]
    normalized = "\n".join(paths).replace("\\", "/")
    normalized = normalized.replace("//", "/").lower()
    ok = result.returncode == 0 and 0 <= normalized.find(old) < normalized.find(canonical)
    print(f"{'PASS' if ok else 'FAIL'} {name} include trace (exit {result.returncode})")
    print("\n".join(paths))
    if not ok:
        print(f"Expected {old} followed by {canonical}")
        if result.returncode:
            print(result.stdout[-2500:])
    return failed + (not ok)


def watcom(output, env):
    kit = Path(os.environ.get("WATCOM") or KITS / "watcom").absolute()
    bins = [kit / "binnt64", kit / "binnt"]
    compiler = next((path / "wcc386.exe" for path in bins
                     if (path / "wcc386.exe").is_file()), None)
    if compiler is None:
        print(f"SKIP Open Watcom (wcc386.exe absent under {kit})")
        return 0, 1
    env = dict(env, WATCOM=str(kit), INCLUDE=str(kit / "h"),
               PATH=os.pathsep.join([*map(str, bins), env["PATH"]]))
    flags = [str(compiler), "-zq", "-mf", "-wx", "-we", "-zp4",
             "-dTEST_CALL=__watcall", f"-i={INCLUDE}"]
    failed = 0
    for target, nt_call in [("windows", ""), ("nt", "__stdcall")]:
        opts = [f"-bt={target}", f"-dTEST_NT_CALL={nt_call}"]
        failed += compile_sources(f"Open Watcom x86 -bt={target}", flags + opts,
                                  lambda obj: ["-fo=" + obj],
                                  output / f"watcom-{target}", env)
    directory = output / "watcom-nt"
    sources = [source if source != "smb_pci_defs.c" else "smb_pci_io.c"
               for source in PCI_LINK]
    pci_flags = flags + ["-bt=nt", "-dPLAT_DOS_HOST_TEST", "-dTEST_PRODUCTION_PCI"]
    failures = compile_sources("Open Watcom x86 PCI", pci_flags,
                               lambda obj: ["-fo=" + obj], directory, env,
                               sources + list(PCI_HIDDEN))
    failures += compile_sources("Open Watcom x86 production PCI", pci_flags,
                                lambda obj: ["-fo=" + obj], directory, env,
                                ["pci.c"], str(PCI_DIR) + os.sep)
    if not failures:
        objects = [Path(source).with_suffix(".obj").name for source in sources] + ["pci.obj"]
        failures += link_pci("Open Watcom x86", run(
            [str(compiler.with_name("wcl386.exe")), "-q", "-bt=nt", "-fe=smb_pci.exe",
             *objects], directory, env), directory)
    if not failures:
        result = run([str(directory / "smb_pci.exe")], directory, env)
        print(f"{'FAIL' if result.returncode else 'PASS'} Open Watcom x86 production "
              f"PCI run (exit {result.returncode})")
        failures += bool(result.returncode)
    directory = output / "watcom-i2c"
    obj_flag = lambda obj: ["-fo=" + obj]
    flat_flags = flags + ["-bt=windows", "-ei", f"-i={INCLUDE.parent}"]
    failed += compile_sources("flat register I2C", flat_flags, obj_flag, directory, env, I2C_FLAT)
    failed += compile_sources("flat I2C provider", flat_flags, obj_flag, directory, env,
                              ["i2c_result.c"], str(I2C_PROVIDER_DIR) + os.sep)
    for order in ("shape", "ACPI_FIRST", "I2C_FIRST"):
        opts = [] if order == "shape" else ["-d" + order]
        failed += compile_sources("ACPI " + order, flat_flags + opts, obj_flag, directory,
                                  env, ["i2c_acpi_order.c"])
    failed += trace_i2c("flat I2C", flat_flags, obj_flag, "-pl", "-d",
                        directory, env, "FLAT_PATH")
    runtime_flags = flags + ["-bt=nt", f"-i={kit / 'h/nt'}"]
    runtime = compile_sources("I2C validator callers", runtime_flags, obj_flag, directory,
                              env, I2C_RUNTIME)
    runtime += compile_sources("I2C validators", runtime_flags, obj_flag, directory, env,
                               ["plat_i2c_validate.c"], str(INCLUDE) + os.sep)
    failed += compile_sources("flat I2C cdecl default", runtime_flags + ["-ecc"],
                              obj_flag, output / "watcom-i2c-cdecl", env,
                              ["i2c_validate_tables.c", "i2c_logical_tables.c"])
    if not runtime:
        objects = [Path(source).with_suffix(".obj").name
                   for source in I2C_RUNTIME + ["plat_i2c_validate.c"]]
        result = run([str(compiler.with_name("wcl386.exe")), "-q", "-bt=nt",
                      "-fe=i2c_validate.exe", *objects], directory, env)
        if result.returncode == 0:
            result = run([str(directory / "i2c_validate.exe")], directory, env)
        print(f"{'FAIL' if result.returncode else 'PASS'} I2C validator link/run "
              f"(exit {result.returncode})")
        if result.returncode:
            print(result.stdout.strip())
        runtime += bool(result.returncode)
    return failed + failures + runtime, 0


def run_nt_i2c(name, flags, linker, directory, env, baseline_table=None):
    sources = ["i2c_nt_calls.c", "i2c_nt_reply.c", *I2C_LOGICAL_CALLS]
    if baseline_table is None:
        sources.append("i2c_nt_tables.c")
    failures = compile_sources(name, flags, lambda obj: ["/Fo" + obj], directory, env,
                               sources)
    if failures:
        return failures
    objects = [Path(source).with_suffix(".obj").name for source in sources]
    if baseline_table is not None:
        objects.append(str(baseline_table))
    exe = directory / "i2c_calls.exe"
    result = run([str(linker), "/nologo", "/nodefaultlib", "/subsystem:console",
                  "/entry:i2c_entry", "/out:" + str(exe),
                  *objects],
                 directory, env)
    if result.returncode == 0:
        result = run([str(exe)], directory, env)
    print(f"{'FAIL' if result.returncode else 'PASS'} {name} cross-object calls "
          f"(exit {result.returncode})")
    if result.returncode:
        print(result.stdout.strip())
    return bool(result.returncode)


def check_stdcall(name, flags, directory, env):
    # The kit's INTERFACE callbacks follow /Gz. Only check public slots here.
    cdecl = [flag for flag in flags if flag != "/Gz"] + [
        "/Gd", "/DTEST_NATIVE_SLOTS_ONLY"
    ]
    return compile_sources(name + " cdecl default", cdecl, lambda obj: ["/Fo" + obj],
                           directory, env, ["i2c_nt_tables.c", "i2c_nt_signatures.c",
                                            "i2c_nt_reply.c", "i2c_logical_tables.c"])


def native_flags(root, compiler, directory, kit, ntddi, machine):
    if kit is None:
        build = runpy.run_path(str(root / "src/host/nt/build.py"))
        return [str(compiler), *build["flags"], *build["include_flags"](str(directory))]

    # Resolve <wdm.h> to the kit. The old headers also need the host include path.
    includes = [directory, kit / "inc/ddk", kit / "inc/api", kit / "inc/crt",
                root / "src/host/nt/wdm", root / "include", root / "src/host/nt",
                root / "src/common/winusbnt", root / "src/common/smbus",
                root / "src/pci/pcirelocnt", root / "src/smbus/smbtpnt", root / "src/i2c/i2chidnt"]
    return [str(compiler), "/nologo", "/c", "/TC", "/X", "/W3", "/WX", "/GS",
            "/Oxs", "/Gy", "/Zl", "/Zp8", "/DUSB_WDM=1", "/DDBG=0",
            "/DNTDDI_VERSION=" + ntddi, "/D_WIN32_WINNT=" + ntddi[:6],
            *machine, "/DPLAT_I2C_WDM", *["/I" + str(path) for path in includes]]


def compare_native(name, compiler, output, env, arch="legacy", kit=None, ntddi=None, machine=()):
    baseline = env.get("I2C_BASELINE")
    if not baseline:
        print(f"SKIP {name} baseline comparison (I2C_BASELINE unset)")
        return 0, 1

    linker = compiler.with_name("link.exe")
    obj_flag = lambda obj: ["/Fo" + obj]
    fixtures = ["i2c_nt_layout.c", "i2c_nt_tables.c"]
    if kit is not None:
        fixtures.append("i2c_wdm_layout.c")
    call = "" if arch == "amd64" else "__stdcall"
    failures = 0
    symbols = {}
    for side, root in (("baseline", Path(baseline).resolve()), ("current", INCLUDE.parent)):
        directory = output / f"native-{arch}-{side}"
        flags = native_flags(root, compiler, directory, kit, ntddi, machine)
        failures += compile_sources(name + " " + side, flags, obj_flag, directory, env,
                                    ["i2cif.c"], str(root / "src/host/nt") + os.sep)
        objects = ["i2cif.obj"]
        if side == "current":
            failures += compile_sources(name + " public client", flags, obj_flag, directory, env,
                                        ["i2copen.c"], str(INCLUDE / "i2c/nt") + os.sep)
            objects.append("i2copen.obj")
        result = run([str(linker), "/dump", "/symbols", *objects], directory, env)
        symbols[side] = set(re.findall(r"\bSECT\w+\s+.*?\bExternal\s+\|\s+(\S+)",
                                       result.stdout)) if result.returncode == 0 else set()
        if not symbols[side]:
            print(result.stdout.strip())
        fixture_flags = flags + ["/DTEST_CALL=" + call, "/DTEST_NT_CALL=" + call]
        if side == "baseline":
            baseline_table = directory / "i2c_nt_tables.obj"
            fixture_flags += ["/DBASELINE_I2C"]
        else:
            fixture_flags += ["/DPLAT_I2C_NATIVE_NT"]
        failures += compile_sources(name + " " + side + " production ABI", fixture_flags,
                                    obj_flag, directory, env, fixtures)
    added = {"_NtPlatI2cOpen@4", "_NtPlatI2cAcpiIdentity@12",
             "_NtPlatI2cAcpiNode@16"} if arch == "legacy" else set()
    # Provider-only dispatch and publication helpers are outside the client ABI.
    provider = {"_NtI2cLogicalInit@0", "_NtI2cInvalidate@0", "_NtI2cPublish@16",
                "_NtPlatI2cAcquire@8", "_NtI2cLogicalControl@4",
                "_NtI2cIdentityPublish@12", "_NtI2cAcpiControl@4", "_NtI2cProviderControl@4"}
    baseline_abi = symbols["baseline"] - provider
    current_abi = symbols["current"] - provider
    same = bool(baseline_abi) and (baseline_abi | added) == current_abi
    print(f"{'PASS' if same else 'FAIL'} {name} production i2cif symbols")
    for side, names in symbols.items():
        print(f"  {side}: {', '.join(sorted(names))}")
    failures += not same
    if not failures:
        if kit is not None:
            fixture_flags += ["/GS-"]
        failures += run_nt_i2c(name + " baseline table", fixture_flags, linker,
                               directory, env, baseline_table)
    return failures, 0


def msvc(output, env):
    kit = Path(os.environ.get("MSVC6DIR") or KITS / "MSVC600").absolute()
    ddk = Path(os.environ.get("NTDDKDIR") or KITS / "ntddk").absolute()
    vc98 = kit / "VC98"
    bin_dir = vc98 / "Bin"
    compiler = bin_dir / "CL.EXE"
    if not compiler.is_file():
        print(f"SKIP MSVC 6 (CL.EXE absent at {compiler})")
        return 0, 1
    env = dict(env, INCLUDE=os.pathsep.join(map(str, [ddk / "inc", ddk / "inc" / "ddk",
                                                      vc98 / "Include"])),
               PATH=os.pathsep.join(map(str, [bin_dir, kit / "Common/MSDev98/Bin",
                                               env["PATH"]])))
    # Use /Gd so the compiler default cannot mask a missing stdcall annotation.
    flags = [str(compiler), "/nologo", "/c", "/TC", "/W3", "/WX", "/Gd", "/Zp8",
             "/DTEST_CALL=__stdcall", "/DTEST_NT_CALL=__stdcall", "/I" + str(INCLUDE)]
    obj_flag = lambda obj: ["/Fo" + obj]
    failed = compile_sources("MSVC 6 x86", flags, obj_flag, output / "msvc", env)
    # usbos.h uses the native kernel build's default calling convention.
    native = [flag for flag in flags if flag != "/Gd"] + ["/Gz", "/D_X86_=1", "/Di386=1", "/DSTD_CALL"]
    for mode, defines in (("read", []), ("raw", ["/DPLAT_SMB_RAW_STAGING"])):
        failed += compile_sources("MSVC 6 NT native PCI " + mode, native + defines,
                                  obj_flag, output / ("msvc-" + mode), env,
                                  ["smb_native_nt.c"])
    directory = output / "msvc-i2c"
    native += ["/DPLAT_I2C_NATIVE_NT"]
    failed += compile_sources("legacy NT I2C", native, obj_flag, directory, env,
                              I2C_NT)
    failed += compile_sources("legacy NT public I2C client", native, obj_flag, directory, env,
                              ["i2copen.c"], str(INCLUDE / "i2c/nt") + os.sep)
    failed += compile_sources("legacy NT I2C provider", native, obj_flag, directory, env,
                              ["i2c_result.c"], str(I2C_PROVIDER_DIR) + os.sep)
    for path in ("BUS_PATH", "LEGACY_PATH"):
        failed += trace_i2c("legacy NT I2C", native + ["/I" + str(INCLUDE.parent)],
                            obj_flag, "/E", "/D", directory, env, path)
    failed += check_stdcall("legacy NT I2C", native, directory, env)
    failures, skipped = compare_native("legacy NT I2C", compiler, output, env)
    failed += failures
    failed += run_nt_i2c("legacy NT I2C", native, bin_dir / "link.exe", directory, env)
    return failed, skipped


def wdk(output, env):
    kit = Path(os.environ.get("WINDDK71DIR") or KITS / "WinDDK71").absolute()
    failed = skipped = 0
    for arch, machine, ntddi in (("x86", ["/Gz", "/D_X86_=1", "/Di386=1"], "0x05010000"),
                                 ("amd64", ["/D_AMD64_=1", "/DAMD64=1"], "0x05020000")):
        compiler = kit / "bin/x86" / arch / "cl.exe"
        if not compiler.is_file():
            print(f"SKIP WDK {arch} (compiler absent at {compiler})")
            skipped += 1
            continue
        flags = [str(compiler), "/nologo", "/c", "/TC", "/X", "/W3", "/WX", "/Zp8",
                 "/DUSB_WDM=1", "/DDBG=0", "/DPLAT_I2C_NATIVE_NT",
                 "/DNTDDI_VERSION=" + ntddi, "/D_WIN32_WINNT=" + ntddi[:6], *machine]
        flags += ["/I" + str(path) for path in
                  (INCLUDE, kit / "inc/ddk", kit / "inc/api", kit / "inc/crt")]
        directory = output / ("wdk-" + arch)
        failed += compile_sources("WDM " + arch, flags, lambda obj: ["/Fo" + obj],
                                  directory, env, I2C_NT + ["i2c_wdm_layout.c"])
        failed += compile_sources("WDM " + arch + " public I2C client", flags,
                                  lambda obj: ["/Fo" + obj], directory, env,
                                  ["i2copen.c"], str(INCLUDE / "i2c/nt") + os.sep)
        failed += compile_sources("WDM " + arch + " I2C provider", flags,
                                  lambda obj: ["/Fo" + obj], directory, env,
                                  ["i2c_result.c"], str(I2C_PROVIDER_DIR) + os.sep)
        call = "__stdcall" if arch == "x86" else ""
        flags += ["/DTEST_CALL=" + call, "/DTEST_NT_CALL=" + call]
        failed += trace_i2c("WDM " + arch, flags + ["/I" + str(INCLUDE.parent)],
                            lambda obj: ["/Fo" + obj], "/E", "/D", directory, env, "WDM_PATH")
        if arch == "x86":
            failed += check_stdcall("WDM " + arch, flags, directory, env)
        failures, skips = compare_native("WDM " + arch, compiler, output, env,
                                         arch, kit, ntddi, machine)
        failed += failures
        skipped += skips
        failed += run_nt_i2c("WDM " + arch, flags + ["/GS-"],
                             compiler.with_name("link.exe"), directory, env)
    return failed, skipped


def gcc(output, env):
    wsl = shutil.which("wsl.exe")
    if wsl is None:
        print("SKIP WSL GCC (wsl.exe absent)")
        return 0, 1
    command = [wsl, "--exec"]
    probe = run(command + ["sh", "-c", "command -v gcc || echo GCC_ABSENT"],
                output, env)
    message = probe.stdout.replace("\0", "").strip()
    if message == "GCC_ABSENT" or "WSL_E_DISTRO_NOT_FOUND" in message:
        print("SKIP WSL GCC (gcc or default WSL distribution absent)")
        return 0, 1
    if probe.returncode:
        print(f"FAIL WSL GCC discovery (exit {probe.returncode})\n{message}")
        return 1, 0

    # Translate sources using WSL so custom drive mount locations work too.
    paths = []
    for windows_path in (INCLUDE, output):
        path = run(command + ["wslpath", "-a", str(windows_path)], output, env)
        if path.returncode:
            print(f"FAIL WSL path conversion (exit {path.returncode})\n{path.stdout.strip()}")
            return 1, 0
        paths.append(path.stdout.strip())
    include, linux_output = paths
    flags = command + ["env", "LC_ALL=C", "TMPDIR=" + linux_output, "gcc", "-std=c89",
                       "-pedantic-errors", "-Wall", "-Wextra", "-Werror", "-c", "-I" + include]
    failed = compile_gcc("WSL GCC LP64", flags, include, linux_output,
                         output / "gcc64", env, ["-DTEST_CALL=", "-DTEST_NT_CALL="],
                         SOURCES + ["i2c_logical_layout.c"])

    directory = output / "gcc64"
    pci_flags = ["-DPLAT_DOS_HOST_TEST", "-Wno-long-long", "-Wno-variadic-macros",
                 "-fno-builtin"]
    failures = compile_gcc("WSL GCC LP64 PCI", flags, include, linux_output,
                           directory, env, pci_flags, PCI_LINK + list(PCI_HIDDEN))
    if not failures:
        linux_dir = f"{linux_output}/{directory.name}"
        objects = [f"{linux_dir}/{Path(source).with_suffix('.obj').name}"
                   for source in PCI_LINK]
        exe = f"{linux_dir}/smb_pci.exe"
        failures += link_pci("WSL GCC LP64", run(
            command + ["env", "TMPDIR=" + linux_output, "gcc", "-o", exe, *objects],
            output, env), directory)
        if not failures:
            result = run(command + [exe], output, env)
            print(f"{'FAIL' if result.returncode else 'PASS'} WSL GCC LP64 PCI run "
                  f"(exit {result.returncode})")
            failures += bool(result.returncode)
    failed += failures

    probe = run(flags + ["-m32", "-fsyntax-only", "-include", "limits.h",
                         "-x", "c", "/dev/null"], output, env)
    if probe.returncode:
        message = probe.stdout.strip()
        if (re.search(r"fatal error: [\w./-]+\.h: No such file or directory", message) or
                ("unrecognized command-line option" in message and "-m32" in message)):
            print(f"SKIP WSL GCC -m32 (32-bit target or headers absent)\n{message}")
            return failed, 1
        print(f"FAIL WSL GCC -m32 probe (exit {probe.returncode})\n{message}")
        return failed + 1, 0

    flags += ["-m32"]
    failed += compile_gcc("WSL GCC -m32", flags, include, linux_output, output / "gcc32", env,
                          ["-DTEST_CALL=", "-DTEST_NT_CALL="])
    flat = "__attribute__((__regparm__(3)))"
    nt = "__attribute__((__stdcall__))"
    failed += compile_gcc("WSL GCC -m32 overrides", flags, include, linux_output,
                          output / "gcc32-overrides", env,
                          [f"-DTEST_CALL={flat}", f"-DTEST_NT_CALL={nt}",
                           "-DPLAT_CALL=TEST_CALL", "-DPLAT_NT_CALL=TEST_NT_CALL"],
                          ["types_calls.c"])
    return failed, 0


def compile_gcc(name, flags, include, linux_output, directory, env, defines, sources=SOURCES):
    return compile_sources(name, flags + defines,
                           lambda obj: ["-o", f"{linux_output}/{directory.name}/{obj}"],
                           directory, env, sources, source_dir=f"{include}/test/")


def main():
    failed = skipped = 0
    with TemporaryDirectory(prefix="include-check-", dir=SCRATCH) as temporary:
        output = Path(temporary)
        env = dict(os.environ, TEMP=temporary, TMP=temporary, TMPDIR=temporary)
        for check in (watcom, msvc, wdk, gcc):
            try:
                failures, skips = check(output, env)
            except (OSError, subprocess.TimeoutExpired) as error:
                print(f"FAIL {check.__name__} ({error})")
                failed += 1
            else:
                failed += failures
                skipped += skips

    status = 1 if failed else 2 if skipped else 0
    print(f"Summary: {failed} failure(s), {skipped} skipped target(s), exit {status}")
    return status


if __name__ == "__main__":
    raise SystemExit(main())
