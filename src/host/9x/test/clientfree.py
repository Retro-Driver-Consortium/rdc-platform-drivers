"""Check the production VxD link objects, maps and service 0 words."""
from pathlib import Path
import re
import sys

from linkcheck import ADDRESS, check_step_b
from vxdversion import VxdImage, check_step_a


def check_link(link):
    objects = re.findall(r"^file\s+(.+)$", link, re.MULTILINE | re.IGNORECASE)
    if not objects or any(not re.fullmatch(r"vxd\\\w+9x\.obj", obj) for obj in objects):
        raise ValueError("vxd9x.lnk must use only the separate 9x objects")
    for obj in ("vxdent", "platvxd", "corent", "i2c"):
        if f"vxd\\{obj}9x.obj" not in objects:
            raise ValueError(f"vxd9x.lnk lacks {obj}9x.obj")


def check_386_link(link):
    objects = re.findall(r"^file\s+(.+)$", link, re.MULTILINE | re.IGNORECASE)
    expected = ("vxdent winlib pci acpi acpigpio i2c i2cif dwi2c gpio i2c_result "
                "corent hostopt platvxd").split()
    if sorted(objects) != sorted(f"vxd\\{obj}.obj" for obj in expected):
        raise ValueError("vxd.lnk must link only the enhanced-mode bus host objects")


def check_priority_wrapper(path, link_map):
    symbols = re.findall(rf"^[ \t]*{ADDRESS}[ \t]+_vmm_priority_event[ \t]*$",
                         link_map.read_text(encoding="ascii"), re.MULTILINE)
    if len(symbols) != 1:
        raise ValueError("expected one _vmm_priority_event in the 386 map")
    obj, offset = (int(field, 16) for field in symbols[0])
    image = VxdImage(path.read_bytes())
    # Windows 3.1 DDK VMM.INC: Call_Priority_VM_Event is service 0014h.
    expected = bytes.fromhex(
        "55 89 e5 53 56 57 "     # save cdecl registers and establish the frame
        "8b 45 08 8b 5d 0c "     # EAX = boost, EBX = VM
        "8b 4d 10 8b 55 14 "     # ECX = flags, EDX = reference
        "8b 75 18 8b 7d 1c "     # ESI = callback, EDI = timeout
        "cd 20 14 00 01 00 "     # VMM service 00010014h
        "89 f0 5f 5e 5b 5d c3"  # return the ESI event handle in EAX
    )
    actual = bytes(image.data[image.locate(obj, offset + i, 1)[2]] for i in range(len(expected)))
    if not image.objects[obj - 1][2] & 4 or actual != expected:
        raise ValueError("PLAT.386 priority event wrapper violates the Windows 3.1 VMM ABI")


def main():
    out = Path(sys.argv[1])
    link = (out / "vxd9x.lnk").read_text(encoding="ascii")
    check_link(link)
    link386 = (out / "vxd.lnk").read_text(encoding="ascii")
    check_386_link(link386)
    build = (Path(__file__).resolve().parents[1] / "build.cmd").read_text(encoding="ascii")
    if not re.search(r"^set VCF9X=%VCF% -DWIN9X -DPLAT_NO_INTREE_I2C$", build, re.MULTILINE):
        raise ValueError("9x C compiler flags must select the client-free objects")
    if not re.search(r"^set VCF386=%VCF% -DPLAT_NO_INTREE_I2C$", build, re.MULTILINE):
        raise ValueError("386 C compiler flags must select the client-free objects")
    ids = (Path(__file__).resolve().parents[1] / "inc" / "platid.h").read_text(encoding="ascii")
    for image, name in (("PLAT.VXD", "vxd9x.map"), ("PLAT.386", "vxd.map")):
        link_map = out / name
        check_step_b(link_map.read_text(encoding="ascii"), image == "PLAT.386")
        check_step_a([out / image], ids, self_test=True, client_free=True, link_map=link_map)
    check_priority_wrapper(out / "PLAT.386", out / "vxd.map")
    for bad in (link386 + "\nfile vxd\\ps2.obj\n", link386.replace("i2c.obj", "i2c9x.obj")):
        try:
            check_386_link(bad)
        except ValueError:
            continue
        raise ValueError("386 link check accepted a foreign object")
    for obj in ("vxdent", "platvxd", "corent", "i2c"):
        try:
            check_link(link.replace(f"{obj}9x.obj", f"{obj}.obj"))
        except ValueError:
            continue
        raise ValueError(f"link check accepted the legacy {obj}.obj")
    print("Client-free link: both object lists checked; legacy and foreign objects rejected")


if __name__ == "__main__":
    main()
