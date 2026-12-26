"""Run Setup's 9x preflight and bounded version checks on the host."""
from pathlib import Path
import re
import struct
import subprocess
import sys

setup = Path(__file__).resolve().parents[1] / "setup"
source = (setup / "winsetup.c").read_text(encoding="ascii")
ini_source = (setup / "setupini.h").read_text(encoding="ascii")
installed_copy = source[source.index("static int inf_copy("):
                        source.index("/* Save the original file state before the copy")]
line_limit = re.search(r"^#define LMAX\s+(\d+)", ini_source, re.M)[1]
out = Path(sys.argv[1]).resolve()
out.mkdir(exist_ok=True)
helpers = source.split("static unsigned w9x_le16", 1)[1].split("\n#else", 1)[0]
helpers = "static unsigned w9x_le16" + helpers
main = source.split("int main(int argc, char **argv)", 1)[1]
if main.index("w9x_preflight(") > main.index("make_dir(dir,"):
    raise SystemExit("Setup must preflight before creating the staging directory")
path_helpers = (source[source.index("static int join("):source.index("static void dir_of(")] +
                source[source.index("static int w9x_path("):source.index("#define WV_1X")])
harness = r"""
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>
#include <direct.h>
#define PMAX 128
static int exists(const char *path);
#define present exists
#define isdir(path) 0
#include "setupini.h"
#define INSTEXE "SETUP"
#define W4G "WIN4G.VXD"
#define PLAT_FIRST_REDUCED_FILE_VERSION 0x0000000200000000ULL
#define IS9X(w) 1
struct winst { char dir[PMAX]; unsigned live_copies; };
static struct winst wins[] = {{"target"}};
static int nwins = 1, warnings, writes_before_warning, copies;
static const struct { const char *name; int where; } w9xfiles[] = {
    { "PLAT.VXD", 11 }, { "PLATDEV.INF", 17 }, { "WIN4G.VXD", 11 }, { NULL, 0 }
};
static void win4g_save(TEXT *t, const char *win) { (void)t; (void)win; }
static void w9x_dev_install(TEXT *t, const char *win, int pending)
{ (void)t; (void)win; (void)pending; }
static struct change { char tmp[PMAX]; } change;
typedef struct { int unused; } IMAGE;
static int win9x_box;
static struct change *planned_change(const char *path) { (void)path; return change.tmp[0] && strstr(path, "PLATDEV.INF") ? &change : NULL; }
static int image_load(IMAGE *img, const char *path) { (void)img; (void)path; return -1; }
static int image_free(IMAGE *img) { (void)img; return 0; }
static int plan_open(const char *path, IMAGE *img) { (void)img; strcpy(change.tmp, path); return 0; }
static int plan_text(TEXT *t, const char *path) { (void)t; (void)path; return 0; }
static int ini_edit(const char *dir, const char *name, void (*fn)(TEXT *, const char *),
                    const char *arg)
{
    (void)dir; (void)name; (void)fn; (void)arg;
    if (!warnings) writes_before_warning++;
    return 0;
}
static void ios_cleanup(const char *dir) { (void)dir; }
static int marker_claim(const char *path) { (void)path; return 0; }
static int copy_file(const char *src, const char *dst)
{
    if (!warnings) writes_before_warning++;
    if (strncmp(src, "complete\\", 9) || strncmp(dst, "target\\", 7)) return -1;
    copies++;
    return 0;
}
static int plan_copy(const char *src, const char *dst) { return copy_file(src, dst); }
static int mock_inf_copy(const char *src, const char *dst) { return copy_file(src, dst); }
static int w9x_copy_later(const char *src, const char *dst, const char *win)
{
    (void)src; (void)dst; (void)win;
    return -1;
}
static int exists(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return 0;
    fclose(fp);
    return 1;
}
static void dir_of(char *out, const char *path) { (void)path; strcpy(out, "."); }
static void warn(const char *msg, const char *arg) { (void)msg; (void)arg; warnings++; }
"""
fixture = r"""
static int preflight(const char *src)
{
    struct w9x_payload payload;
    return w9x_preflight(src, 1, &payload);
}
static int check_boundary(const char *folder, int reject)
{
    char path[PMAX];
    int preflight_rejects = preflight(folder) != 0;
    join(path, folder, "PLATDEV.INF");
    if ((inf_copy(path, "installed.inf") != 0) != reject || preflight_rejects != reject) {
        printf("FAIL Setup: %s must %s in both preflight and installed copy\n",
               folder, reject ? "fail" : "pass");
        return 1;
    }
    return 0;
}
int main(void)
{
    int fails = 0;
    struct w9x_payload payload;
    if (w9x_input_build("reduced.vxd") || !w9x_input_build("broken.vxd") ||
        !w9x_input_build("target\\SYSTEM\\PLAT.VXD")) {
        puts("FAIL Setup: bounded LE version beats earlier unrelated version key and checks resource bounds");
        fails++;
    }
    if (!preflight("incomplete")) {
        puts("FAIL Setup: missing package INF must not fall back to reused staging files");
        fails++;
    }
    if (!preflight("skew")) {
        puts("FAIL Setup: reduced image must reject the legacy SMBus match");
        fails++;
    }
    if (!preflight("malformed")) {
        puts("FAIL Setup: reject a header-only PLATDEV.INF");
        fails++;
    }
    if (!preflight("bad-row")) {
        puts("FAIL Setup: reject a malformed model row");
        fails++;
    }
    if (!preflight("missing-loader")) {
        puts("FAIL Setup: reject AddReg with Options but no DevLoader");
        fails++;
    }
    if (!preflight("empty-addreg")) {
        puts("FAIL Setup: reject empty AddReg");
        fails++;
    }
    if (!preflight("conflicting-loader")) {
        puts("FAIL Setup: reject conflicting DevLoader values");
        fails++;
    }
    if (!preflight("conditional-loader")) {
        puts("FAIL Setup: reject DevLoader that cannot overwrite an existing loader");
        fails++;
    }
    if (preflight("quoted-loader")) {
        puts("FAIL Setup: accept a quoted case-insensitive DevLoader with explicit zero flags");
        fails++;
    }
    if (preflight("legacy")) {
        puts("FAIL Setup: accept the legacy SMBus match with the input-capable image");
        fails++;
    }
    fails += check_boundary("limit", 0);
    fails += check_boundary("long-line", 1);
    fails += check_boundary("extra-line", 1);
    fclose(fopen("target\\SYSTEM.INI", "wb"));
    warnings = 0;
    if (w9x_preflight("complete", 1, &payload) || warnings != 1 ||
        w9x_install(&wins[0], "staging", &payload, 1) || copies != 2 || writes_before_warning) {
        puts("FAIL Setup: warn before writes and install both validated files instead of stale staged files");
        fails++;
    }
    strcpy(payload.vxd, "target\\SYSTEM\\PLAT.VXD");
    if (w9x_install(&wins[0], "staging", &payload, 1) || copies != 3) {
        puts("FAIL Setup: a validated VxD already in SYSTEM must never be copied onto itself");
        fails++;
    }
    remove("target\\SYSTEM\\RDCMOU.DRV");
    warnings = 0;
    if (preflight("complete") || warnings != 1) {
        puts("FAIL Setup: absent offline route must warn");
        fails++;
    }
    return !!fails;
}
"""
(out / "setupcheck.c").write_text(
    harness + path_helpers + installed_copy
    + "#define inf_copy mock_inf_copy\n" + helpers + "\n#undef inf_copy\n" + fixture,
    encoding="ascii",
)
subprocess.run(["wcl386", "-q", "-bt=nt", "-fe=tw9x.exe", "-I" + str(setup), "setupcheck.c"],
               cwd=out, check=True)

