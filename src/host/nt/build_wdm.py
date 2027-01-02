# Build per-function WDM images directly with the WDK 7.1 compiler.
import argparse
from datetime import datetime, timezone
import os
from pathlib import Path
import subprocess
import sys

import build

HERE = Path(build.here)
ROOT = Path(build.root)
OUT = ROOT / "out" / "host" / "nt" / "wdm"
WDM_COMMON = {"wdmmain", "wdmbus", "wdmids"}
WDM_I2C_OBJECTS = {
    "ntos.obj", "platutil.obj", "platclaim.obj", "acpi.obj", "aml.obj",
    "i2cctrl.obj", "gpio.obj", "nt_ident.obj", "wdmmain.obj", "wdmbus.obj", "wdmids.obj", "wdmi2c.obj",
}
WDM_LIBRARIES = {"ntoskrnl", "hal", "libcntpr", "bufferoverflowk"}
ARCHES = {
    "x86": ("wxp", "i386", ("x86", "x86"), "X86", "5.01", "0x05010000",
            ("/Gz", "/D_X86_=1", "/Di386=1")),
    "amd64": ("wnet", "amd64", ("x86", "amd64"), "X64", "5.02", "0x05020000",
              ("/D_AMD64_=1", "/DAMD64=1")),
}
LEGACY_IMAGES = {image.name: image for image in build.IMAGES}
IMAGES = (
    LEGACY_IMAGES["plati2c"]._replace(
        sources=tuple(source for source in LEGACY_IMAGES["plati2c"].sources
                      if source[1] not in {"ntmain.c", "platscan.c", "i2cif.c"}) + (
            ("host/nt/wdm", "wdmmain.c"),
            ("host/nt/wdm", "wdmbus.c"),
            ("host/nt/wdm", "wdmids.c"),
        ),
        entry=("host/nt/wdm", "wdmi2c.c"),
        version=(0, 1, 0, 0),
    ),
)
IMAGE_DEFINES = {"plati2c": ("PLAT_I2C_WDM", "PLAT_NT_ACPI_IDENTITY")}
# Only 64-bit Windows starts on a computer with such a controller (record 0010).
ARCH_SOURCES = {("plati2c", "amd64"): (("i2c/i2chidnt", "thc.c"),)}
ARCH_DEFINES = {("plati2c", "amd64"): ("PLAT_THC",)}
IMAGE_INFS = {"plati2c": ("PLATI2C.INF",)}


def kit_path():
    configured = os.environ.get("WINDDK71DIR")
    if configured:
        return Path(configured).resolve()
    return ROOT / "tools" / "winddk71"


def arch_image(image, arch):
    extra = ARCH_SOURCES.get((image.name, arch), ())
    return image._replace(sources=(*(s for s in image.sources if s not in extra), *extra))


def compile_image(image, arch, output, kit, extra_flags=()):
    image = arch_image(image, arch)
    _, _, bin_parts, _, _, ntddi, machine_flags = ARCHES[arch]
    compiler = kit.joinpath("bin", *bin_parts, "cl.exe")
    output.mkdir(parents=True, exist_ok=True)
    build.write_version_header(image, output)
    includes = [output, HERE, ROOT / "include",
                ROOT / "src/common/winusbnt", ROOT / "src/common/smbus",
                ROOT / "src/pci/pcirelocnt", ROOT / "src/smbus/smbtpnt", ROOT / "src/i2c/i2chidnt",
                ROOT / "src/common/acpiident",
                kit / "inc/ddk", kit / "inc/api", kit / "inc/crt"]
    flags = ["/nologo", "/c", "/TC", "/X", "/W3", "/WX", "/GS", "/Oxs", "/Gy", "/Zl", "/Zp8",
             "/DUSB_WDM=1", "/DDBG=0", "/DNTDDI_VERSION=" + ntddi,
             "/D_WIN32_WINNT=" + ntddi[:6], *machine_flags]
    flags += ["/D" + name for name in IMAGE_DEFINES.get(image.name, ()) + ARCH_DEFINES.get((image.name, arch), ())]
    for folder, name in build.image_sources(image):
        obj = output / (Path(name).stem + ".obj")
        cmd = [compiler, *flags, *extra_flags, *["/I" + str(path) for path in includes],
               ROOT / "src" / folder / name, "/Fo" + str(obj)]
        yield name, subprocess.run(cmd, cwd=output, capture_output=True, text=True)


