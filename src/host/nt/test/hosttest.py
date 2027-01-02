# hosttest.py - run the host tests, the header contract and the kernel
# compiles with MSVC 6.0 and the NT 4.0 DDK.
#   python hosttest.py
# The kit paths come from MSVC6DIR and NTDDKDIR, and without them from
# tools/msvc600 and tools/ntddk under the repository root.
import os
import re
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace

import pefile


here = os.path.dirname(os.path.abspath(__file__))          # .../src/host/nt/test
host_dir = os.path.dirname(here)
root = os.path.abspath(os.path.join(host_dir, "..", "..", ".."))
check = subprocess.run([sys.executable, os.path.join(here, "keylog_check.py")])

sys.path.insert(0, host_dir)
import build as nt_build
import build_wdm as wdm_build
import mmio_width
import smbaudit
import ident_stack

sys.path.insert(0, os.path.join(host_dir, "build"))
import pelayout

stage_py = os.path.join(here, "stage.py")
contract_c = os.path.join(here, "contract.c")

msvc6 = os.environ.get("MSVC6DIR") or os.path.join(root, "tools", "msvc600")
ntddk = os.environ.get("NTDDKDIR") or os.path.join(root, "tools", "ntddk")

vc98 = os.path.join(msvc6, "VC98")
cl = os.path.join(vc98, "Bin", "CL.EXE")
mspdb = os.path.join(msvc6, "Common", "MSDev98", "Bin")

stage_root = os.path.join(root, "out", "host", "nt", "stage", "src", "nt")
stage_src = os.path.join(stage_root, "src")
build_dir = os.path.join(root, "out", "host", "nt", "build")
public_include = ["-I", os.path.join(root, "include")]
i2c_harness = ["-DPLAT_I2C_NT_FIXTURE", "-DPLAT_NT_CALL="] + public_include

# each test: name -> sources under the staged src/nt tree (as the test heads name them),
# and the compiler options MSVC 6.0 needs for the test to build unedited:
# - taml and ti2cown use /TP for the harness. The harness NULL of usbos.h,
#   ((void *)0), does not convert to other pointer types in C++, so use 0.
#   The single-image check below compiles aml.c independently as C.
#   taml includes aml.c to check the private copy helper and supplies its own ACPI table access.
tests = [
    ("taml",    ["test/host/taml.c", "src/gpio.c"], ["/TP", "-DNULL=0"]),
    ("tamlreal", ["test/host/tamlreal.c"], ["/TP", "-DNULL=0"]),
    ("ti2cmap", ["test/host/ti2cmap.c", "src/i2c_result.c"], ["/WX"]),
    ("ti2cbus", ["test/host/ti2cbus.c", os.path.join(root, "include", "i2c", "nt", "i2copen.c")], ["/FIplatimg.h"]),
    ("tthc", ["test/host/tthc.c"], ["/WX"]),
    ("ti2cpm", ["test/host/i2c_test_power.c"], []),
    ("ti2cstart", ["test/host/i2c_test_start.c"], []),
    ("ti2cthc", ["test/host/ti2cthc.c"], []),
    ("ti2cown", ["test/host/ti2cown.c", "src/aml.c"], ["/TP", "-DNULL=0"]),
    ("ti2cown_identity", ["test/host/ti2cown.c", "src/aml.c"],
     ["/TP", "-DNULL=0", "-DPLAT_NT_ACPI_IDENTITY"]),
]

TEST_TIMEOUT = 120  # seconds per test executable

fails = int(check.returncode != 0)


def base_env():
    env = dict(os.environ)
    env["PATH"] = os.path.join(vc98, "Bin") + ";" + mspdb + ";" + env["PATH"]
    return env


def harness_env():
    env = base_env()
    env["INCLUDE"] = os.path.join(vc98, "Include")
    env["LIB"] = os.path.join(vc98, "Lib")
    return env


def kernel_env():
    env = base_env()
    env["INCLUDE"] = os.path.join(ntddk, "inc") + ";" + os.path.join(ntddk, "inc", "ddk") + ";" + os.path.join(vc98, "Include")
    env["LIB"] = os.path.join(ntddk, "libfre", "i386")
    return env


