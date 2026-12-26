"""Audit raw PCI and register references and the linked SMBus adapter."""
import re
import subprocess
from pathlib import Path

RAW = re.compile(r"\bUNDEF\b.*\|\s+(?:__imp_)?_?(?:OsPciWrite|HalSetBusDataByOffset|pci_wr8|pci_enable)(?:@\d+|_)?\s*$", re.M)
RAW_IO = re.compile(r"\bUNDEF\b.*\|\s+(?:__imp_)?_?(?:OsIn(?:8|16|32)|OsOut(?:8|16|32)|"
                    r"OsMmio(?:Rd|Wr)(?:8|16|32)|(?:READ|WRITE)_(?:PORT|REGISTER)_U(?:CHAR|SHORT|LONG))"
                    r"(?:@\d+)?\s*$", re.M)


def binding_errors(symbols):
    errors = []
    if RAW.search(symbols) or RAW_IO.search(symbols):
        errors.append("raw register reference")
    if not re.search(r"\bUNDEF\b.*\|\s+_?PlatSmbOwner\s*$", symbols, re.M):
        errors.append("missing adapter reference to PlatSmbOwner")
    return errors


SOURCE = "src/common/smbus/plat_smb_bus.c"
RAW_SOURCE = re.compile(r"\bvolatile\b[^;=]*\*|\b(?:__asm|_?_?outp\w*|__out(?:byte|word|dword)(?:string)?|"
                        r"_?inp(?:w|d)?|__in(?:byte|word|dword)(?:string)?|"
                        r"(?:READ|WRITE)_(?:PORT|REGISTER)_\w+|Os(?:In|Out)(?:8|16|32)|"
                        r"OsMmio(?:Rd|Wr)\w*|Mmio(?:Rd|Wr)(?:8|16|32))\b")


def source_errors(text):
    """Return raw register access on lines that build with PLAT_SMB_BOUND."""
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m[0].count("\n"), text, flags=re.S)
    stack, errors, active = [], [], []
    for number, line in enumerate(text.splitlines(), 1):
        line = line.split("//")[0]
        word = line.split()
        if word and word[0] in ("#if", "#ifdef", "#ifndef"):
            name = word[1] if len(word) > 1 else ""
            stack.append(None if name != "PLAT_SMB_BOUND" or word[0] == "#if"
                         else word[0] == "#ifdef")
            continue
        if word and word[0] in ("#else", "#elif"):
            if stack and stack[-1] is not None:
                stack[-1] = None if word[0] == "#elif" else not stack[-1]
            continue
        if word and word[0] == "#endif":
            if stack:
                stack.pop()
            continue
        if False in stack:
            continue
        active.append((number, line))
        if RAW_SOURCE.search(line):
            errors.append(f"line {number}: raw register access")
    # A cast or declaration split over lines, including macro bodies.
    joined = " ".join(line for _, line in active)
    if not errors and RAW_SOURCE.search(joined):
        errors.append("raw register access across lines")
    return errors


def check_sources(root):
    errors = source_errors((Path(root) / SOURCE).read_text(encoding="ascii"))
    if errors:
        raise ValueError(f"{SOURCE}: {errors[0]}")


