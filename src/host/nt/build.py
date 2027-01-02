# build.py - build the images for Windows NT 3.1 - 4.0.
#   python build.py <image> | all  (nt4 is an alias for platnt)
# Compiles the host files and the NT line modules with MSVC 6.0 and the NT 4.0
# DDK in kernel mode, compiles the version resource with rc.exe and cvtres, and
# links each image against the DDK's int64.lib, ntoskrnl.lib and hal.lib.
# Each file reports compiled, or failed with its first error.  Objects go to
# out/host/nt/nt4/obj/<image>/. After the link, build/fixpe.py checks imports
# against the export lists of NT 3.1 RTM, 3.1, 3.5, 3.51 and 4.0 and sets the checksum,
# and the link map is scanned so no USB host symbol is left in the image.
# The kit paths come from MSVC6DIR and NTDDKDIR, and without them from
# tools/msvc600 and tools/ntddk under the repository root.
# Builds the legacy I2C providers (platnt and plati2c) and PCI relocation (platrel).
import os
import re
import shutil
import subprocess
import sys
from collections import namedtuple
from pathlib import Path

here = os.path.dirname(os.path.abspath(__file__))       # src/host/nt
root = os.path.abspath(os.path.join(here, "..", "..", ".."))

msvc6 = os.environ.get("MSVC6DIR") or os.path.join(root, "tools", "msvc600")
ntddk = os.environ.get("NTDDKDIR") or os.path.join(root, "tools", "ntddk")

vc98 = os.path.join(msvc6, "VC98")
cl = os.path.join(vc98, "Bin", "CL.EXE")
mspdb = os.path.join(msvc6, "Common", "MSDev98", "Bin")
rc = os.path.join(mspdb, "RC.EXE")
cvtres = os.path.join(vc98, "Bin", "CVTRES.EXE")
link = os.path.join(ntddk, "bin", "link.exe")
fixpe_py = os.path.join(here, "build", "fixpe.py")
pelayout_py = os.path.join(here, "build", "pelayout.py")

nt_out = os.path.join(root, "out", "host", "nt")
out_dir = os.path.join(nt_out, "nt4")

IMAGE_ALIGNMENT = 0x200

RETIRED_INPUT_IMAGES = ("platps2", "platsmb", "plathidi")
RETIRED_FILES = (
    "platsd.sys", "platsd.inf",
    "nt4/platsd.sys", "nt4/platsd.map", "nt4/platsd.inf",
    "test-reset/platsd-testreset.sys", "test-reset/platsd-testreset.map",
)
RETIRED_FILES += tuple(
    path for name in RETIRED_INPUT_IMAGES
    for path in (name + ".sys", name + ".inf", "nt4/" + name + ".sys",
                 "nt4/" + name + ".map", "nt4/" + name + ".inf")
)
RETIRED_DIRS = (
    "nt4/obj/platsd", "test-reset/obj/platsd",
    "wdm/x86/platsd", "wdm/amd64/platsd",
)

RETIRED_DIRS += tuple(
    prefix + name for name in RETIRED_INPUT_IMAGES
    for prefix in ("nt4/obj/", "wdm/x86/", "wdm/amd64/")
)


def remove_retired_outputs(output):
    output = Path(output).absolute()
    for name in (*RETIRED_FILES, *RETIRED_DIRS):
        path = output / name
        if path.resolve() != path:
            raise RuntimeError("redirected retired output: " + str(path))
        if name in RETIRED_DIRS and path.is_dir():
            if output not in path.resolve().parents:
                raise RuntimeError("retired output outside build tree: " + str(path))
            shutil.rmtree(path)
        else:
            path.unlink(missing_ok=True)


Image = namedtuple("Image", "name output sources entry service version description function")