def run(cmd, env, cwd, timeout=None):
    return subprocess.run(cmd, env=env, cwd=cwd, capture_output=True, text=True, timeout=timeout)


def short(lines, kind):
    hits = [ln.strip() for ln in lines if kind in ln.lower()]
    if not hits:
        return ""
    s = hits[0]
    if len(hits) > 1:
        s += " (+%d more)" % (len(hits) - 1)
    return s


def step(name, ok, detail=""):
    global fails
    if not ok:
        fails += 1
    print("%-22s %s%s" % (name, "PASS" if ok else "FAIL", ("  " + detail) if detail else ""))


def run_test(name, exe, *args):
    try:
        r = run([exe, *args], os.environ, build_dir, timeout=TEST_TIMEOUT)
    except subprocess.TimeoutExpired:
        step("run " + name, False, "timed out after %d seconds" % TEST_TIMEOUT)
        return False
    out = r.stdout.splitlines()
    result = out[-1] if out else ""
    detail = result if r.returncode == 0 else "; ".join(ln for ln in out if ln.startswith("FAIL"))
    step("run " + name, r.returncode == 0, detail)
    return r.returncode == 0


if not os.path.isfile(cl):
    step(mmio_width.NAME, False, "MSVC 6.0 compiler missing at " + cl)
    sys.exit(1)


r = subprocess.run([sys.executable, stage_py])
step("stage", r.returncode == 0)
if r.returncode:
    sys.exit(r.returncode)

# Check literal configuration requests across the source tree against the
# registry table. Preserve strings while stripping C comments.
c_tokens = re.compile(r'''"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|//[^\n]*|/\*.*?\*/''', re.S)


def c_source(path):
    with open(path, encoding="ascii") as source:
        return c_tokens.sub(lambda m: " " if m[0].startswith("/") else m[0], source.read())


table = re.search(r"\bConfig\s*\[\s*\]\s*=\s*\{(.*?)\};",
                  c_source(os.path.join(host_dir, "ntos.c")), re.S)
entries = set(re.findall(r'\{\s*"([^"]+)"', table[1])) if table else set()
requested = set()
for directory, _, files in os.walk(os.path.join(root, "src")):
    for name in files:
        if name.endswith((".c", ".h", ".inc", ".cpp")):
            requested.update(re.findall(r'\bOsGetConfig\s*\(\s*"([^"]+)"',
                                        c_source(os.path.join(directory, name))))
missing = sorted(requested - entries)
step("NT config names", bool(table) and not missing, ", ".join(missing))

with open(os.path.join(stage_src, "dwi2cids.h"), encoding="ascii") as source:
    dw_matches = source.read()
with open(os.path.join(stage_src, "lpssids.h"), encoding="ascii") as source:
    dw_pci = re.findall(r"^DW_PCI\(([A-F0-9]{4}),", source.read(), re.M)
dw_pci += re.findall(r"^DW_OLD\(([A-F0-9]{4})\)", dw_matches, re.M)
dw_acpi = re.findall(r"^DW_ACPI\(([A-Z0-9]+),", dw_matches, re.M)
dw_ids = {"ACPI\\" + value for value in dw_acpi}
dw_ids.update(r"PCI\VEN_8086&DEV_" + value for value in dw_pci)
thc_ids = {r"PCI\VEN_8086&DEV_" + value for value in re.findall(r"^THC_PCI\(([A-F0-9]{4})\)", dw_matches, re.M)}
for name, expected in (("PLATI2C", dw_ids),):
    with open(os.path.join(host_dir, "inf", name + ".INF"), "rb") as source:
        inf = source.read()
    models = re.findall(r"^\[PLAT(?:\.NTamd64)?\]\n([^[]+)", inf.decode("ascii").replace("\r\n", "\n"), re.M)
    # the Touch Host Controller ids stand in the amd64 models alone
    correct = len(models) == 2 and len(thc_ids) == 10 and all(
        sorted(re.findall("^%Device.Desc%=Install,(.+)$", section, re.M)) == sorted(ids)
        for section, ids in zip(models, (expected, expected | thc_ids))
    )
    step(name + " INF IDs", correct and b"DriverVer=@DRIVER_VER@\r\n" in inf and
         b"\n" not in inf.replace(b"\r\n", b""))

