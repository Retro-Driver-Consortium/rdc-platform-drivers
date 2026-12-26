"""Exercise the DOS Setup entry points on NT with DOS hardware calls isolated."""
import ast
import hashlib
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile

host = Path(__file__).resolve().parents[1]
out = Path(sys.argv[1]).resolve()
out.mkdir(parents=True, exist_ok=True)
setup = Path(os.environ.get("POINTER_SETUP_SOURCE", host / "setup"))
DESCRIPTION = b"RDC WinHID mouse driver 1.2.3.4"
OLD_DESCRIPTION = b"PLATMOU PS/2 mouse driver for Windows 1.x/2.x"
RETIRED_MOUSE = b"retired mouse fixture"
RETIRED_WHEEL = b"retired wheel fixture"
source = (setup / "winsetup.c").read_text(encoding="ascii")

# Use the native filesystem, with the boot file rooted in each case directory.
source = source.replace('sprintf(rooted, "%c:\\\\%s", drive, tail);',
                        'if (drive == bootdrv) sprintf(rooted, "%s\\\\%s", getenv("POINTER_ROOT"), tail);'
                        ' else sprintf(rooted, "%c:\\\\%s", drive, tail);')
source = source.replace('    if (known >= 0) return known;',
                        '    if (getenv("POINTER_9X")) return 1;\n    if (known >= 0) return known;')
source = source.replace('sprintf(cfg, "%c:\\\\CONFIG.SYS", bootdrv);',
                        'sprintf(cfg, "%s\\\\CONFIG.SYS", getenv("POINTER_ROOT"));')
source = source.replace('sprintf(dir, "%c:\\\\PLATDRV", bootdrv)', 'strcpy(dir, "STAGE")')
source = source.replace('sprintf(f, "%c:\\\\PLATDRV", bootdrv)', 'strcpy(f, "STAGE")')
source = re.sub(r"static int truename\([^\n]*\n\{.*?\n\}",
                r"""static int truename(const char *in, char *out)
{
    char full[_MAX_PATH];
    if (!_fullpath(full, in, sizeof(full)) || strlen(full) >= PMAX)
        return -1;
    strcpy(out, full);
    return 0;
}""", source, flags=re.S)
source = source.replace('    if (!w9x_file_version(payload->vxd, &version)',
                        '    if (getenv("POINTER_9X") || getenv("POINTER_PAYLOAD")) return 0;\n    if (!w9x_file_version(payload->vxd, &version)')
source = source.replace('    marker_load(dir);',
                        '    marker_load(getenv("POINTER_ROOT"));')
if "static int plan_open" in (setup / "setupstage.h").read_text(encoding="ascii"):
    source = source.replace('    if (plan_publish()) {',
        '    fixture_stage_memory(sizeof(image_buffer), sizeof(IMAGE), '
        'sizeof(struct change), change_count);\n    if (plan_publish()) {')
source = source.replace(
    "    if (join(system, win, \"SYSTEM\") || !getcwd(cwd, sizeof(cwd)))",
    "    if (getenv(\"POINTER_PS2_READY\")) {\n"
    "        puts(apply ? \"fixture PS/2 import\" : \"fixture PS/2 readiness\");\n"
    "        return 0;\n    }\n"
    "    if (join(system, win, \"SYSTEM\") || !getcwd(cwd, sizeof(cwd)))"
    if "int ps2_restore(const char *win, int apply)" in source else
    "    if (join(system, win, \"SYSTEM\") || !getcwd(cwd, sizeof(cwd)))")
source = source.replace("int main(int argc, char **argv)",
                        "int setup_main(int argc, char **argv)")
source += r"""
int main(int argc, char **argv)
{
    IMAGE image = {0};
    long size;
    if (argc != 2 || strcmp(argv[1], "--zero-write"))
        return setup_main(argc, argv);
    image.fd = open("IMAGE.BIN", O_RDWR | O_BINARY, 0);
    if (image.fd < 0) return 2;
    image.opened = 1;
    image.size = filelength(image.fd);
    image.pos = 1;
    image_write("unused", 0, &image);
    size = filelength(image.fd);
    if (size != image.size || image.pos != 1 || image_free(&image))
        return 1;
    return 0;
}
"""
source = source.replace(
    '    if (!exists(ed)) return 0;',
    '    if (key && !strcmp(key, "HKEY_LOCAL_MACHINE\\\\Enum") && exists("ENUM.REG"))\n'
    '        return CopyFileA("ENUM.REG", file, FALSE);\n'
    '    if (!exists(ed)) return 0;')
source = source.replace('.x.', '.w.')
source = re.sub(r'_asm \{[^}]*\}', 'res = 0;', source)
shim = r'''
#include <dos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
static unsigned fixture_attr(const char *path, unsigned *attr)
{
    DWORD a = GetFileAttributesA(path);
    if (a == INVALID_FILE_ATTRIBUTES) return GetLastError();
    *attr = a & 0x37;
    return 0;
}
static int fixture_rename(const char *from, const char *to)
{
    const char *fail = getenv("POINTER_FAIL_RENAME");
    const char *ext = strrchr(from, '.');
    if (fail && strstr(to, fail) && ext &&
        (!stricmp(ext, ".$O$") || ext[1] == 'S'))
        return -1;
    return rename(from, to);
}
static int fixture_open(const char *path, int flags, int mode)
{
    const char *drop = getenv("POINTER_DROP_SOURCE");
    if (drop && (flags & O_CREAT)) remove(drop);
    return open(path, flags, mode);
}
static int fixture_write(int fd, const void *buf, unsigned size)
{
    if (!size)
        return chsize(fd, tell(fd));
    return write(fd, buf, size);
}
static void fixture_intdos(union REGS *r)
{
    unsigned request = r->w.ax;
    r->w.cflag = 1;
    r->h.dl = 3;
    if (request == 0x4400 && getenv("POINTER_CONSOLE")) {
        r->w.cflag = 0;
        r->w.dx = 0x81;
    }
}
static void fixture_stage_memory(unsigned buffer, unsigned cursor, unsigned row, unsigned count)
{
    if (getenv("POINTER_MEASURE")) {
        WIN32_FIND_DATAA data;
        const char *dirs[] = { "WIN\\*.S??", "OTHER\\*.S??" };
        unsigned i;
        unsigned long bytes = 0;
        for (i = 0; i < 2; i++) {
            HANDLE search = FindFirstFileA(dirs[i], &data);
            if (search != INVALID_HANDLE_VALUE) {
                do { bytes += data.nFileSizeLow; } while (FindNextFileA(search, &data));
                FindClose(search);
            }
        }
        printf("Staging image working bytes: %u, image handle: %u, plan: %u, target staging: %lu\n",
               buffer, cursor, row * count, bytes);
    }
}
#define open fixture_open
#define write fixture_write
#define __far
#define dosexterr(e) memset(e, 0, sizeof(*(e)))
#define rename fixture_rename
#define _dos_getfileattr fixture_attr
#define _dos_setfileattr(p,a) (!SetFileAttributesA(p,(a) ? (a) : FILE_ATTRIBUTE_NORMAL))
#define _dos_getftime(h,d,t) (1)
#define _dos_setftime(h,d,t) ((void)0)
#define _harderr(f) ((void)(f))
#define _hardresume(r) ((void)(r))
#define _HARDERR_FAIL 3
#undef int86
#undef int86x
#define int86(n,i,o) ((o)->w.ax = ((n) == 0x21 ? 6 : 0x0100))
#define int86x(n,i,o,s) ((o)->w.di = 0, (s)->es = 0)
#define intdos(i,o) fixture_intdos(o)
#define segread(s) memset(s, 0, sizeof(*(s)))
#undef MK_FP
#define MK_FP(s,o) ((void *)0)
'''

CFG = b"DEVICE=C:\\DOS\\HIMEM.SYS\r\n"
SYS = b"[boot]\r\nMouse.Drv = vendor.drv\r\n[boot.description]\r\nmouse.drv=Vendor\r\n"
HANDOFF_SYS = SYS.replace(b"Mouse.Drv = vendor.drv\r\n", b"")
WIN = b"[windows]\r\nload = clock.exe\r\n"