I2C_IMAGE = Image(
    "plati2c", "plati2c.sys", (
        ("host/nt", "ntos.c"),
        ("host/nt", "ntmain.c"),
        ("host/nt", "platutil.c"),
        ("host/nt", "platscan.c"),
        ("host/nt", "platclaim.c"),
        ("host/nt", "i2cif.c"),
        ("common/winusbnt", "acpi.c"),
        ("common/winusbnt", "aml.c"),
        ("common/acpiident", "nt_ident.c"),
        ("i2c/i2chidnt", "i2cctrl.c"),
        ("i2c/i2chidnt", "gpio.c"),
    ), ("host/nt", "img_i2c.c"), "plati2c", (0, 2, 0, 0),
    "Platform I2C controllers", "i2c",
)

IMAGES = (
    I2C_IMAGE._replace(name="platnt", output="platnt.sys", service="platnt",
                       entry=("host/nt", "img_all.c"),
                       description="Platform drivers host for Windows NT"),
    I2C_IMAGE,
    Image(
        "platrel", "platrel.sys", (
            ("host/nt", "ntos.c"),
            ("host/nt", "ntmain.c"),
            ("host/nt", "platutil.c"),
        ), ("host/nt", "img_rel.c"), "platrel", (0, 1, 0, 0),
        "Platform PCI resource relocation", "rel",
    ),
)

# Each object belongs to a function, or is shared by an explicit set of functions.
# Host objects and each image's own entry and resource are checked by source list.
MODULE_FUNCTIONS = {
    "acpi": {"i2c"},
    "aml": {"i2c"},
    "nt_ident": {"i2c"},
    "gpio": {"i2c"},
    "platscan": {"i2c"},
    "platclaim": {"i2c"},
    "i2cctrl": {"i2c"},
    "i2cif": {"i2c"},
}

COMMON_MODULES = {"ntos", "ntmain", "platutil"}
LINK_LIBRARIES = {"int64", "ntoskrnl", "hal"}


def image_sources(image):
    return (*image.sources, image.entry)


def write_version_header(image, output_dir):
    values = {
        "PLAT_IMAGE_NAME": '"%s"' % image.name,
        "PLAT_SERVICE_NAME": 'L"%s"' % image.service,
        "PLAT_FILE_VERSION": ",".join(map(str, image.version)),
        "PLAT_FILE_VERSION_STRING": '"%s"' % ".".join(map(str, image.version)),
        "PLAT_FILE_DESCRIPTION": '"%s"' % image.description,
        "PLAT_FILE_NAME": '"%s"' % image.output,
    }
    with open(os.path.join(output_dir, "platver.h"), "w", encoding="ascii") as header:
        for name, value in values.items():
            header.write("#define %s %s\n" % (name, value))


# include folders: the host, every module folder, and the DDK headers
inc = [
    os.path.join(root, "include"),
    os.path.join(root, "src", "common", "smbus"),
    os.path.join(root, "src", "host", "nt"),
    os.path.join(root, "src", "common", "winusbnt"),
    os.path.join(root, "src", "common", "acpiident"),
    os.path.join(root, "src", "i2c", "i2chidnt"),
    os.path.join(root, "src", "smbus", "smbtpnt"),
    os.path.join(root, "src", "pci", "pcirelocnt"),
    os.path.join(ntddk, "inc"),
]
if os.path.isdir(os.path.join(ntddk, "inc", "ddk")):
    inc.append(os.path.join(ntddk, "inc", "ddk"))

flags = ["/nologo", "/c", "/TC", "/W3", "/WX", "/Gz", "/Zp8", "/Oxs", "/Gy",
         "-D_X86_=1", "-Di386=1", "-DSTD_CALL", "-DCONDITION_HANDLING=1",
         "-DNT_UP=1", "-DNT_INST=0", "-DWIN32=100", "-D_NT1X_=100",
         "-DWINNT=1", "-D_WIN32_WINNT=0x0400", "-DWIN32_LEAN_AND_MEAN=1",
         "-DDBG=0", "-DFPO=1"]