# 2. build and run each host test (console program, warnings allowed and listed)
os.makedirs(build_dir, exist_ok=True)
with TemporaryDirectory(dir=build_dir) as temp:
    output = Path(temp)
    retired = (
        "platsd.sys", "PLATSD.INF", "nt4/platsd.sys", "nt4/platsd.map",
        "nt4/obj/platsd/img_sd.obj", "test-reset/platsd-testreset.sys",
        "test-reset/obj/platsd/img_sd.obj", "wdm/x86/platsd/PLATSD.INF",
        "wdm/amd64/platsd/platsd.sys",
        "platps2.sys", "nt4/platsmb.sys", "nt4/plathidi.map",
        "nt4/obj/platps2/object.obj", "nt4/obj/plathidi/object.obj",
        "wdm/x86/platsmb/package.inf", "wdm/amd64/plathidi/image.sys",
    )
    current = ("nt4/plati2c.sys", "nt4/obj/platnt/img_all.obj",
               "wdm/x86/plati2c/PLATI2C.INF", "wdm/amd64/plati2c/plati2c.sys")
    for name in retired + current:
        path = output / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"fixture")
    nt_build.remove_retired_outputs(output)
    nt_build.remove_retired_outputs(output)
    step("retired build outputs",
         all(not (output / name).exists() for name in retired + nt_build.RETIRED_DIRS)
         and all((output / name).read_bytes() == b"fixture" for name in current))
    mapfile = output / "incomplete.map"
    for image, common, libraries, required in [
        *((image, nt_build.COMMON_MODULES, nt_build.LINK_LIBRARIES, None)
          for image in nt_build.IMAGES),
        *((image, nt_build.COMMON_MODULES | wdm_build.WDM_COMMON, wdm_build.WDM_LIBRARIES,
           wdm_build.WDM_I2C_OBJECTS)
          for image in wdm_build.IMAGES),
    ]:
        missing = "platutil.obj" if image.function == "rel" else "i2cctrl.obj"
        objects = {Path(name).stem + ".obj" for _, name in nt_build.image_sources(image)}
        mapfile.write_text("".join(f" 0001:{i:08x} _test{i} 0040{i:04x} f {obj}\n"
                                  for i, obj in enumerate(sorted(objects - {missing}))),
                           encoding="ascii")
        error = ""
        try:
            nt_build.scan_map(mapfile, image, common, libraries, required)
        except SystemExit as exc:
            error = str(exc)
        kind = " WDM" if required is not None else ""
        step("incomplete map " + image.name + kind,
             error == f"map scan: missing modules in {image.name}: {missing}", error)

for name, srcs, opts in tests:
    exe = os.path.join(build_dir, name + ".exe")
    sources = [os.path.join(stage_root, s) for s in srcs]
    link = []
    if name == "ti2cown_identity":
        identity_dir = os.path.join(root, "src", "common", "acpiident")
        adapter = os.path.join(build_dir, "nt-ident-host.obj")
        r = run([cl, "/nologo", "/c", "/TC", *public_include,
                 "-I", os.path.join(identity_dir, "test"),
                 "-DAcpiIdentityTable=IdentTestTable", "-DAcpiDsdt=IdentTestDsdt",
                 "-DAcpiTableFlags=IdentTestTableFlags",
                 os.path.join(identity_dir, "nt_ident.c"), "/Fo" + adapter],
                harness_env(), build_dir)
        step("build NT identity adapter", r.returncode == 0,
             short((r.stdout + r.stderr).splitlines(), "error"))
        if r.returncode != 0:
            continue
        opts += ["-I", identity_dir]
        link = ["/link", adapter]
    cmd = [cl, "/nologo", "/W3", "-DUSB_HARNESS", *i2c_harness,
           *opts, "-I", stage_src, *sources, "/Fe" + exe, *link]
    r = run(cmd, harness_env(), build_dir)
    lines = (r.stdout + r.stderr).splitlines()
    ok = r.returncode == 0 and os.path.exists(exe)
    if ok:
        detail = short(lines, "warning")
        step("build " + name, True, detail)
    else:
        err = short(lines, "error")
        warn = short(lines, "warning")
        detail = "; ".join(x for x in [err, warn] if x)
        step("build " + name, False, detail)
        step("run " + name, False, "not built")
        continue
    passed = run_test(name, exe, "identity") if name == "ti2cown_identity" else run_test(name, exe)
    if name == "ti2cown_identity":
        for mode in ("identity-init", "evaluated-route", "unheld-route", "descriptor-route", "two-routes", "namespace-room", "namespace-full"):
            passed = run_test(name + " " + mode, exe, mode) and passed
    if name == "ti2cown":
        run_test("ti2cown policy", exe, "policy")
        run_test("ti2cown p2sb", exe, "p2sb")