def ne(version=0, desc=b"Original", linked=False, module=b"MOUSE"):
    """An NE with a preloaded MOUSE segment, resident name and description."""
    start = 0x450 if linked else 0x40
    data = bytearray(start + (0xb0 if linked else 0xc0))
    data[:2] = b"MZ"
    struct.pack_into("<I", data, 0x3c, start)
    data[start:start + 2] = b"NE"
    for offset, word in {4: 0x50, 6: 2, 8: 0x4c if linked else 0,
                         0x1c: 1, 0x20: len(desc) + 4, 0x22: 0x40,
                         0x24: 0x48, 0x26: 0x48, 0x28: 0x54, 0x2c: 0 if linked else 0xa0,
                         0x32: 4, 0x3e: version}.items():
        struct.pack_into("<H", data, start + offset, word)
    struct.pack_into("<4H", data, start + 0x40, 0x4b if linked else 0xb, 4, 0x40, 4)
    names = bytes([len(module)]) + module + b"\0\0\0"
    data[start + 0x48:start + 0x48 + len(names)] = names
    names = bytes([len(desc)]) + desc + b"\0\0\0"
    if linked:
        data[0x400:0x402] = b"NE"
        struct.pack_into("<H", data, 0x408, start // 16)
        struct.pack_into("<H", data, 0x426, 0x40)
        data[0x440:0x449] = b"\x06KERNEL\0\0"
        data[0x4b0:0x4b4] = b"stub"
        data[0x4c0:0x4c2] = b"NE"
        struct.pack_into("<H", data, 0x4ec, (len(names) + 15) // 16)
        return bytes(data), names + bytes(-len(names) % 16)
    data[0xa0:0xa0 + len(names)] = names
    return bytes(data)


# Both synthetic families exercise the normal full-module identity check.
fixture_bin, fixture_ovl = ne(linked=True)
fixture_module = fixture_bin[0x450:0x4c0] + fixture_ovl
fixture_digest = ", ".join(f"0x{byte:02x}" for byte in hashlib.sha256(fixture_module).digest())
fixture_rows = " ".join(f'{{ 0x{version:04x}, "MOUSE", "Original", {len(fixture_module)}, '
                        f'{{ {fixture_digest} }} }},' for version in (0x0104, 0x0203))
(out / "entry.c").write_text(f"#define POINTER_FIXTURE_STUB_ROWS {fixture_rows}\n" + shim + source,
                            encoding="ascii")


# Use a separate catalogue for synthetic retired images. The installer still
# runs the production size and SHA-256 checks on each image.
retired = {"PLATMOU.DRV": RETIRED_MOUSE, "PLATWHL.EXE": RETIRED_WHEEL,
           "PLATMO12.DRV": ne(desc=OLD_DESCRIPTION)}
catalogue = out / "retired-fixture.txt"
catalogue.write_text("".join(f"{name} {len(data)} {hashlib.sha256(data).hexdigest()} -\n"
                             for name, data in retired.items()), encoding="ascii")
subprocess.run([sys.executable, "-B", str(host / "setup/retired.py"), str(catalogue),
                str(out / "retired.inc")], check=True)
for exe, flags in (("tpin", []), ("remove", ["-DUNINST"])):
    subprocess.run(["wcl386", "-q", "-bt=nt", "-I" + str(setup),
                    "-I" + str(Path(os.environ["WATCOM"]) / "h/nt"),
                    "-I" + str(host / "inc"), "-I.",
                    "-I" + str(host.parents[2] / "src/common/setup"), "-fe=" + exe + ".exe",
                    *flags, "entry.c", str(host / "setup/sha256.c")], cwd=out, check=True)

RELEASE = {"RDCMOU.DRV": ne(0x300, DESCRIPTION, module=b"RDCMOU"),
           "RDCMO12.DRV": ne(desc=DESCRIPTION, module=b"RDCMO12"),
           "RDCWHL.EXE": ne(0x300, b"RDC WinHID wheel helper 1.2.3.4", module=b"RDCWHL")}


def put(folder, name, data):
    (folder / name).write_bytes(data)


class Case:
    def __init__(self, root, early=False):
        self.root = root
        self.win = root / "WIN"
        self.system = self.win / "SYSTEM"
        self.media = root / "MEDIA"
        self.kit = root / "KIT"
        for directory in (self.system, self.media, self.kit):
            directory.mkdir(parents=True, exist_ok=True)
        put(root, "CONFIG.SYS", CFG)
        put(self.win, "WIN.INI", WIN)
        if early:
            bin_data, ovl_data = ne(linked=True)
            put(self.win, "WIN200.BIN", bin_data)
            put(self.win, "WIN200.OVL", ovl_data)
        else:
            put(self.win, "SYSTEM.INI", SYS)
            put(self.win, "WIN.COM", b"fixture")
            put(self.system, "USER.EXE", ne(0x300))
        self.pair()
        for name in ("PLAT.386", "PLATUNIN.EXE"):
            put(self.media, name, b"package")
        self.payload(self.kit)
        put(self.media, "tpin.exe", (out / "tpin.exe").read_bytes())

    def pair(self, version=0x123):
        core = bytearray(76)
        struct.pack_into("<H", core, 72, version)
        sys_data = bytearray.fromhex("66c706001057334342c7060410230166c70610106e000080c70606100008")
        struct.pack_into("<H", sys_data, 13, version)
        put(self.media, "PLATCORE.BIN", core)
        put(self.media, "PLATDRV.SYS", sys_data)

    def manifest(self, folder):
        rows = []
        for name in RELEASE:
            path = folder / name
            if path.exists():
                rows.append(f"{hashlib.sha256(path.read_bytes()).hexdigest()}  win1-3/{name}\r\n")
        put(folder.parent, "SHA256.TXT", "".join(rows).encode("ascii"))

    def payload(self, folder):
        for name, data in RELEASE.items():
            put(folder, name, data)
        self.manifest(folder)

    def allow_handoff(self):
        put(self.win, "SYSTEM.INI", HANDOFF_SYS)

    def snapshot(self):
        return {p.relative_to(self.root): p.read_bytes() if p.is_file() else None
                for p in self.root.rglob("*")}

    def run(self, remove=False, kit="KIT", yes=True, fail=None, console=None, drop=None, windows="/W:WIN", scan=None,
            stage="STAGE", cwd=None, win9x=False, measure=False, caller=False, fixture_payload=False, ps2_ready=False):
        exe = out / "remove.exe" if remove else self.media / "tpin.exe"
        args = [str(exe), windows, "/Y"] if yes else [str(exe), windows]
        if not remove:
            args += ["/FORCE"]
            if stage is not None:
                args.append(str(stage))
            if kit is not None:
                args += ["/WINHID:" + str(self.kit if cwd and kit == "KIT" else kit)]
        if caller:
            args += ["/caller:rdchid"]
        env = dict(os.environ)
        if measure:
            env["POINTER_MEASURE"] = "1"
        env["POINTER_ROOT"] = str(self.root)
        if win9x:
            env["POINTER_9X"] = "1"
        if ps2_ready:
            env["POINTER_PS2_READY"] = "1"
        if fixture_payload:
            env["POINTER_PAYLOAD"] = "1"
        if fail:
            env["POINTER_FAIL_RENAME"] = fail
        if console is not None:
            env["POINTER_CONSOLE"] = "1"
        if scan:
            env["PATH"] = str(scan)
        if drop:
            env["POINTER_DROP_SOURCE"] = str(drop)
        return subprocess.run(args, cwd=cwd or self.root, env=env, input=console or b"", stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, timeout=10)

    def value(self, section, key, filename="SYSTEM.INI"):
        from configparser import ConfigParser
        ini = ConfigParser(interpolation=None)
        ini.read(self.win / filename, encoding="ascii")
        return ini.get(section, key, fallback=None)


def refusal(case, **args):
    before = case.snapshot()
    result = case.run(**args)
    assert result.returncode and before == case.snapshot(), result.stdout
    return result


def ini_full(c):
    put(c.win, "SYSTEM.INI", HANDOFF_SYS + b";\r\n" * 3996)
    assert b"restore data" in refusal(c).stdout


def ini_oversize(c):
    put(c.win, "SYSTEM.INI", SYS.replace(b"vendor.drv", b"x" * 1024))
    assert b"restore data" in refusal(c).stdout


def restore_long(c):
    assert c.run().returncode == 0
    old = "x" * 1023
    put(c.win, "SYSTEM.INI", (c.win / "SYSTEM.INI").read_bytes().replace(b"OldMouse=", b"OldMouse=" + old.encode()))
    assert c.run(remove=True).returncode == 0 and c.value("boot", "mouse.drv") == old


def restore_long_9x(c):
    put(c.system, "USER.EXE", ne(0x400))
    old = b"x" * 1023
    put(c.win, "SYSTEM.INI", b"[boot]\r\nmouse.drv=platmou.drv\r\n[PLATDRV]\r\nOldMouse=" + old + b"\r\n")
    result = c.run(remove=True)
    assert result.returncode == 0 and c.value("boot", "mouse.drv") == old.decode(), result.stdout


def self_copy(c):
    c.payload(c.system)
    result = c.run(kit=r".\WIN\SYSTEM")
    assert result.returncode == 0, result.stdout
    assert c.value("PLATDRV", "MouseFile") == "keep"
    assert c.value("PLATDRV", "WheelFile") == "keep"
    assert c.run(remove=True).returncode == 0
    assert (c.system / "RDCMOU.DRV").read_bytes() == RELEASE["RDCMOU.DRV"]
    assert (c.system / "RDCWHL.EXE").read_bytes() == RELEASE["RDCWHL.EXE"]


def publication(c):
    result = refusal(c, fail="WIN200.OVL")
    assert b"Cannot publish" in result.stdout and b"WIN200.OVL" in result.stdout, result.stdout


def ownership(c):
    mouse = ne(0x300, b"RDC WinHID mouse driver 1.2.3.3", module=b"RDCMOU")
    wheel = ne(0x300, b"RDC WinHID wheel helper 1.2.3.3", module=b"RDCWHL")
    put(c.system, "RDCMOU.DRV", mouse)
    put(c.system, "RDCWHL.EXE", wheel)
    c.allow_handoff()
    put(c.win, "WIN.INI", b"[windows]\r\nload=RDCWHL.EXE,clock.exe\r\n")
    assert c.run().returncode == 0 and c.run(remove=True).returncode == 0
    assert (c.system / "RDCMOU.DRV").read_bytes() == mouse
    assert (c.system / "RDCWHL.EXE").read_bytes() == RELEASE["RDCWHL.EXE"]
    assert (c.system / "RDCWHL.WPB").read_bytes() == wheel
    assert c.value("boot", "mouse.drv") is None
    assert c.value("windows", "load", "WIN.INI") == "RDCWHL.EXE,clock.exe"


def target_missing(c):
    (c.win / "WIN200.OVL").unlink()
    assert b"restore data" in refusal(c).stdout


def bad_ne(c):
    put(c.kit, "RDCMO12.DRV", b"invalid driver")
    assert b"kit validation" in refusal(c).stdout


def backup_missing(c):
    result = c.run()
    assert result.returncode == 0, result.stdout
    for ext in ("WPO", "WPB"):
        path = c.win / ("WIN200." + ext)
        data = path.read_bytes()
        path.unlink()
        assert path.name.encode() in refusal(c, remove=True).stdout
        path.write_bytes(data)


def downgrade(c):
    assert c.run().returncode == 0
    c.pair(0x122)
    refusal(c)


def quoted_load(c):
    load = b'"C:\\Program Files\\clock.exe","C:\\MY TOOLS\\RDCWHL.EXE",  other.exe'
    put(c.win, "WIN.INI", b"[windows]\r\nload=" + load + b"\r\n")
    assert c.run().returncode == 0
    assert '"C:\\Program Files\\clock.exe"' in c.value("windows", "load", "WIN.INI")
    assert c.run(remove=True).returncode == 0
    assert c.value("windows", "load", "WIN.INI") == load.decode()


def kit_path(c):
    result = c.run(kit="KIT\\\\")
    assert result.returncode == 0, result.stdout


def bare_drive(c):
    c.payload(c.root)
    result = c.run(kit=c.root.drive)
    assert result.returncode == 0, result.stdout


def prompt_retry(c):
    result = c.run(kit=None, yes=False, console=b"x" * 200 + b'\r\nwrong\r\n"KIT\\"\r\n')
    assert result.returncode == 0 and b"too long" in result.stdout, result.stdout
    assert b"wrong" in result.stdout, result.stdout


def kit_missing(c):
    for name in ("RDCMOU.DRV", "RDCMO12.DRV", "RDCWHL.EXE"):
        (c.kit / name).unlink()
        assert name.encode() in refusal(c).stdout
        c.payload(c.kit)


def kit_staged(c):
    result = c.run(drop=c.kit / "RDCWHL.EXE")
    assert result.returncode == 0, result.stdout
    assert (c.kit / "RDCWHL.EXE").read_bytes() == RELEASE["RDCWHL.EXE"]
    assert (c.system / "RDCWHL.EXE").read_bytes() == RELEASE["RDCWHL.EXE"]


def kit_siblings(c):
    sibling = c.root / "win1-3"
    c.kit.rename(sibling)
    for folder in (sibling,):
        if not folder.exists():
            folder.parent.mkdir()
            sibling.rename(folder)
        result = c.run(kit=None)
        assert result.returncode == 0, result.stdout
        assert (c.system / "RDCWHL.EXE").read_bytes() == RELEASE["RDCWHL.EXE"]
        assert c.run(remove=True).returncode == 0


def config_full(c):
    put(c.root, "CONFIG.SYS", CFG + b";\r\n" * 3999)
    refusal(c)


def win_full(c):
    put(c.win, "WIN.INI", WIN + b";\r\n" * 3998)
    assert b"restore data" in refusal(c).stdout


def system_bad(c):
    put(c.win, "SYSTEM.INI", HANDOFF_SYS + b";" * 2048)
    assert b"restore data" in refusal(c).stdout


def backup_changed(c):
    result = c.run()
    assert result.returncode == 0, result.stdout
    wpb = c.win / "WIN200.WPB"
    wpb.write_bytes(wpb.read_bytes() + b"extra")
    refusal(c, remove=True)


def live_changed(c):
    result = c.run()
    assert result.returncode == 0, result.stdout
    ovl = c.win / "WIN200.OVL"
    ovl.write_bytes(ovl.read_bytes() + b"extra")
    refusal(c, remove=True)


def verify_link(c, stem):
    original_bin = (c.win / (stem + ".BIN")).read_bytes()
    original_ovl = (c.win / (stem + ".OVL")).read_bytes()
    result = c.run()
    assert result.returncode == 0, result.stdout
    assert mouse_description(c, stem) == DESCRIPTION
    linked = c.snapshot()
    assert c.run().returncode == 0
    assert c.snapshot() == linked
    result = c.run(remove=True)
    assert result.returncode == 0, result.stdout
    assert not (c.win / (stem + ".WPO")).exists()
    assert (c.win / (stem + ".BIN")).read_bytes() == original_bin
    assert (c.win / (stem + ".OVL")).read_bytes() == original_ovl


def real_link(c):
    verify_link(c, "WIN200")


def real_link_1x(c):
    for ext in ("BIN", "OVL"):
        (c.win / ("WIN200." + ext)).rename(c.win / ("WIN100." + ext))
    verify_link(c, "WIN100")


def upgrade(c):
    put(c.system, "PLATMOU.DRV", RETIRED_MOUSE)
    put(c.win, "SYSTEM.INI", SYS.replace(b"vendor.drv", b"platmou.drv") +
        b"[PLATDRV]\r\nOldMouse=vendor.drv\r\nOldMouseDesc=Vendor\r\n")
    stage = c.root / "PREVIOUS"
    stage.mkdir()
    put(stage, "PLATWHL.EXE", RETIRED_WHEEL)
    put(c.root, "CONFIG.SYS", CFG + f"DEVICE={stage}\\PLATDRV.SYS\r\n".encode("ascii"))
    put(c.win, "WIN.INI", WIN.replace(b"clock.exe", str(stage / "PLATWHL.EXE").encode("ascii") + b",clock.exe"))
    assert c.run().returncode == 0
    assert not (stage / "PLATWHL.EXE").exists()
    assert "PLATWHL" not in c.value("windows", "load", "WIN.INI").upper()
    assert c.run(remove=True).returncode == 0
    assert c.value("boot", "mouse.drv") == "vendor.drv"
    assert not (c.system / "PLATMOU.DRV").exists()


def wrong_retired_hash(c):
    put(c.system, "PLATMOU.DRV", bytes(len(RETIRED_MOUSE)))
    put(c.win, "SYSTEM.INI", SYS.replace(b"vendor.drv", b"platmou.drv") +
        b"[PLATDRV]\r\nOldMouse=vendor.drv\r\nOldMouseDesc=Vendor\r\n")
    before = (c.win / "SYSTEM.INI").read_bytes()
    result = c.run()
    assert result.returncode == 0 and b"the driver chosen in Setup stays" in result.stdout
    assert (c.win / "SYSTEM.INI").read_bytes() == before
    assert (c.system / "PLATMOU.DRV").read_bytes() == bytes(len(RETIRED_MOUSE))


def empty_restore(c):
    put(c.win, "SYSTEM.INI", b"[boot]\r\n[boot.description]\r\n")
    assert c.run().returncode == 0
    assert c.run(remove=True).returncode == 0
    assert c.value("boot", "mouse.drv") is None
    assert c.value("boot.description", "mouse.drv") is None


def redirected(c):
    result = c.run(kit=None, yes=False)
    assert result.returncode and b"Enter to cancel" not in result.stdout, result.stdout


def repeat(c):
    assert c.run().returncode == 0
    assert c.value("boot", "mouse.drv") == "rdcmou.drv"
    assert c.value("windows", "load", "WIN.INI").upper().count("RDCWHL.EXE") == 1
    before = c.snapshot()
    assert c.run().returncode == 0
    assert before == c.snapshot()
    assert c.run(remove=True).returncode == 0
    assert c.value("boot", "mouse.drv") is None
    assert c.value("boot.description", "mouse.drv") == "Vendor"
    assert c.value("windows", "load", "WIN.INI") == "clock.exe"


def docs(_):
    guide = (host.parents[2] / "docs/using/platdos.md").read_text(encoding="ascii")
    roadmap = (host.parents[2] / "docs/roadmap.md").read_text(encoding="ascii").split("10.2", 1)[1]
    for user_detail in ("through 3.x, a mouse driver chosen", "PLATOWN.LST", "/NOWIN",
                        "staging folder", "separate runs", "winhid\nownership marker"):
        assert user_detail in guide, user_detail
    for pending in ("Slice 1b", "fixed drives", "unverifiable earlier linked", "one transaction",
                    "Slice 1c", "/caller:rdchid", "result file", "dependants"):
        assert pending in roadmap.split("10.3a", 1)[0], pending


def mouse_description(c, stem):
    bin_data = (c.win / (stem + ".BIN")).read_bytes()
    ovl = (c.win / (stem + ".OVL")).read_bytes()
    word = lambda off: struct.unpack_from("<H", bin_data, off)[0]
    pos = 0x400
    while bin_data[pos:pos + 2] == b"NE":
        start = pos + word(pos + 0x26)
        n = bin_data[start]
        if bin_data[start + 1:start + 1 + n] == b"MOUSE":
            start = word(pos + 0x2c) * 16
            return ovl[start + 1:start + 1 + ovl[start]]
        pos = word(pos + 8) * 16
        if not pos:
            break
    raise AssertionError("Linked MOUSE module missing")


def no_386(c):
    (c.media / "PLAT.386").unlink()
    result = c.run()
    assert result.returncode == 0 and c.value("boot", "mouse.drv") == "rdcmou.drv", result.stdout


def downgrade_dos(c):
    assert c.run().returncode == 0
    c.pair(0x122)
    assert b"DOS pair" in refusal(c, windows="/NOWIN").stdout
    c.other = c.root / "OTHER"
    shutil.copytree(c.win, c.other)
    put(c.other, "SYSTEM.INI", SYS)
    assert b"DOS pair" in refusal(c, windows="/W:OTHER").stdout


def downgrade_owner(c):
    assert c.run().returncode == 0
    for name in ("PLATDRV.SYS", "PLATCORE.BIN"):
        (c.root / "STAGE" / name).unlink()
    c.pair(0x122)
    assert b"DOS pair" in refusal(c, windows="/NOWIN", scan=c.win).stdout


def missing_restore_keys(c):
    assert c.run().returncode == 0
    system = c.win / "SYSTEM.INI"
    saved = system.read_bytes()
    for key in (b"OldMouse", b"OldMouseDesc"):
        system.write_bytes(re.sub(rb"(?m)^" + key + rb"=.*\r\n", b"", saved))
        assert b"restore data" in refusal(c, remove=True).stdout


def foreign_driver(c):
    put(c.kit, "RDCMO12.DRV", ne(desc=b"Vendor mouse driver", module=b"RDCMO12"))
    c.manifest(c.kit)
    assert b"kit validation" in refusal(c).stdout


def independent_driver(c):
    ovl = c.win / "WIN200.OVL"
    put(c.win, ovl.name, bytes([len(DESCRIPTION)]) + DESCRIPTION + b"\0\0\0")
    image = c.win / "WIN200.BIN"
    data = bytearray(image.read_bytes())
    struct.pack_into("<H", data, 0x47c, 0)  # Linked nonresident names at OVL offset zero.
    struct.pack_into("<H", data, 0x470, len(DESCRIPTION) + 4)
    image.write_bytes(data)
    original = image.read_bytes(), ovl.read_bytes()
    result = c.run()
    assert result.returncode == 0, result.stdout
    assert (image.read_bytes(), ovl.read_bytes()) == original
    assert c.run(remove=True).returncode == 0


def old_optional(c):
    c.pair(0x122)
    original = (c.win / "WIN200.BIN").read_bytes()
    result = c.run(kit=None)
    assert result.returncode == 0 and b"PLATDRV.SYS" in (c.root / "CONFIG.SYS").read_bytes(), result.stdout
    assert (c.win / "WIN200.BIN").read_bytes() == original


def legacy_install(c):
    c.pair(0x122)
    put(c.media, "PLATMO12.DRV", retired["PLATMO12.DRV"])
    result = c.run(kit=None)
    assert result.returncode == 0, result.stdout
    assert mouse_description(c, "WIN200") == OLD_DESCRIPTION
    (c.win / "WIN200.WPM").unlink()
    put(c.root / "STAGE", "PLATMO12.DRV", retired["PLATMO12.DRV"])



def legacy_restore(c):
    originals = [(c.win / ("WIN200." + ext)).read_bytes() for ext in ("BIN", "OVL")]
    legacy_install(c)
    result = c.run(remove=True)
    assert result.returncode == 0, result.stdout
    assert [(c.win / ("WIN200." + ext)).read_bytes() for ext in ("BIN", "OVL")] == originals


def legacy_invalid(c):
    legacy_install(c)
    bin_data, ovl_data = ne(linked=True, desc=b"Unrelated")
    put(c.win, "WIN200.WPB", bin_data)
    put(c.win, "WIN200.WPO", ovl_data)
    assert b"restore data" in refusal(c, remove=True).stdout


def equivalent_wheel(c):
    assert c.run().returncode == 0
    ini = c.win / "WIN.INI"
    ini.write_bytes(re.sub(rb"[A-Za-z]:[^ ,\r\n]*\\RDCWHL\.EXE", b"RDCWHL.EXE", ini.read_bytes()))
    result = c.run(remove=True)
    assert result.returncode == 0, result.stdout
    assert "RDCWHL" not in (c.value("windows", "load", "WIN.INI") or "").upper()
    assert not (c.system / "RDCWHL.EXE").exists()


def wheel_9x(c):
    put(c.system, "USER.EXE", ne(0x400))
    put(c.system, "PLATWHL.EXE", RETIRED_WHEEL)
    put(c.win, "WIN.INI", b'[windows]\r\nload=PLATWHL.EXE clock.exe\r\n')
    result = c.run(remove=True)
    assert result.returncode == 0, result.stdout
    assert "PLATWHL" not in c.value("windows", "load", "WIN.INI")


def long_media_sibling(c):
    folder = c.root / ("X" * (104 - len(str(c.root)))) / "MEDIA"
    folder.parent.mkdir()
    c.media.rename(folder)
    c.media = folder
    target = folder.parent / "win1-3"
    c.kit.rename(target)
    c.manifest(target)
    result = c.run(kit=None)
    assert result.returncode == 0 and c.value("boot", "mouse.drv") == "rdcmou.drv", result.stdout


def draft_emissions(directory):
    strings = set()
    literal = r'"(?:\\.|[^"\\])*"'
    call = re.compile(r'\b(?:puts|printf|warn)\((?P<body>(?:' + literal +
                      r'|[^";])*)\);(?P<annotation>[ \t]*/\* DRAFT \*/)?')
    tokens = re.compile(literal + r'|/\* DRAFT \*/|\b(?:INSTEXE|UNINEXE|SYSFILE|PKG)\b|[?,:]')
    names = {"INSTEXE": "PLATINST.EXE", "UNINEXE": "PLATUNIN.EXE",
             "SYSFILE": "PLATDRV.SYS", "PKG": "PLAT"}
    for filename in ("pointer.h", "setupstage.h", "winsetup.c", "ps2import.h"):
        for match in call.finditer((directory / filename).read_text(encoding="ascii")):
            body = match["body"]
            if not match["annotation"] and "/* DRAFT */" not in body:
                continue
            message = ""
            for token in tokens.findall(body):
                if token == ",":
                    break
                if token == ":":
                    strings.add(" ".join(message.split()))
                    message = ""
                elif token.startswith('"'):
                    message += ast.literal_eval(token)
                elif token in names:
                    message += names[token]
            strings.update(" ".join(line.split()) for line in message.splitlines() if line.strip())
    return strings


def draft_strings(c):
    design = (host.parents[2] / "docs/testing/setup-s2-design.md").read_text(encoding="ascii")
    inventory = set(design.split("<!-- DOS DRAFT strings start -->\n", 1)[1]
                    .split("<!-- DOS DRAFT strings end -->", 1)[0].strip().splitlines()[1:-1])
    emissions = draft_emissions(setup)
    assert emissions == inventory, (sorted(emissions - inventory), sorted(inventory - emissions))
    for exe in (c.media / "tpin.exe", out / "remove.exe"):
        result = subprocess.run([str(exe), "/?"], cwd=c.root, stdout=subprocess.PIPE, timeout=10)
        assert result.returncode == 0, result.stdout
        help_lines = {" ".join(line.split()) for line in result.stdout.decode("ascii").splitlines()
                      if line.strip() and (line.startswith("Usage:") or line.startswith(" "))}
        assert help_lines and help_lines <= inventory, sorted(help_lines - inventory)


def unattended_prompt(c):
    result = refusal(c, kit=None, yes=True, console=b"KIT\r\n")
    assert b"Supply /WINHID:path" in result.stdout and b"Enter to cancel" not in result.stdout


def chosen_driver(c):
    for name in (b"vendor.drv", b"mouse.drv", b"serial.drv", b"RDCUMOUS.DRV"):
        put(c.win, "SYSTEM.INI", SYS.replace(b"vendor.drv", name))
        before = {p: p.read_bytes() for p in c.win.rglob("*") if p.is_file()}
        result = c.run(stage=None)
        assert result.returncode == 0 and b"the driver chosen in Setup stays" in result.stdout, result.stdout
        assert before == {p: p.read_bytes() for p in c.win.rglob("*") if p.is_file()}
    result = c.run(kit=None, stage=None)
    assert result.returncode == 0 and b"the driver chosen in Setup stays" in result.stdout


def owners_partial(c):
    other = c.root / "OTHER"
    shutil.copytree(c.win, other)
    assert c.run().returncode == 0
    assert c.run(windows="/W:OTHER").returncode == 0
    before = (c.root / "CONFIG.SYS").read_bytes()
    result = c.run(remove=True)
    assert result.returncode == 0 and b"OTHER" in result.stdout, result.stdout
    assert (c.root / "CONFIG.SYS").read_bytes() == before
    for name in ("PLATDRV.SYS", "PLATCORE.BIN", "PLATUNIN.EXE", "PLATOWN.LST"):
        assert (c.root / "STAGE" / name).exists(), name
    assert c.run(remove=True, windows="/W:OTHER").returncode == 0
    assert not (c.root / "STAGE" / "PLATDRV.SYS").exists()


def owner_restore_lost(c):
    assert c.run().returncode == 0
    for ext in ("WPM", "WPB", "WPO"):
        (c.win / ("WIN200." + ext)).unlink()
    result = refusal(c, remove=True)
    for ext in (b"WPM", b"WPB", b"WPO"):
        assert b"WIN200." + ext in result.stdout, result.stdout


def foreign_bytes(c):
    predecessor = ne(0x300, b"RDC WinHID mouse driver 1.2.3.3", module=b"RDCMOU")
    put(c.system, "RDCMOU.DRV", predecessor)
    assert c.run().returncode == 0
    for key, name in (("MouseHash", "RDCMOU.DRV"), ("WheelHash", "RDCWHL.EXE")):
        data = RELEASE[name]
        assert c.value("PLATDRV", key) == f"{len(data)} {hashlib.sha256(data).hexdigest()}"
    put(c.system, "RDCMOU.DRV", b"other mous")
    put(c.system, "RDCWHL.EXE", b"new wheel")
    for remove in (False, True):
        result = c.run(remove=remove)
        assert result.returncode == 0 and b"live file" in result.stdout, result.stdout
        assert (c.system / "RDCMOU.DRV").read_bytes() == b"other mous"
        assert (c.system / "RDCWHL.EXE").read_bytes() == b"new wheel"
        assert (c.system / "RDCMOU.WPB").read_bytes() == predecessor


def newer_winhid(c):
    files = {
        "RDCMOU.DRV": ne(0x200, b"RDC WinHID mouse driver 1.10.0.0", module=b"RDCMOU"),
        "RDCWHL.EXE": ne(0x200, b"RDC WinHID wheel helper 1.2.3.4", module=b"RDCWHL"),
    }
    for name, data in files.items():
        put(c.system, name, data)
    result = c.run()
    assert result.returncode == 0 and b"file kept" in result.stdout, result.stdout
    for name, data in files.items():
        assert (c.system / name).read_bytes() == data


def winhid_binding(c, ini=False):
    assert c.run().returncode == 0
    if ini:
        path = c.win / "SYSTEM.INI"
        path.write_bytes(path.read_bytes() + b"[RDCHID]\r\nInstalled=1\r\n")
    else:
        path = c.root / "CONFIG.SYS"
        path.write_bytes(path.read_bytes() + b"DEVICEHIGH=HID\\RDCHDRV.SYS\r\n")
    result = c.run(remove=True)
    assert result.returncode == 0, result.stdout
    assert c.value("boot", "mouse.drv") is None
    assert c.value("PLATDRV", "Pointer") is None
    assert not (c.system / "RDCMOU.DRV").exists()


def winhid_ini_binding(c):
    winhid_binding(c, ini=True)


def canonical_mouse(c):
    assert c.run().returncode == 0
    p = c.win / "SYSTEM.INI"
    p.write_bytes(re.sub(rb"(?im)^(mouse.drv\s*=\s*)rdcmou\.drv",
                         lambda m: m[1] + rb"SYSTEM\RDCMOU.DRV", p.read_bytes()))
    assert c.value("boot", "mouse.drv") == r"SYSTEM\RDCMOU.DRV"
    result = c.run(remove=True)
    assert result.returncode == 0 and c.value("boot", "mouse.drv") is None, result.stdout
    assert not (c.system / "RDCMOU.DRV").exists()



def owner_move(c):
    assert c.run().returncode == 0
    config = c.root / "CONFIG.SYS"
    config.write_bytes(CFG + b"DEVICE=STAGE\\PLATDRV.SYS\r\n")
    other = c.root / "OTHER"
    other.mkdir()
    result = c.run(windows="/NOWIN", stage=c.root / "MOVED", cwd=other)
    assert result.returncode == 0, result.stdout
    assert str(c.win).lower() in (c.root / "MOVED" / "PLATOWN.LST").read_text().lower()
    assert not (c.root / "STAGE" / "PLATOWN.LST").exists()
    assert c.run(remove=True).returncode == 0


def relative_owner_guard(c):
    assert c.run().returncode == 0
    config = c.root / "CONFIG.SYS"
    config.write_bytes(CFG + b"DEVICEHIGH=STAGE\\PLATDRV.SYS\r\n")
    for name in ("PLATDRV.SYS", "PLATCORE.BIN"):
        (c.root / "STAGE" / name).unlink()
    other = c.root / "OTHER"
    other.mkdir()
    c.pair(0x122)
    assert b"DOS pair" in refusal(c, windows="/NOWIN", stage=c.root / "MOVED", cwd=other).stdout


def late_legacy_owner(c):
    assert c.run().returncode == 0
    for name in ("PLATDRV.SYS", "PLATCORE.BIN", "PLATOWN.LST"):
        path = c.root / "STAGE" / name
        if path.exists():
            path.unlink()
    folders = []
    for i in range(17):
        folder = c.root / f"W{i}"
        shutil.copytree(c.win, folder)
        put(folder, "SYSTEM.INI", SYS)
        folders.append(folder)
    c.pair(0x122)
    scan = ";".join(str(p) for p in [*folders, c.win])
    assert b"DOS pair" in refusal(c, windows="/NOWIN", scan=scan).stdout


def unrelated_9x(c):
    assert c.run().returncode == 0
    other = c.root / "OTHER"
    shutil.copytree(c.win, other)
    put(other, "SYSTEM.INI", SYS)
    put(other / "SYSTEM", "USER.EXE", ne(0x400))
    (other / "INF").mkdir()
    c.pair(0x122)
    # The host fixture isolates the payload check for this DOS pair guard test.
    payload = c.media / "PLAT.VXD"
    payload.write_bytes(b"fake 9x payload")
    shutil.copyfile(host / "inf/PLATDEV.INF", c.media / "PLATDEV.INF")
    before = (c.root / "CONFIG.SYS").read_bytes()
    result = c.run(windows="/W:OTHER", stage=c.root / "NINE", win9x=True, scan=c.win)
    assert result.returncode == 0, result.stdout
    assert (c.root / "CONFIG.SYS").read_bytes() == before



def unreadable_owner(c):
    assert c.run().returncode == 0
    other = c.root / "OTHER"
    other.mkdir()
    (other / "PLATOWN.LST").mkdir()
    config = c.root / "CONFIG.SYS"
    config.write_bytes(config.read_bytes() + b"DEVICEHIGH=OTHER\\PLATDRV.SYS\r\n")
    assert b"Cannot read pointer owner list" in refusal(c, windows="/NOWIN").stdout
    assert b"Cannot read pointer owner list" in refusal(c, remove=True).stdout


def still_selected_mouse(c):
    assert c.run().returncode == 0
    path = c.win / "SYSTEM.INI"
    path.write_bytes(path.read_bytes().replace(b"OldMouse=\r\n", b"OldMouse=SYSTEM\\RDCMOU.DRV\r\n"))
    result = c.run(remove=True)
    assert result.returncode == 0, result.stdout
    assert c.value("boot", "mouse.drv") == r"SYSTEM\RDCMOU.DRV"
    assert (c.system / "RDCMOU.DRV").read_bytes() == RELEASE["RDCMOU.DRV"]


def invalid_kit_identity(c):
    sibling = c.root / "win1-3"
    sibling.mkdir()
    c.payload(sibling)
    for name, valid in RELEASE.items():
        for invalid in (b"text under a release name", valid[:66]):
            put(c.kit, name, invalid)
            c.manifest(c.kit)
            refusal(c)
        put(c.kit, name, valid)
    wrong = ne(0x300, b"Wrong description", module=b"RDCMOU")
    put(c.kit, "RDCMOU.DRV", wrong)
    c.manifest(c.kit)
    refusal(c)
    put(c.kit, "RDCMOU.DRV", RELEASE["RDCMOU.DRV"])
    c.manifest(c.kit)
    put(c.kit, "RDCWHL.EXE", RELEASE["RDCWHL.EXE"] + b"hash mismatch")
    refusal(c)
    c.payload(c.kit)
    refusal(c, kit="MISSING")
    (c.root / "SHA256.TXT").unlink()
    refusal(c)


def resource_only_module(c):
    image = c.win / "WIN200.BIN"
    data = bytearray(image.read_bytes())
    # The zero-segment module after MOUSE has an empty resource table.
    struct.pack_into("<3H", data, 0x4e2, 0x40, 0x40, 0x44)
    original = bytes(data) + struct.pack("<2H", 4, 0) + bytes(12)
    image.write_bytes(original)
    result = c.run()
    assert result.returncode == 0, result.stdout
    assert mouse_description(c, "WIN200") == DESCRIPTION
    assert c.run(remove=True).returncode == 0
    assert image.read_bytes() == original


def altered_stub(c):
    image = c.win / "WIN200.BIN"
    overlay = c.win / "WIN200.OVL"
    original_bin = image.read_bytes()
    original_ovl = overlay.read_bytes() + bytes(16)
    overlay.write_bytes(original_ovl)
    for path, offset, original in ((image, 0x4b0, original_bin),
                                   (overlay, len(original_ovl) - 17, original_ovl),
                                   (overlay, 1, original_ovl),
                                   (image, 0x4ec, original_bin)):
        changed = bytearray(original)
        if offset == 0x4ec:
            # Move the next module's OVL start one paragraph farther.
            changed[offset] += 1
        else:
            changed[offset] ^= 1
        path.write_bytes(changed)
        before = {p: p.read_bytes() for p in c.win.iterdir() if p.is_file()}
        result = c.run()
        assert result.returncode == 0 and b"the driver chosen in Setup stays" in result.stdout, result.stdout
        assert before == {p: p.read_bytes() for p in c.win.iterdir() if p.is_file()}
        path.write_bytes(original)


def small_independent(c):
    data, ovl = ne(desc=b"Independent pointer", linked=True)
    data = bytearray(data)
    struct.pack_into("<H", data, 0x492, 200)
    put(c.win, "WIN200.BIN", data)
    put(c.win, "WIN200.OVL", ovl)
    result = c.run()
    assert result.returncode == 0, result.stdout
    assert (c.win / "WIN200.BIN").read_bytes() == data
    assert (c.win / "WIN200.OVL").read_bytes() == ovl


def adopted_marker(c):
    assert c.run().returncode == 0
    live = (c.system / "RDCMOU.DRV").read_bytes()
    put(c.win, "RDCHOWN.INI", (
        "[RDCMOU]\r\nOwner=rdchid\r\nPath=SYSTEM\\RDCMOU.DRV\r\nVersion=1.2.3.4\r\n"
        f"Sha256={hashlib.sha256(live).hexdigest()}\r\n").encode("ascii"))
    before = {p: p.read_bytes() for p in c.win.rglob("*") if p.is_file()}
    result = c.run(remove=True)
    assert result.returncode == 0, result.stdout
    assert all(p.exists() and p.read_bytes() == data for p, data in before.items())


def tagged_owner(c):
    assert c.run().returncode == 0
    assert "by=platform" in (c.root / "STAGE" / "PLATOWN.LST").read_text()
    assert c.run(remove=True).returncode == 0
    put(c.system, "PLATMOU.DRV", RETIRED_MOUSE)
    put(c.win, "SYSTEM.INI", SYS.replace(b"vendor.drv", b"platmou.drv"))
    result = c.run(caller=True)
    assert result.returncode == 0, result.stdout
    assert "by=rdchid" in (c.root / "STAGE" / "PLATOWN.LST").read_text()
    assert c.value("PLATDRV", "MouseHash").endswith(hashlib.sha256(RELEASE["RDCMOU.DRV"]).hexdigest())
    assert c.value("PLATDRV", "WheelHash").endswith(hashlib.sha256(RELEASE["RDCWHL.EXE"]).hexdigest())


def stage_memory(c):
    data, ovl = ne(linked=True)
    put(c.win, "WIN200.BIN", data + bytes(512 * 1024))
    put(c.win, "WIN200.OVL", ovl + bytes(256 * 1024))
    other = c.root / "OTHER"
    shutil.copytree(c.win, other)
    for trees in (1, 2):
        result = c.run(measure=True, windows="/W:WIN" if trees == 1 else "/ALL",
                       scan=f"{c.win};{other}")
        assert result.returncode == 0, result.stdout
        row = re.search(rb"Staging image working bytes: (\d+), image handle: (\d+), plan: (\d+), target staging: (\d+)", result.stdout)
        assert row, result.stdout
        buffer, handle, plan, staging = map(int, row.groups())
        assert buffer == 4096 and handle <= 32 and plan < 8192 and staging > trees * 1500 * 1024, row.group()
        print(f"{trees} tree(s): {row.group().decode('ascii')}")
        assert c.run(remove=True, windows="/W:WIN", scan=f"{c.win};{other}").returncode == 0


def marker_conflicts(c):
    assert c.run().returncode == 0
    original = (c.system / "RDCMOU.DRV").read_bytes()
    before = (c.win / "SYSTEM.INI").read_bytes()
    marker = c.win / "RDCHOWN.INI"
    marker.mkdir()
    result = c.run(remove=True)
    assert result.returncode == 0 and b"unreadable winhid" in result.stdout, result.stdout
    assert (c.win / "SYSTEM.INI").read_bytes() == before
    marker.rmdir()
    put(c.win, marker.name, (
        "[RDCMOU]\r\nOwner=rdchid\r\nPath=SYSTEM\\RDCMOU.DRV\r\nVersion=9.9.9.9\r\n"
        f"Sha256={'0' * 64}\r\n").encode("ascii"))
    assert c.run(remove=True).returncode == 0
    assert (c.win / "SYSTEM.INI").read_bytes() == before
    assert (c.system / "RDCMOU.DRV").read_bytes() == original
    good = marker.read_bytes()
    for malformed in (good.replace(b"Version=9.9.9.9", b"Version=9.9"),
                      good.replace(b"[RDCMOU]", b"[RDCMOU"), good + good,
                      good.replace(b"9.9.9.9", b"65536.0.0.0"),
                      good.replace(b"SYSTEM\\RDCMOU", b"SYSTEM/RDCMOU"),
                      good.replace(b"SYSTEM\\RDCMOU", b"SYSTEM\\..\\SYSTEM\\RDCMOU"),
                      good + b"owner=rdchid\r\n",
                      good + b";" + b"x" * 259 + b"\r\n",
                      good.replace(b"0" * 64, b"A" * 64),
                      good + b"Binding=" + b"x" * 65 + b"\r\n"):
        marker.write_bytes(malformed)
        result = c.run(remove=True)
        assert result.returncode == 0 and b"unreadable winhid" in result.stdout, result.stdout
        assert (c.win / "SYSTEM.INI").read_bytes() == before


PLATFORM_ORIGIN = "[PLATFORM-I2C]\r\nOrigin=installed-by-winhid\r\nVersion=1.2.0.0\r\nPending=0\r\n"


def boot_marker(c):
    resident = b"winhid resident"
    put(c.root, "RDCHDRV.SYS", resident)
    marker = ("[RDCHDRV]\r\nOwner=rdchid\r\nPath=RDCHDRV.SYS\r\nVersion=1.2.3.4\r\n"
              f"Sha256={hashlib.sha256(resident).hexdigest()}\r\n"
              + PLATFORM_ORIGIN)
    put(c.root, "RDCHOWN.INI", marker.encode("ascii"))
    result = c.run(windows="/NOWIN")
    assert result.returncode == 0 and b"unreadable winhid" not in result.stdout, result.stdout
    driver = c.root / "STAGE" / "PLATDRV.SYS"
    assert driver.exists()
    result = c.run(remove=True)
    assert result.returncode == 0 and not driver.exists(), result.stdout
    assert (c.root / "RDCHDRV.SYS").read_bytes() == resident


def origin_path(c):
    assert c.run(windows="/NOWIN").returncode == 0
    driver = c.root / "STAGE" / "PLATDRV.SYS"
    marker = (PLATFORM_ORIGIN
              + "Owner=rdchid\r\nPath=STAGE\\PLATDRV.SYS\r\n"
              + f"Sha256={hashlib.sha256(driver.read_bytes()).hexdigest()}\r\n")
    put(c.root, "RDCHOWN.INI", marker.encode("ascii"))
    result = c.run(remove=True)
    assert result.returncode == 0 and not driver.exists(), result.stdout


def plat386_marker(c):
    put(c.win, "RDCHOWN.INI", (
        "[PLAT386]\r\nOwner=rdchid\r\nPath=SYSTEM\\PLAT.386\r\nVersion=0.3.0.0\r\n"
        f"Sha256={'0' * 64}\r\n[UNKNOWN]\r\nPath=SYSTEM.INI\r\n").encode("ascii"))
    result = c.run()
    assert result.returncode == 0 and b"unreadable winhid" not in result.stdout, result.stdout
    assert c.value("boot", "mouse.drv").lower() == "rdcmou.drv"


def binding_9x_marker(c):
    put(c.system, "USER.EXE", ne(0x400))
    mouse = RELEASE["RDCMOU.DRV"]
    put(c.system, "RDCMOU.DRV", mouse)
    put(c.system, "PLATPS.REG", b"invalid legacy restore")
    put(c.win, "SYSTEM.INI", SYS.replace(b"vendor.drv", b"rdcmou.drv")
        + b"[386Enh]\r\ndevice=plat.vxd\r\n")
    digest = hashlib.sha256(mouse).hexdigest()
    marker = ("[RDCMOU]\r\nOwner=rdchid\r\nPath=SYSTEM\\RDCMOU.DRV\r\nVersion=0.1.0.0\r\n"
              f"Sha256={digest}\r\nBinding=system.ini boot mouse.drv\r\n"
              "[BINDING-9X]\r\nOwner=rdchid\r\nBinding=mousedrv:RDCMOU.DRV\r\n"
              f"Path=SYSTEM\\RDCMOU.DRV\r\nSha256={digest}\r\n" + PLATFORM_ORIGIN)
    put(c.win, "RDCHOWN.INI", marker.encode("ascii"))
    result = c.run(remove=True)
    assert result.returncode == 0 and b"keeps the current PS/2 binding" in result.stdout, result.stdout
    assert (c.system / "PLATPS.REG").exists()
    assert c.value("boot", "mouse.drv") == "rdcmou.drv"
    assert c.value("386Enh", "device") is None

    for stale in (marker.replace("Binding=mousedrv:RDCMOU.DRV", "Binding=mousedrv:OTHER.DRV"),
                  marker.replace(f"Path=SYSTEM\\RDCMOU.DRV\r\nSha256={digest}",
                                 f"Path=SYSTEM\\RDCMOU.DRV\r\nSha256={'0' * 64}")):
        put(c.win, "RDCHOWN.INI", stale.encode("ascii"))
        result = c.run(remove=True, ps2_ready=True)
        assert result.returncode == 0 and b"fixture PS/2 import" in result.stdout, result.stdout

    device = r"Root\*PNP0F13\0000"
    enum_key = r"HKEY_LOCAL_MACHINE\Enum" + "\\" + device
    put(c.system, "ENUM.REG", f"REGEDIT4\r\n\r\n[{enum_key}]\r\n".encode("ascii"))
    device_marker = marker.replace("Binding=mousedrv:RDCMOU.DRV", f"Binding=devnode:{device}")
    put(c.win, "RDCHOWN.INI", device_marker.encode("ascii"))
    result = c.run(remove=True)
    assert result.returncode == 0 and b"keeps the current PS/2 binding" in result.stdout, result.stdout
    put(c.win, "RDCHOWN.INI", device_marker.replace(device, device + "1").encode("ascii"))
    result = c.run(remove=True, ps2_ready=True)
    assert result.returncode == 0 and b"fixture PS/2 import" in result.stdout, result.stdout
    assert not (c.system / "PLATPB.$$$").exists()


def zero_image_write(c):
    content = b"keep bytes beyond the cursor"
    put(c.root, "IMAGE.BIN", content)
    result = subprocess.run([str(out / "tpin.exe"), "--zero-write"], cwd=c.root)
    assert result.returncode == 0, result.returncode
    assert (c.root / "IMAGE.BIN").read_bytes() == content


def wheel_surviving(c):
    assert c.run().returncode == 0
    ini = c.win / "WIN.INI"
    ini.write_bytes(ini.read_bytes().replace(b"[windows]\r\n", b"[windows]\r\nrun=RDCWHL\r\n"))
    result = c.run(remove=True)
    assert result.returncode == 0 and b"wheel helper kept" in result.stdout, result.stdout
    assert (c.system / "RDCWHL.EXE").exists()
    assert "RDCWHL" not in (c.value("windows", "load", "WIN.INI") or "").upper()


def wheel_other_tree(c):
    assert c.run().returncode == 0
    other = c.root / "OTHER"
    shutil.copytree(c.win, other)
    put(other, "WIN.INI", b"[windows]\r\nrun=C:\\TOOLS\\RDCWHL.COM\r\n")
    result = c.run(remove=True, scan=other)
    assert result.returncode == 0 and (c.system / "RDCWHL.EXE").exists(), result.stdout


def legacy_wheel_case(c, second_load):
    c.pair()
    other = c.root / "OTHER"
    shutil.copytree(c.win, other)
    stage = c.root / "STAGE"
    stage.mkdir()
    helper = stage / "PLATWHL.EXE"
    helper.write_bytes(RETIRED_WHEEL)
    put(c.root, "CONFIG.SYS", b"DEVICE=STAGE\\PLATDRV.SYS\r\n")
    for tree, token in ((c.win, str(stage / "." / "PLATWHL.EXE")), (other, second_load)):
        put(tree / "SYSTEM", "PLATMOU.DRV", RETIRED_MOUSE)
        put(tree, "SYSTEM.INI", SYS.replace(b"vendor.drv", b"platmou.drv"))
        put(tree, "WIN.INI", f"[windows]\r\nload={token}\r\n".encode("ascii"))
    # Spell the first path with an extra component to exercise canonical resolution.
    put(c.win, "WIN.INI", f"[windows]\r\nload={stage}\\.\\PLATWHL.EXE\r\n".encode("ascii"))
    scan = f"{c.win};{other}"
    return helper, c.run(windows="/ALL", scan=scan)


def legacy_wheel_shared(c):
    helper, result = legacy_wheel_case(c, str(c.root / "STAGE" / "PLATWHL.EXE"))
    assert result.returncode == 0 and not helper.exists(), result.stdout
    assert "PLATWHL" not in c.value("windows", "load", "WIN.INI").upper()


def legacy_wheel_unowned(c):
    helper, result = legacy_wheel_case(c, r"C:\UNRELATED\PLATWHL.EXE")
    assert result.returncode == 0 and helper.exists(), result.stdout


def legacy_wheel_not_found(c):
    c.pair()
    stage = c.root / "STAGE"
    stage.mkdir()
    put(stage, "PLATWHL.EXE", RETIRED_WHEEL)
    put(c.root, "CONFIG.SYS", b"DEVICE=STAGE\\PLATDRV.SYS\r\n")
    put(c.system, "PLATMOU.DRV", RETIRED_MOUSE)
    put(c.win, "SYSTEM.INI", SYS.replace(b"vendor.drv", b"platmou.drv"))
    result = c.run()
    assert result.returncode == 0 and (stage / "PLATWHL.EXE").exists(), result.stdout


def legacy_after_sixteen(c):
    scan = []
    for index in range(18):
        tree = c.root / f"W{index}"
        shutil.copytree(c.win, tree)
        scan.append(str(tree))
    put(tree, "SYSTEM.INI", SYS.replace(b"vendor.drv", b"platmou.drv"))
    put(tree / "SYSTEM", "PLATMOU.DRV", RETIRED_MOUSE)
    result = refusal(c, windows="/NOWIN", scan=";".join(scan))
    assert b"W17" in result.stdout and b"/ALL" in result.stdout, result.stdout
    result = c.run(windows="/ALL", scan=";".join(scan))
    assert result.returncode == 0, result.stdout
    assert b"rdcmou.drv" in (tree / "SYSTEM.INI").read_bytes()



def offline_9x_rollback(c):
    put(c.system, "USER.EXE", ne(0x400))
    (c.win / "INF").mkdir()
    put(c.media, "PLAT.VXD", b"test payload")
    shutil.copyfile(host / "inf/PLATDEV.INF", c.media / "PLATDEV.INF")
    before = c.snapshot()
    result = c.run(fail=r"SYSTEM\PLAT.VXD", fixture_payload=True)
    assert result.returncode and c.snapshot() == before and b"Cannot publish" in result.stdout, result.stdout
    result = c.run(stage=c.system, fixture_payload=True)
    assert result.returncode == 0 and (c.system / "PLAT.VXD").exists(), result.stdout
    assert c.value("386Enh", "device") == "plat.vxd"


def legacy_mouse_cleanup(c):
    put(c.win, "SYSTEM.INI", SYS.replace(b"vendor.drv", b"platmou.drv"))
    put(c.system, "PLATMOU.DRV", b"someone else's driver")
    win = b"[windows]\r\nload=clock.exe\r\n[WinWheel]\r\nLines=3\r\nInvert=1\r\nExtra=1\r\n"
    put(c.win, "WIN.INI", win)
    result = c.run(remove=True)
    assert result.returncode == 0, result.stdout
    assert (c.system / "PLATMOU.DRV").exists()
    assert c.value("WinWheel", "Lines", "WIN.INI") is None
    assert c.value("WinWheel", "Invert", "WIN.INI") == "1"
    assert c.value("WinWheel", "Extra", "WIN.INI") == "1"


def legacy_outside(c):
    other = c.root / "OLD"
    shutil.copytree(c.win, other)
    put(other, "SYSTEM.INI", SYS.replace(b"vendor.drv", b"platmou.drv"))
    put(other / "SYSTEM", "PLATMOU.DRV", RETIRED_MOUSE)
    put(c.root, "CONFIG.SYS", b"DEVICE=OLD\\PLATDRV.SYS\r\n")
    result = refusal(c, windows="/NOWIN")
    assert b"OLD" in result.stdout and b"/W:" in result.stdout and b"/ALL" in result.stdout


def legacy_evidence(c):
    legacy_install(c)
    (c.root / "STAGE" / "PLATMO12.DRV").unlink()
    result = refusal(c, remove=True)
    assert b"earlier PLATMO12.DRV" in result.stdout and b"staging folder" in result.stdout


def mixed_selection(c):
    other = c.root / "OTHER"
    shutil.copytree(c.win, other)
    put(other / "SYSTEM", "USER.EXE", ne(0x400))
    result = refusal(c, windows="/ALL", scan=f"{c.win};{other}")
    assert b"separate runs" in result.stdout, result.stdout


def ps2_bad_backup(c):
    put(c.system, "USER.EXE", ne(0x400))
    put(c.system, "PLATPS.REG", b"invalid legacy restore")
    result = refusal(c, remove=True)
    assert b"PS/2 restore is not ready" in result.stdout, result.stdout


def ps2_publication_order(c):
    put(c.system, "USER.EXE", ne(0x400))
    for suffix in ("PRE", "REG", "BAK"):
        put(c.system, "PLATPS." + suffix, b"restore evidence")
    assert c.run(windows="/NOWIN").returncode == 0
    result = refusal(c, remove=True, fail="CONFIG.SYS", ps2_ready=True)
    assert b"fixture PS/2 readiness" in result.stdout and b"Cannot publish" in result.stdout
    assert b"fixture PS/2 import" not in result.stdout


def authoritative_kit(c):
    sibling = c.root / "win1-3"
    shutil.copytree(c.kit, sibling)
    c.manifest(sibling)
    assert b"MISSING" in refusal(c, kit="MISSING").stdout
    assert c.run(kit=None).returncode == 0

def retained_driver_warning(c):
    put(c.win, "SYSTEM.INI", SYS)
    result = c.run()
    assert result.returncode == 0, result.stdout
    assert b"vendor.drv gets no pointer motion with this DOS pair" in result.stdout
    assert b"Windows Setup" in result.stdout

failed = 0
for test in (wheel_surviving, wheel_other_tree, legacy_wheel_shared, legacy_wheel_unowned,
             legacy_wheel_not_found, legacy_after_sixteen, offline_9x_rollback, legacy_mouse_cleanup, legacy_outside,
             legacy_evidence, mixed_selection, ps2_bad_backup, ps2_publication_order, authoritative_kit, retained_driver_warning, invalid_kit_identity, resource_only_module, altered_stub, small_independent, adopted_marker, tagged_owner, stage_memory, marker_conflicts, boot_marker, origin_path, plat386_marker, binding_9x_marker, zero_image_write, chosen_driver, owners_partial, owner_restore_lost, foreign_bytes,
             newer_winhid, winhid_binding, winhid_ini_binding, canonical_mouse, still_selected_mouse,
             owner_move, relative_owner_guard, unreadable_owner,
             late_legacy_owner, unrelated_9x, ini_full, ini_oversize, restore_long, restore_long_9x, self_copy, publication, ownership,
             target_missing, bad_ne, backup_missing, downgrade, quoted_load, kit_path, real_link, real_link_1x,
             upgrade, redirected, bare_drive, prompt_retry, kit_missing, kit_staged, kit_siblings, config_full,
             win_full, system_bad, backup_changed, live_changed, repeat, docs, no_386, downgrade_dos, missing_restore_keys, foreign_driver,
             independent_driver, old_optional, legacy_invalid, equivalent_wheel, wheel_9x, long_media_sibling,
             wrong_retired_hash, empty_restore, legacy_restore, downgrade_owner, draft_strings, unattended_prompt):
    if len(sys.argv) > 2 and test.__name__ not in sys.argv[2:]:
        continue
    with tempfile.TemporaryDirectory(dir=out) as directory:
        assert len(str(Path(directory) / "STAGE")) <= 60, directory
        case = Case(Path(directory), test in (legacy_evidence, resource_only_module, altered_stub, small_independent, stage_memory, owner_restore_lost, publication, target_missing, bad_ne, backup_missing, backup_changed, live_changed, real_link, real_link_1x,
                                              foreign_driver, independent_driver, old_optional, legacy_invalid, legacy_restore))
        if (case.win / "SYSTEM.INI").exists() and test is not chosen_driver:
            case.allow_handoff()
        try:
            test(case)
        except (AssertionError, OSError, ValueError) as exc:
            print(f"FAIL {test.__name__}: {exc}", flush=True)
            failed += 1
        else:
            print(f"PASS {test.__name__}", flush=True)
sys.exit(bool(failed))