def env():
    e = dict(os.environ)
    e["PATH"] = os.path.join(vc98, "Bin") + ";" + mspdb + ";" + e["PATH"]
    e["INCLUDE"] = os.path.join(vc98, "Include")
    e["LIB"] = os.path.join(ntddk, "libfre", "i386")
    return e


# the "Usb" helpers of record 0002 section 2 that may stay in the image; any
# other symbol of USB host code (Usb*, Xhci*, Ehci*, Uhci*, Ohci*, Msc*) fails
USB_HELPERS = {
    "UsbDebugLevel", "UsbMemCpy", "UsbMemSet", "UsbMemCmp",
    "UsbVFormat", "UsbFormat", "UsbLog", "UsbPollWantMs",
    "UsbPciRelocateBar", "UsbPciRelocateAll", "UsbPciHoleBottom",
}


def scan_map(path, image, common_modules=COMMON_MODULES, libraries=LINK_LIBRARIES, required_objects=None):
    with open(path, errors="replace") as mapfile:
        txt = mapfile.read()
    found = set()
    for m in re.finditer(r'\b_?(Usb|Xhci|Ehci|Uhci|Ohci|Msc)\w*(?:@\d+)?\b', txt, re.I):
        name = re.sub(r'@\d+$', '', m.group(0).lstrip('_'))
        found.add(name)
    bad = sorted(found - USB_HELPERS)
    if bad:
        sys.exit("map scan: USB host symbols present: " + ", ".join(bad))
    print("map scan clean (no USB host symbol)")

    records = re.findall(
        r"^[ \t]*[0-9a-f]+:[0-9a-f]+[ \t]+(\S+)[ \t]+[0-9a-f]+[ \t]+(?:f[ \t]+)?(\S+)[ \t]*$",
        txt, re.I | re.M)
    declared = {os.path.splitext(name)[0].lower() + ".obj"
                for _, name in image_sources(image)}
    resource = os.path.splitext(image.output)[0].lower() + ".res.obj"
    entry = os.path.splitext(image.entry[1])[0].lower()
    permitted = common_modules | {entry} | {
        module for module, functions in MODULE_FUNCTIONS.items()
        if image.function in functions
    }
    # Attribute the ACPI reader's tentative data definition to its module.
    objects = {
        "acpi.obj" if obj.lower() == "<common>" and symbol in {"_AcpiTableFlags", "AcpiTableFlags"} else obj.lower()
        for symbol, obj in records if obj.lower() not in {"<absolute>", "<linker-defined>"}
    }
    bad = sorted(obj for obj in objects
                 if obj != resource and obj not in libraries and obj.partition(":")[0] not in libraries
                 and (obj not in declared or obj[:-4] not in permitted))
    if not objects:
        sys.exit("map scan: no object records for " + image.name)
    if bad:
        sys.exit("map scan: unexpected modules in " + image.name + ": " + ", ".join(bad))
    if required_objects is None:
        required_objects = {module + ".obj" for module in permitted}
    missing = sorted(required_objects - objects)
    if missing:
        sys.exit("map scan: missing modules in " + image.name + ": " + ", ".join(missing))
    print("map scan clean (only %s modules and shared code)" % image.name)


def include_flags(output_dir):
    return [arg for folder in [output_dir] + inc for arg in ("-I", folder)]


def image_defines(image):
    if image in ("platnt", "plati2c"):
        return ("-DPLAT_NT_ACPI_IDENTITY",)
    return ()


def compile_source(folder, name, output_dir, image=None, listing=None):
    src = os.path.join(root, "src", folder, name)
    obj = os.path.join(output_dir, name[:-2] + ".obj")
    listing_flags = ["/FA", "/Fa" + os.fspath(listing)] if listing else []
    cmd = [cl, *flags, *image_defines(image), *include_flags(output_dir), *listing_flags, src, "/Fo" + obj]
    return subprocess.run(cmd, env=env(), cwd=output_dir, capture_output=True, text=True)