kernel_flags = ["/nologo", "/c", "/W3", "/WX", "/Gz", "/Zp8",
                "-D_X86_=1", "-Di386=1", "-DSTD_CALL", "-DCONDITION_HANDLING=1",
                "-DNT_UP=1", "-DNT_INST=0", "-DWIN32=100", "-D_NT1X_=100",
                "-DWINNT=1", "-D_WIN32_WINNT=0x0400", "-DWIN32_LEAN_AND_MEAN=1",
                "-DDBG=0", "-DFPO=1"]
# Run entry, provider and shared dispatch code with fake kernel calls.
# The DDK's loader declarations let the tests supply local kernel routines.
# Drop unused functions so the fixture only has to supply the APIs it calls.
nt_build.write_version_header(nt_build.IMAGES[0], build_dir)
for name, source, opts in (
    ("tsmblegacy", "tsmblegacy.c", ["-DPLAT_SMB_LEGACY", "-DPLAT_SMB_ONLY"]),
    ("tsmbclose", "tsmbclose.c", ["-DPLAT_SMB_WDM", "-DPLAT_SMB_BOUND"]),
    ("ti2cprovider", "ti2cprovider.c", ["-DPLAT_NT_ACPI_IDENTITY", "-DTEST_CALL=__stdcall"]),
    ("tentry", "tentry.c", []),
    ("trefdriver", "trefdriver.c", ["-DUSB_WDM", "-D_NTSYSTEM_", "-DTEST_NT_REF_DRIVER",
                                     "-I", host_dir]),
    ("twdm", "twdm.c", ["-DUSB_WDM", "-DPLAT_NT_ACPI_IDENTITY", "-I", stage_src, "-I", os.path.join(stage_src, "wdm")]),
    ("twdm_thc", "twdm.c", ["-DUSB_WDM", "-DPLAT_NT_ACPI_IDENTITY", "-DPLAT_THC", "-I", stage_src,
                            "-I", os.path.join(stage_src, "wdm")]),
    ("twdm_late", "twdm.c", ["-DUSB_WDM", "-DPLAT_NT_ACPI_IDENTITY", "-DPLAT_HIDI_WDM", "-I", stage_src,
                             "-I", os.path.join(stage_src, "wdm")]),
    ("tentry_null", "tentry.c", ["-DTEST_NULL_POLL"]),
    ("tentry_mixed", "tentry.c", ["-DTEST_MIXED_IMAGE"]),
    ("tboot_rel", "tbootimg.c", []),
):
    exe = os.path.join(build_dir, name + ".exe")
    flags = [flag for flag in kernel_flags if flag != "/c"]
    opts = opts + public_include
    if source == "tentry.c":
        opts += ["-DPLAT_NT_ACPI_IDENTITY"]
    env = kernel_env()
    env["LIB"] = os.path.join(vc98, "Lib")
    if name in ("twdm", "twdm_thc", "twdm_late", "tboot_rel"):
        image_name = "platrel" if name == "tboot_rel" else "plati2c"
        image = next(image for image in nt_build.IMAGES if image.name == image_name)
        version_dir = os.path.join(build_dir, name)
        os.makedirs(version_dir, exist_ok=True)
        nt_build.write_version_header(image, version_dir)
        opts += ["-I", version_dir]
    sources = [os.path.join(here, source)]
    if name == "tsmblegacy":
        opts += nt_build.include_flags(build_dir)
        smb_output = Path(build_dir, "smb-legacy")
        smb_output.mkdir(exist_ok=True)
        sources = [Path(sources[0]), Path(host_dir, "platclaim.c"),
                   Path(root, "src", "common", "smbus", "plat_smb_bus.c")]
        smb_objects = [smb_output / (source.stem + ".obj") for source in sources]
        for source, obj in zip(sources, smb_objects):
            result = run([cl] + kernel_flags + ["/Gy", "-D_BLDR_"] + opts +
                         [str(source), "/Fo" + str(obj)], env, build_dir)
            ok = result.returncode == 0
            step("build " + obj.stem + " legacy SMBus", ok,
                 short((result.stdout + result.stderr).splitlines(), "error"))
            if not ok:
                obj.unlink(missing_ok=True)
        sources = [str(obj) for obj in smb_objects]
    elif name == "tsmbclose":
        opts += ["-I", os.path.join(root, "src", "common", "smbus")]
        sources.append(os.path.join(root, "src", "common", "smbus", "plat_smb_bus.c"))
    elif name == "ti2cprovider":
        opts += nt_build.include_flags(build_dir) + ["-I", stage_src]
        sources.append(os.path.join(root, "include", "test", "i2c_logical_tables.c"))
    elif name == "trefdriver":
        sources = [os.path.join(stage_root, "test", "host", source), os.path.join(host_dir, "ntos.c")]
    elif name not in ("twdm", "twdm_thc", "twdm_late"):
        opts += ["/Fo" + os.path.join(build_dir, name + ".obj")]
    if name in ("twdm", "twdm_thc", "twdm_late"):
        # The legacy kit fixture already includes ntddk.h via ntdrv.h.
        opts += ["-DPLAT_I2C_NT_FIXTURE"] + nt_build.include_flags(build_dir)
        for module in ("platclaim", "gpio"):
            obj = os.path.join(build_dir, module + "-wdm-test.obj")
            result = run([cl] + kernel_flags + ["/Gy", "-D_BLDR_", "-DUSB_WDM", "-DPLAT_I2C_WDM",
                         *public_include, "-DPLAT_I2C_NT_FIXTURE", "-I", host_dir, "-I", stage_src,
                         os.path.join(stage_src, module + ".c"), "/Fo" + obj],
                         env, build_dir)
            step("build " + module + " WDM", result.returncode == 0,
                 short((result.stdout + result.stderr).splitlines(), "error"))
            sources.append(obj)
    cmd = [cl] + flags + ["/Gy", "-D_BLDR_"] + opts + sources + [
        "/Fe" + exe, "/link", "/OPT:REF",
    ]
    if name == "tsmblegacy":
        smb_map = smb_output / "tsmblegacy.map"
        cmd.append("/MAP:" + str(smb_map))
    r = run(cmd, env, build_dir)
    ok = r.returncode == 0 and os.path.exists(exe)
    step("build " + name, ok, short((r.stdout + r.stderr).splitlines(), "error") or
         short((r.stdout + r.stderr).splitlines(), "warning"))
    if ok:
        run_test(name, exe)
        if name == "tsmblegacy":
            for device in ("2413", "2423", "2443", "2483", "piix4", "fch",
                           "latch", "aux", "rollback", "pm-disabled", "pm-lost",
                           "clock", "late", "kill", "held"):
                run_test(name + " " + device, exe, device)