def run(cmd, output):
    result = subprocess.run(cmd, cwd=output, capture_output=True, text=True)
    if result.returncode:
        sys.exit((result.stdout + result.stderr).strip() or "exit %d" % result.returncode)
    if result.stdout.strip():
        print(result.stdout.strip())


def build_image(image, arch, kit):
    image = arch_image(image, arch)
    target, libarch, bin_parts, machine, subsystem, _, _ = ARCHES[arch]
    output = OUT / arch / image.name
    print("building %s (%s %s)" % (image.name, target, arch))
    failed = False
    for name, result in compile_image(image, arch, output, kit):
        if result.returncode:
            failed = True
            print((result.stdout + result.stderr).strip())
        else:
            print("%-14s compiled" % name)
    if failed:
        sys.exit("WDM compile failed")

    tools = kit.joinpath("bin", *bin_parts)
    libs = kit / "lib" / target / libarch
    stem = Path(image.output).stem
    res = output / (stem + ".res")
    res_obj = output / (stem + ".res.obj")
    sysimg = output / image.output
    mapfile = output / (stem + ".map")
    objects = [output / (Path(name).stem + ".obj") for _, name in build.image_sources(image)]
    run([kit / "bin/x86/rc.exe", "/x", "/i", output, "/i", kit / "inc/api",
         "/fo", res, HERE / "platnt.rc"], output)
    run([tools / "cvtres.exe", "/NOLOGO", "/MACHINE:" + machine, "/OUT:" + str(res_obj), res], output)
    libraries = [libs / (lib + ".lib") for lib in sorted(WDM_LIBRARIES)]
    allowed = WDM_LIBRARIES
    if arch == "amd64":
        # VC9 puts its x64 GS unwind helper in a static CRT library.
        # Permit only that object from the library in the resulting map.
        libraries.append(kit / "lib/Crt/amd64/libcmt.lib")
        allowed = allowed | {"libcmt:gshandler.obj"}
    entry = "GsDriverEntry@8" if arch == "x86" else "GsDriverEntry"
    run([tools / "link.exe", "/NOLOGO", "/WX", "/IGNORE:4078", "/DRIVER", "/NODEFAULTLIB",
         "/ENTRY:" + entry, "/MACHINE:" + machine, "/SUBSYSTEM:NATIVE," + subsystem,
         "/OUT:" + str(sysimg), "/MAP:" + str(mapfile), res_obj, *objects,
         *libraries], output)
    checker = [sys.executable, HERE / "build/fixpe5.py", sysimg, libarch]
    if arch == "x86":
        checker.append("--windows-2000")
    run(checker, output)
    own = {Path(name).stem for _, name in ARCH_SOURCES.get((image.name, arch), ())}
    build.scan_map(mapfile, image, build.COMMON_MODULES | WDM_COMMON | own, allowed,
                   WDM_I2C_OBJECTS | {name + ".obj" for name in own})
    stamp = datetime.now(timezone.utc).strftime("%m/%d/%Y")
    version = ".".join(map(str, image.version))
    driver_ver = ("%s,%s" % (stamp, version)).encode("ascii")
    for name in IMAGE_INFS[image.name]:
        inf = HERE / "inf" / name
        (output / name).write_bytes(inf.read_bytes().replace(b"@DRIVER_VER@", driver_ver))


def main():
    names = {image.name: image for image in IMAGES}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", choices=[*names, "all"])
    parser.add_argument("arch", choices=[*ARCHES, "x64", "both"])
    args = parser.parse_args()
    build.remove_retired_outputs(OUT.parent)
    kit = kit_path()
    if not kit.is_dir():
        sys.exit("WinDDK71 kit missing at " + str(kit))
    arch_arg = "amd64" if args.arch == "x64" else args.arch
    for arch in ARCHES if arch_arg == "both" else (arch_arg,):
        for image in IMAGES if args.image == "all" else (names[args.image],):
            build_image(image, arch, kit)


if __name__ == "__main__":
    main()
