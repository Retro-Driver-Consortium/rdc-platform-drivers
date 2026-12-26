"""Check PE layout and lock imports for Windows NT 3.1."""
import re
import sys

import pefile


# These names identify lock objects whose levels NT 3.1 checks or that the
# images must not use. Resource reporting APIs such as IoReportResourceUsage
# remain allowed.
LOCK_IMPORT = re.compile(
    rb"^(Ke\w*Mut(ex|ant)\w*|Ex\w*Resource\w*|ExConvertExclusiveToShared(Lite)?|FsRtl\w*Resource\w*)$"
)


def problems(pe):
    header = pe.OPTIONAL_HEADER
    bad = []
    if header.SectionAlignment < 0x200:
        bad.append("SectionAlignment is %#x" % header.SectionAlignment)
    if header.FileAlignment < 0x200:
        bad.append("FileAlignment is %#x" % header.FileAlignment)
    subsystem = (header.MajorSubsystemVersion, header.MinorSubsystemVersion)
    if subsystem > (3, 10):
        bad.append("SubsystemVersion is %d.%d" % subsystem)
    os_version = (header.MajorOperatingSystemVersion, header.MinorOperatingSystemVersion)
    if os_version > (3, 10):
        bad.append("OperatingSystemVersion is %d.%d" % os_version)
    pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_IMPORT"]])
    imports = {
        symbol.name
        for module in getattr(pe, "DIRECTORY_ENTRY_IMPORT", ())
        if module.dll.lower() == b"ntoskrnl.exe"
        for symbol in module.imports
    }
    bad.extend(
        "imports " + name.decode("ascii")
        for name in sorted(name for name in imports if name is not None and LOCK_IMPORT.fullmatch(name))
    )
    return bad


if __name__ == "__main__":
    with pefile.PE(sys.argv[1], fast_load=True) as pe:
        bad = problems(pe)
    if bad:
        print("PE layout: " + ", ".join(bad))
        sys.exit(1)