r = run([cl] + kernel_flags + public_include + ["-I", stage_src, contract_c, "/Fo" + os.path.join(build_dir, "contract_kernel.obj")],
        kernel_env(), build_dir)
step("contract kernel", r.returncode == 0, short((r.stdout + r.stderr).splitlines(), "error"))

# Compile the claim owner with the legacy source-binding options.
legacy_smb_flags = ["-DPLAT_SMB_LEGACY", "-DPLAT_SMB_ONLY"]
for module, folder in (("platclaim", host_dir),
                       ("plat_smb_bus", os.path.join(root, "src", "common", "smbus"))):
    obj = Path(build_dir, module + "-smb-legacy.obj")
    result = run([cl] + kernel_flags + legacy_smb_flags + nt_build.include_flags(build_dir)
                 + [os.path.join(folder, module + ".c"), "/Fo" + str(obj)],
                 kernel_env(), build_dir)
    step("kernel C " + module + ".c", result.returncode == 0,
         short((result.stdout + result.stderr).splitlines(), "error"))

r = run([cl, "/nologo", "/c", "/W3", "/WX", "-DUSB_HARNESS", *i2c_harness, "-I", stage_src,
         contract_c, "/Fo" + os.path.join(build_dir, "contract_harness.obj")],
        harness_env(), build_dir)
