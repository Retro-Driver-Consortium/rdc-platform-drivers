"""Check VMM state dynalink and PnP startup wiring."""
import re
from pathlib import Path

vxd = Path(__file__).resolve().parents[1] / "vxd"
asm = (vxd / "vxdent.asm").read_text(encoding="ascii")
guard = re.compile(
    r"_vmm_get_system_init_state:\s+pushfd\s+pop eax\s+test eax, 200h"
    r"\s+jnz _vmm_init_state\s+mov eax, -2[^\n]*\n\s+ret\b"
)
if not guard.search(asm) or asm.count("VMMCALL SVC_VMM_GetSystemInitState") != 1:
    raise SystemExit("init state: expected one dynalink behind the IF guard")

legacy_call = "return version > 0x400 ? vmm_get_system_init_state() : vmm_init_state();"
legacy_calls = []
for path in sorted(vxd.glob("*")):
    if path.suffix not in (".c", ".h", ".asm"):
        continue
    for line in path.read_text(encoding="ascii").splitlines():
        line = line.strip()
        if re.search(r"\bvmm_init_state\s*\(\s*\)", line):
            legacy_calls.append((path.name, line))
        if "_vmm_init_state" in line and (path.name != "vxdent.asm" or line not in (
                "jnz _vmm_init_state", "global _vmm_init_state", "_vmm_init_state:")):
            raise SystemExit(f"{path.name}: unexpected raw init state reference: {line}")
if legacy_calls != [("platvxd.c", legacy_call)]:
    raise SystemExit(f"init state: unexpected unguarded call sites: {legacy_calls}")

print("Init state wiring: 98/Me uses the IF guard and the legacy call is version-gated")

for name in ("pnp.c", "pnpint.h"):
    if re.search(r"\bcore_pending\b", (vxd / name).read_text(encoding="ascii")):
        raise SystemExit(f"{name}: obsolete input startup state core_pending")
