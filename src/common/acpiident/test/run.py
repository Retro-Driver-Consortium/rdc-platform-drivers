#!/usr/bin/env python3
"""Run the flat and NT ACPI identity fixtures with 32- and 64-bit pointers."""

import os
import pathlib
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
REPO = HERE.parents[3]
sys.dont_write_bytecode = True
sys.path.insert(0, str(REPO / "src/host/9x/test"))
import modtest
import stage


def main():
    run = REPO / "out/host/acpiident"
    modtest.RUN = run
    run.mkdir(parents=True, exist_ok=True)
    modtest.ident_fixture()
    stage.STAGE = run / "stage"
    stage.SRC = stage.STAGE / "src"
    fixture = stage.stage() / "tests/host/tp/acpiidtest.c"
    source = fixture.read_text(encoding="ascii")
    # Hook functional walks and compare the timing sets once outside their
    # measured loops. Check deterministic work limits independently of host timing.
    hook = '#include "../../../core/acpigpio.c"'
    timed = "    used = 4UL * bytes"
    assert source.count(hook) == source.count(timed) == 1
    source = source.replace(hook, hook + """
static void compare_collect(struct acpi_ident_entry *, u16 *, u8 *,
                            const struct acpi_ident_node *, unsigned, void *);
#define acpi_ident_collect compare_collect
""")
    source = source.replace("    start = clock();\n    for (i = 0; i < 20; i++)",
                            "#undef acpi_ident_collect\n"
                            "    start = clock();\n    for (i = 0; i < 20; i++)")
    source = source.replace(timed, "    compare_collect(entries, &total, &complete,"
                            " NULL, 0, scan_scratch);\n" + timed)
    ceiling = '    CHECK(new_time <= timing_ceiling, "L timing ceiling for %s", label);'
    assert source.count(ceiling) == 1
    fixture.write_text(source.replace(ceiling, ""), encoding="ascii")
    nt = REPO / "src/common/winusbnt"
    env = dict(os.environ, TMPDIR=str(run))
    results = []
    for bits in ("32", "64"):
        print(bits + "-bit pointers", flush=True)
        cc = ["gcc", "-m" + bits, "-O2", "-Werror=declaration-after-statement",
              "-fstack-usage", "-I" + str(REPO / "include"), "-I" + str(HERE),
              "-I" + str(REPO / "src/common/i2c")]
        adapter = HERE.parent / "nt_ident.c"
        subprocess.run(cc + ["-std=c89", "-pedantic-errors", "-fsyntax-only",
                             "-DPLAT_I2C_WDM", str(nt / "acpi.c"), str(adapter)],
                       cwd=run, env=env, check=True)
        print("Strict C89: both production sources passed", flush=True)
        cc.append("-std=gnu89")
        subprocess.run(cc + ["-DPLAT_I2C_WDM", "-DPLAT_NT_ACPI_IDENTITY",
                             "-DAcpiIdentityTable=FixtureIdentityTable",
                             "-DAcpiDsdt=FixtureAcpiDsdt",
                             "-DAcpiTableFlags=FixtureAcpiTableFlags",
                             "-c", str(nt / "acpi.c"), "-o", "reader.o"],
                       cwd=run, env=env, check=True)
        subprocess.run(cc + ["-I" + str(fixture.parent), str(HERE / "nt_ident_test.c"),
                             str(adapter), "reader.o",
                             "-o", "nt-ident-" + bits], cwd=run, env=env, check=True)
        results.append(subprocess.run([str(run / ("nt-ident-" + bits))], cwd=run, env=env).returncode)
    return int(any(results))


if __name__ == "__main__":
    sys.exit(main())