step("contract harness", r.returncode == 0, short((r.stdout + r.stderr).splitlines(), "error"))

# 4. Compile the working-tree sources for every legacy image as kernel C.
# Use the image build command so the file list, includes and flags stay in sync.
for image in nt_build.IMAGES:
    image_check_dir = os.path.join(build_dir, image.name + "-kernel")
    os.makedirs(image_check_dir, exist_ok=True)
    nt_build.write_version_header(image, image_check_dir)
    for folder, name in nt_build.image_sources(image):
        listing = None
        if (folder, name) == ("common/acpiident", "nt_ident.c"):
            # This unit includes the shared collector.
            listing = Path(image_check_dir, "nt_ident.asm")
            listing.unlink(missing_ok=True)
        r = nt_build.compile_source(folder, name, image_check_dir, image.name, listing=listing)
        if listing is not None and r.returncode == 0:
            step(image.name + " identity stack", *ident_stack.check(listing))
        lines = (r.stdout + r.stderr).splitlines()
        detail = "; ".join(x for x in [short(lines, "error"), short(lines, "warning")] if x)
        if r.returncode != 0 and not detail:
            detail = "exit %d" % r.returncode
        step("kernel C " + name, r.returncode == 0, detail)

# Kept source bindings formerly compiled as part of the relocated images.
binding_dir = os.path.join(build_dir, "bindings")
os.makedirs(binding_dir, exist_ok=True)
for folder, name in (("i2c/i2chidnt", "i2clegacy.c"), ("../include/i2c/nt", "i2copen.c"),
                     ("../include", "plat_i2c_validate.c")):
    result = nt_build.compile_source(folder, name, binding_dir)
    step("kernel C " + name, result.returncode == 0,
         short((result.stdout + result.stderr).splitlines(), "error"))

step(mmio_width.NAME, *mmio_width.check(build_dir))

# Compile the WDM images with the kit headers and the same /W3 /WX flags
# used by the WDM build.
wdk = wdm_build.kit_path()
if not wdk.is_dir():
    print("WDM kernel compile SKIP (WinDDK71 kit missing at %s)" % wdk)
else:
    for arch in wdm_build.ARCHES:
        for image in wdm_build.IMAGES:
            output = wdm_build.OUT / arch / image.name / "kernel-check"
            try:
                for name, result in wdm_build.compile_image(image, arch, output, wdk):
                    lines = (result.stdout + result.stderr).splitlines()
                    step("WDM %s %s" % (arch, name), result.returncode == 0,
                         short(lines, "error") or short(lines, "warning"))
                bindings = image._replace(name="bindings", sources=(("common/smbus", "plat_smb_bus.c"),
                                                                   ("host/nt/test", "tsmbwdm.c")),
                                          entry=("../include/i2c/nt", "i2copen.c"))
                binding_output = output.parent / "bindings"
                binding_ok = True
                for name, result in wdm_build.compile_image(
                        bindings, arch, binding_output, wdk, ("/DPLAT_SMB_WDM",)):
                    lines = (result.stdout + result.stderr).splitlines()
                    binding_ok &= result.returncode == 0
                    step("WDM %s %s" % (arch, name), result.returncode == 0,
                         short(lines, "error") or short(lines, "warning"))
            except OSError as error:
                step("WDM %s %s" % (arch, image.name), False, str(error))
            else:
                if not binding_ok:
                    continue
                target, libarch, bins, machine, subsystem, _, _ = wdm_build.ARCHES[arch]
                entry = "GsDriverEntry@8" if arch == "x86" else "GsDriverEntry"
                linker = wdk.joinpath("bin", *bins, "link.exe")
                libraries = [wdk / "lib" / target / libarch / (name + ".lib")
                             for name in sorted(wdm_build.WDM_LIBRARIES)]
                if arch == "amd64":
                    libraries.append(wdk / "lib/Crt/amd64/libcmt.lib")
                objects = [binding_output / (name + ".obj") for name in ("plat_smb_bus", "tsmbwdm")]
                mapfile = binding_output / "tsmbwdm.map"
                # Retain all adapter functions in this link-only fixture.
                try:
                    result = run([linker, "/NOLOGO", "/WX", "/IGNORE:4078", "/DRIVER", "/NODEFAULTLIB",
                                  "/OPT:NOREF", "/ENTRY:" + entry, "/MACHINE:" + machine,
                                  "/SUBSYSTEM:NATIVE," + subsystem, "/MAP:" + str(mapfile),
                                  "/OUT:" + str(binding_output / "tsmbwdm.sys"), *objects, *libraries],
                                 os.environ, binding_output)
                    if result.returncode:
                        raise ValueError((result.stdout + result.stderr).strip())
                    smbaudit.check_link(linker, mapfile, objects, wdm=True)
                except (OSError, ValueError, subprocess.CalledProcessError) as error:
                    step("SMBus audit " + arch, False, str(error))
                else:
                    step("SMBus audit " + arch, True)