def self_check():
    """Negative controls: each rule rejects a crafted dump and accepts a clean one."""
    row = "008 00000000 UNDEF  notype ()    External     | {}\n"
    adapter = row.format("_PlatSmbOwner")
    cases = [(adapter, []), ("", ["missing adapter reference to PlatSmbOwner"])]
    for symbol in ("_OsOut8@8", "__imp__WRITE_PORT_UCHAR@8", "_OsMmioWr8@8", "_OsPciWrite@20"):
        cases.append((adapter + row.format(symbol), ["raw register reference"]))
    for symbols, expected in cases:
        found = binding_errors(symbols)
        if found != expected:
            raise ValueError(f"audit self-check: {found}, expected {expected}")
    owner = " 0001:00000000 _PlatSmbOwner 00401000 platclaim.obj\n"
    paced = " 0001:00000004 _PlatSmbPacedBlock@36 00401004 f plat_smb_bus.obj\n"
    check_providers(owner + paced)
    for wrong in (owner.replace("platclaim.obj", "fixture.obj") + paced,
                  owner + paced.replace("plat_smb_bus.obj", "fixture.obj")):
        try:
            check_providers(wrong)
        except ValueError:
            pass
        else:
            raise ValueError("audit self-check accepted a misplaced provider")
    pci = row.format("_OsPciWrite@20")
    check_pci_writes(pci, "platclaim")
    try:
        check_pci_writes(pci, "tsmblegacy")
    except ValueError:
        pass
    else:
        raise ValueError("audit self-check accepted a raw PCI write outside the owner")
    intrinsics = ("inp", "_inp", "inpw", "_inpw", "inpd", "_inpd", "__inbyte",
             "__inword", "__indword", "__inbytestring", "__inwordstring", "__indwordstring",
             "__outbytestring", "__outwordstring", "__outdwordstring", "READ_PORT_UCHAR",
             "READ_PORT_USHORT", "READ_PORT_ULONG", "READ_PORT_BUFFER_UCHAR")
    for name in intrinsics:
        if not source_errors(f"#ifdef PLAT_SMB_BOUND\n{name}(p);\n#endif\n"):
            raise ValueError(f"audit self-check missed {name}")
    sources = (
        ("x = PlatSmbRead8(w, 0, &v);\n", []),
        ("*(volatile UCHAR *)p = 0x48;\n", ["line 1: raw register access"]),
        ("#ifndef PLAT_SMB_BOUND\nOsOut8(p, 0x48);\n#else\nOsOut8(p, 0x48);\n#endif\n",
         ["line 4: raw register access"]),
        ("#ifdef PLAT_SMB_BOUND\nx = 1;\n#else\nMmioWr8(p, 0x48);\n#endif\n", []),
        ("/* OsOut8 in a comment */\nx = 1;\n", []),
        ("#define POKE(p, v) (*(volatile UCHAR *)(p) = (v))\nPOKE(p, 0x48);\n",
         ["line 1: raw register access"]),
        ("*(volatile UCHAR\n  *)p = 0x48;\n", ["raw register access across lines"]),
    )
    for text, expected in sources:
        found = source_errors(text)
        if found != expected:
            raise ValueError(f"audit self-check source {text!r}: {found}, expected {expected}")


def check_providers(link_map, wdm=False):
    providers = [("PlatSmbOwner", "tsmbwdm" if wdm else "platclaim"),
                 ("PlatSmbPacedBlock", "plat_smb_bus")]
    if wdm:
        providers.append(("PlatSmbCloseOwner", "plat_smb_bus"))
    for symbol, owner in providers:
        rows = re.findall(rf"^\s*[\da-f]+:[\da-f]+\s+_?{symbol}(?:@\d+)?[ \t]+.*[ \t]+(\w+)\.obj[ \t]*$",
                          link_map, re.M | re.I)
        if rows != [owner]:
            raise ValueError(f"{symbol} providers {rows}, expected {owner}")


def check_pci_writes(symbols, module):
    if module != "platclaim" and RAW.search(symbols):
        raise ValueError(f"raw PCI write reference in {module}")


def object_symbols(linker, obj, env):
    result = subprocess.run([linker, "/dump", "/symbols", str(obj)],
                            cwd=obj.parent, env=env, capture_output=True,
                            text=True, check=True)
    return result.stdout


def check_platnt_pci_writes(build, image):
    # PCI relocation, ACPI OpRegions and I2C/GPIO use separate bindings.
    exempt = {"platutil", "aml", "i2cctrl", "gpio"}
    directory = Path(build.out_dir) / "obj" / image.name
    env = build.env()
    for _, name in build.image_sources(image):
        stem = Path(name).stem
        if stem not in exempt:
            symbols = object_symbols(build.link, directory / (stem + ".obj"), env)
            check_pci_writes(symbols, stem)


def check_link(linker, mapfile, objects, env=None, wdm=False):
    check_providers(mapfile.read_text(encoding="ascii"), wdm=wdm)
    for obj in objects:
        symbols = object_symbols(linker, obj, env)
        check_pci_writes(symbols, obj.stem)
        if obj.stem == "plat_smb_bus":
            errors = binding_errors(symbols)
            if errors:
                raise ValueError(", ".join(errors))