def build_image(image):
    image_dir = out_dir
    print("building " + image.output)
    object_dir = os.path.join(image_dir, "obj", image.name)
    os.makedirs(object_dir, exist_ok=True)
    write_version_header(image, object_dir)
    sources = image_sources(image)
    fails = 0
    for folder, name in sources:
        r = compile_source(folder, name, object_dir, image.name)
        lines = (r.stdout + r.stderr).splitlines()
        if r.returncode == 0:
            print("%-12s compiled" % name)
            continue
        fails += 1
        errs = [ln.strip() for ln in lines if "error" in ln.lower()]
        first = errs[0] if errs else (lines[-1].strip() if lines else "failed")
        print("%-12s FAILED   %s" % (name, first))
    if fails:
        sys.exit("%d file(s) failed" % fails)

    # the version resource: rc.exe, then cvtres to a COFF object
    stem = os.path.splitext(image.output)[0]
    res = os.path.join(object_dir, stem + ".res")
    res_obj = res + ".obj"
    rc_cmd = [rc, "/i", object_dir, "/fo", res, os.path.join(here, "platnt.rc")]
    r = subprocess.run(rc_cmd, env=env(), cwd=object_dir, capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit("platnt.rc: " + ((r.stdout + r.stderr).strip() or "failed"))
    print("platnt.rc    compiled")
    r = subprocess.run([cvtres, "/MACHINE:IX86", "/OUT:" + res_obj, res],
                       env=env(), cwd=object_dir, capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit("cvtres: " + ((r.stdout + r.stderr).strip() or "failed"))

    # link: int64.lib first (NT 3.1-3.51 lack the 64-bit helpers ntoskrnl exports on 4.0)
    sysimg = os.path.join(image_dir, image.output)
    mapfile = os.path.join(image_dir, stem + ".map")
    objs = [os.path.join(object_dir, name[:-2] + ".obj") for _, name in sources]
    cmd = [link, "/OUT:" + sysimg, "/driver", "/subsystem:native,3.10", "/osversion:3.10",
           "/entry:DriverEntry@8", "/nodefaultlib", "/base:0x10000",
           "/align:%#x" % IMAGE_ALIGNMENT, "/MAP:" + mapfile,
           os.path.join(ntddk, "libfre", "i386", "int64.lib"),
           os.path.join(ntddk, "libfre", "i386", "ntoskrnl.lib"),
           os.path.join(ntddk, "libfre", "i386", "hal.lib"),
           res_obj] + objs
    r = subprocess.run(cmd, cwd=object_dir, capture_output=True, text=True)
    if r.returncode != 0:
        errs = [ln.strip() for ln in (r.stdout + r.stderr).splitlines() if "error" in ln.lower()]
        sys.exit("link: " + (errs[0] if errs else ((r.stdout + r.stderr).strip() or "failed")))
    print("%-12s linked" % os.path.basename(sysimg))

    # the import check against NT 3.1 RTM, 3.1, 3.5, 3.51 and 4.0, then the checksum
    r = subprocess.run([sys.executable, fixpe_py, sysimg], capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit((r.stdout + r.stderr).strip() or "fixpe failed")
    print((r.stdout + r.stderr).strip())

    r = subprocess.run([sys.executable, pelayout_py, sysimg], capture_output=True, text=True)
    if r.returncode != 0:
        os.unlink(sysimg)
        sys.exit("layout check failed: " + (r.stdout + r.stderr).strip())

    scan_map(mapfile, image)


def main():
    names = {image.name: image for image in IMAGES}
    names["nt4"] = names["platnt"]
    targets = [*names, "all"]
    if len(sys.argv) != 2 or sys.argv[1] not in targets:
        sys.exit("usage: python build.py <" + "|".join(targets) + ">")
    target = sys.argv[1]
    remove_retired_outputs(nt_out)
    for image in IMAGES if target == "all" else (names[target],):
        build_image(image)


if __name__ == "__main__":
    main()