# 5. Check the relocation image link map and PE layout. Use separate output
# so this test neither depends on nor races a normal build.py all invocation.
nt_build.out_dir = os.path.join(build_dir, "boot-images")
try:
    smbaudit.self_check()
except ValueError as error:
    step("SMBus audit self-check", False, str(error))
else:
    step("SMBus audit self-check", True)
try:
    smbaudit.check_sources(root)
    smbaudit.check_link(nt_build.link, smb_map, smb_objects, nt_build.env())
except (OSError, ValueError, subprocess.CalledProcessError) as error:
    step("SMBus audit legacy", False, str(error))
else:
    step("SMBus audit legacy", True)

combined = next(image for image in nt_build.IMAGES if image.name == "platnt")
try:
    nt_build.build_image(combined)
except SystemExit as error:
    step("link map platnt", False, str(error))
else:
    step("link map platnt", True)
    try:
        smbaudit.check_platnt_pci_writes(nt_build, combined)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        step("platnt raw PCI audit", False, str(error))
    else:
        step("platnt raw PCI audit", True)

image = next(image for image in nt_build.IMAGES if image.function == "rel")
try:
    nt_build.build_image(image)
except SystemExit as error:
    step("link map " + image.name, False, str(error))
else:
    step("link map " + image.name, True)
    image_path = os.path.join(nt_build.out_dir, image.output)
    with pefile.PE(image_path, fast_load=True) as pe:
        problems = pelayout.problems(pe)
    step("platrel PE layout", not problems, ", ".join(problems))

    for name, changes, expected_diagnostic in (
        ("section alignment", {"SectionAlignment": 0x20},
         "PE layout: SectionAlignment is 0x20"),
        ("file alignment", {"FileAlignment": 0x20},
         "PE layout: FileAlignment is 0x20"),
        ("subsystem version", {"MajorSubsystemVersion": 4, "MinorSubsystemVersion": 0},
         "PE layout: SubsystemVersion is 4.0"),
        ("OS version", {"MajorOperatingSystemVersion": 4, "MinorOperatingSystemVersion": 0},
         "PE layout: OperatingSystemVersion is 4.0"),
        ("section alignment 0x100", {"SectionAlignment": 0x100},
         "PE layout: SectionAlignment is 0x100"),
        ("file alignment 0x100", {"FileAlignment": 0x100},
         "PE layout: FileAlignment is 0x100"),
        ("subsystem version 3.11", {"MajorSubsystemVersion": 3, "MinorSubsystemVersion": 11},
         "PE layout: SubsystemVersion is 3.11"),
        ("OS version 3.11", {"MajorOperatingSystemVersion": 3, "MinorOperatingSystemVersion": 11},
         "PE layout: OperatingSystemVersion is 3.11"),
        ("control", {}, None),
    ):
        copy_path = Path(build_dir, "platrel-layout-" + name.replace(" ", "-") + ".sys")
        if changes:
            with pefile.PE(image_path, fast_load=True) as pe:
                for field, value in changes.items():
                    setattr(pe.OPTIONAL_HEADER, field, value)
                pe.write(str(copy_path))
        else:
            copy_path.write_bytes(Path(image_path).read_bytes())
        r = run([sys.executable, nt_build.pelayout_py, str(copy_path)], os.environ, build_dir)
        output = (r.stdout + r.stderr).strip()
        if expected_diagnostic is None:
            step("platrel layout control", r.returncode == 0 and not r.stdout and not r.stderr,
                 output)
        else:
            step("platrel rejects bad " + name,
                 r.returncode == 1 and not r.stderr and r.stdout == expected_diagnostic + "\n",
                 output)