def image(version):
    data = bytearray(512)
    data[:2] = b"MZ"
    struct.pack_into("<I", data, 0x3c, 0x80)
    data[0x80:0x84] = b"LE\0\0"
    struct.pack_into("<II", data, 0x80 + 0xb8, 400, 84)
    struct.pack_into("<BHBHHI", data, 400, 255, 16, 255, 1, 0, 72)
    struct.pack_into("<HH16sIIII", data, 412, 72, 52, b"VS_VERSION_INFO", 0xfeef04bd, 0x10000, version, 0)
    # Keep the unrelated key and its fixed data clear of the MZ header.
    struct.pack_into("<16sIIII", data, 84, b"VS_VERSION_INFO", 0xfeef04bd, 0x10000, 1, 0)
    return data

for subdir in ("target/SYSTEM", "complete", "incomplete", "staging", "skew", "malformed", "bad-row", "legacy"):
    (out / subdir).mkdir(parents=True, exist_ok=True)
(out / "reduced.vxd").write_bytes(image(2))
(out / "broken.vxd").write_bytes(image(2)[:450])
(out / "target/SYSTEM/PLAT.VXD").write_bytes(image(1))
(out / "target/SYSTEM.INI").write_text("[boot]\nmouse.drv=rdcmou.drv\n", encoding="ascii")
for name in ("target/SYSTEM/RDCHID.VXD", "target/SYSTEM/RDCMOU.DRV", "complete/PLATDEV.INF", "staging/PLATDEV.INF"):
    (out / name).write_text("[Version]\nSignature=\"$CHICAGO$\"\n", encoding="ascii")