saved_alignment = nt_build.IMAGE_ALIGNMENT
saved_out_dir = nt_build.out_dir
try:
    nt_build.IMAGE_ALIGNMENT = 0x20
    nt_build.out_dir = os.path.join(build_dir, "boot-images-old-layout")
    nt_build.build_image(image)
except SystemExit as error:
    rejected_image = Path(nt_build.out_dir, image.output)
    expected = "layout check failed: PE layout: SectionAlignment is 0x20, FileAlignment is 0x20"
    step("platrel build rejects old layout",
         error.code == expected and not rejected_image.exists(),
         str(error))
else:
    step("platrel build rejects old layout", False, "build succeeded")
finally:
    nt_build.IMAGE_ALIGNMENT = saved_alignment
    nt_build.out_dir = saved_out_dir

good_header = SimpleNamespace(
    SectionAlignment=0x200, FileAlignment=0x200,
    MajorSubsystemVersion=3, MinorSubsystemVersion=10,
    MajorOperatingSystemVersion=3, MinorOperatingSystemVersion=10,
)
import_cases = [
    ("KeInitializeMutex", ["imports KeInitializeMutex"]),
    ("KeReleaseMutex", ["imports KeReleaseMutex"]),
    ("KeReadStateMutex", ["imports KeReadStateMutex"]),
    ("KeInitializeMutant", ["imports KeInitializeMutant"]),
    ("KeReleaseMutant", ["imports KeReleaseMutant"]),
    ("KeReadStateMutant", ["imports KeReadStateMutant"]),
    ("KeWaitForMutexObject", ["imports KeWaitForMutexObject"]),
    ("ExInitializeResource", ["imports ExInitializeResource"]),
    ("ExAcquireResourceExclusive", ["imports ExAcquireResourceExclusive"]),
    ("ExAcquireResourceShared", ["imports ExAcquireResourceShared"]),
    ("ExConvertExclusiveToShared", ["imports ExConvertExclusiveToShared"]),
    ("ExConvertExclusiveToSharedLite", ["imports ExConvertExclusiveToSharedLite"]),
    ("ExReleaseResource", ["imports ExReleaseResource"]),
    ("ExReleaseResourceForThread", ["imports ExReleaseResourceForThread"]),
    ("ExDeleteResource", ["imports ExDeleteResource"]),
    ("ExDisableResourceBoost", ["imports ExDisableResourceBoost"]),
    ("ExIsResourceAcquiredShared", ["imports ExIsResourceAcquiredShared"]),
    ("FsRtlAllocateResource", ["imports FsRtlAllocateResource"]),
    ("KeSetEvent", []),
    ("KeInitializeEvent", []),
    ("IoReportResourceUsage", []),
    ("IoAssignResources", []),
    ("HalAssignSlotResources", []),
]
for name, expected in import_cases:
    kernel = SimpleNamespace(
        dll=b"ntoskrnl.exe", imports=[SimpleNamespace(name=name.encode("ascii"))],
    )
    stub_pe = SimpleNamespace(
        OPTIONAL_HEADER=good_header,
        DIRECTORY_ENTRY_IMPORT=[kernel],
        parse_data_directories=lambda directories: None,
    )
    problems = pelayout.problems(stub_pe)
    step("PE layout imports " + name, problems == expected, repr(problems))

planted_image = image._replace(sources=image.sources + (("host/nt/test", "plantmutex.c"),))
try:
    nt_build.out_dir = os.path.join(build_dir, "boot-images-plantmutex")
    nt_build.build_image(planted_image)
except SystemExit as error:
    rejected_image = Path(nt_build.out_dir, planted_image.output)
    expected = "layout check failed: PE layout: imports KeInitializeMutex"
    step("platrel build rejects mutex import",
         error.code == expected and not rejected_image.exists(),
         str(error))
else:
    step("platrel build rejects mutex import", False, "build succeeded")
finally:
    nt_build.out_dir = saved_out_dir

sys.exit(1 if fails else 0)