inf = (Path(__file__).resolve().parents[1] / "inf/PLATDEV.INF").read_text(encoding="ascii")
legacy_inf = inf.replace("[PLAT]\n", '[PLAT]\n"I2C"=PLATDEV.Dev, "pCi\\cC_0c05" ; legacy match\n')
(out / "complete/PLATDEV.INF").write_text(inf, encoding="ascii")
(out / "skew/PLATDEV.INF").write_text(legacy_inf, encoding="ascii")
(out / "legacy/PLATDEV.INF").write_text(legacy_inf, encoding="ascii")
(out / "malformed/PLATDEV.INF").write_text('[Version]\nSignature="$CHICAGO$"\n', encoding="ascii")
(out / "bad-row/PLATDEV.INF").write_text(inf.replace("[PLAT]\n", "[PLAT]\ninvalid model row\n"), encoding="ascii")
for folder in ("complete", "incomplete", "staging", "skew", "malformed", "bad-row", "legacy"):
    (out / folder / "PLAT.VXD").write_bytes(image(1 if folder == "legacy" else 2))
loader = "HKR,,DevLoader,,PLAT.VXD\n"
options = 'HKR,,Options,,""\n'
assert loader + options in inf
for folder, records in {
    "missing-loader": options,
    "empty-addreg": "",
    "conflicting-loader": loader + 'HKR,,"dEvLoAdEr",,"OTHER.VXD"\n' + options,
    "conditional-loader": "HKR,,DevLoader,0x2,PLAT.VXD\n" + options,
    "quoted-loader": 'HKR,,"dEvLoAdEr",0,"plat.vxd" ; loader\n' + options,
}.items():
    package = out / folder
    package.mkdir(exist_ok=True)
    (package / "PLAT.VXD").write_bytes(image(2))
    (package / "PLATDEV.INF").write_text(inf.replace(loader + options, records), encoding="ascii")
# Exercise both limits at once, then exceed each independently with comments.
max_lines = int(re.search(r"^#define MAXL\s+(\d+)",
                          ini_source, re.M)[1])
for folder, extra_bytes, extra_lines in (("limit", 0, 0), ("long-line", 1, 0), ("extra-line", 0, 1)):
    package = out / folder
    package.mkdir(exist_ok=True)
    (package / "PLAT.VXD").write_bytes(image(2))
    records = inf.splitlines() + [";" + "x" * (int(line_limit) - 2 + extra_bytes)]
    records += [";"] * (max_lines + extra_lines - len(records))
    # A final comment without a newline is still a physical line.
    (package / "PLATDEV.INF").write_bytes("\r\n".join(records).encode("ascii"))
sys.exit(subprocess.run([str(out / "tw9x.exe")], cwd=out).returncode)
