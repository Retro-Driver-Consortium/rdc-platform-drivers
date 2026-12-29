# Check that the host links no USB symbols and keeps VxD constants outside BSS.
import argparse
from pathlib import Path
import re
import sys

PREFIXES = ("usb_", "uhci_", "ehci_", "xhci_", "msc_")
VXD_MAPS = ("vxd.map", "vxd9x.map")
CONST_SEGMENTS = ("CONST", "CONST2")
PCI_9X = {
    "pci_bar_io_", "pci_bar_mem_", "pci_enable_", "pci_fill_", "pci_find_cap_",
    "pci_intx_", "pci_rd16_", "pci_rd32_", "pci_rd8_", "pci_relocate_all_",
    "pci_scan_", "pci_wr16_", "pci_wr32_", "pci_wr8_",
}

ADDRESS = r"([0-9a-fA-F]+):([0-9a-fA-F]+)"
CONST_ROW = re.compile(
    rf"[ \t]*(CONST2?)[ \t]+\S+[ \t]+\S+[ \t]+{ADDRESS}"
    r"[ \t]+([0-9a-fA-F]+)(?:[ \t]+\S+)*[ \t]*"
)
BSS_ROW = re.compile(rf"^[ \t]*{ADDRESS}[*+]?[ \t]+_bss_begin[ \t]*$", re.MULTILINE)


def check_vxd_layout(contents):
    labels = BSS_ROW.findall(contents)
    if len(labels) != 1:
        raise ValueError("expected one _bss_begin label")
    bss_selector, bss_offset = (int(value, 16) for value in labels[0])
    seen = set()
    for line in contents.splitlines():
        fields = line.split(None, 1)
        if not fields or fields[0] not in CONST_SEGMENTS:
            continue
        name = fields[0]
        row = CONST_ROW.fullmatch(line)
        if row is None:
            raise ValueError(f"malformed {name} segment row: {line.strip()}")
        selector, offset, size = (int(value, 16) for value in row.groups()[1:])
        if selector != bss_selector or offset + size > bss_offset:
            raise ValueError(f"{name} must end at or before _bss_begin in the same selector")
        seen.add(name)
    for name in CONST_SEGMENTS:
        if name not in seen:
            raise ValueError(f"missing {name} segment")


def self_test(contents):
    label = BSS_ROW.search(contents)
    bss_offset = int(label[2], 16)
    lines = contents.splitlines()
    mutations = [(contents[:label.start()] + contents[label.end():], "_bss_begin")]
    for index, line in enumerate(lines):
        row = CONST_ROW.fullmatch(line)
        if row is None:
            continue
        name, selector, _, size = row.groups()
        # Preserve the row shape while placing its end exactly on the boundary.
        prefix = f"{name} DATA DGROUP {selector}:"
        start = bss_offset - int(size, 16)
        at_boundary = f"{prefix}{start:08x} {size}"
        overlap = f"{prefix}{start + 1:08x} {size}"
        check_vxd_layout("\n".join(lines[:index] + [at_boundary] + lines[index + 1:]))
        check_vxd_layout(f"{contents}\n{at_boundary} extra field\n")
        mutations.extend((
            (f"{contents}\n{overlap} extra field\n", name),
            (f"{contents}\n{prefix}invalid {size}\n", f"malformed {name}"),
            (f"{contents}\n{prefix}{start:08x} {size}z extra field\n", f"malformed {name}"),
        ))
    for name in CONST_SEGMENTS:
        missing = "\n".join(line for line in lines if line.split(None, 1)[:1] != [name])
        mutations.append((missing, f"missing {name}"))
    for mutated, expected in mutations:
        try:
            check_vxd_layout(mutated)
        except ValueError as error:
            if expected in str(error):
                continue
            raise
        raise ValueError(f"self-test accepted invalid {expected} layout")


def map_names(contents):
    # Watcom lists translation units by object file, not by C source name.
    modules = set(re.findall(r"^module: (?:[^\n(]*[\\/])?(\w+)\.obj\(", contents.lower(), re.M))
    symbols = set(re.findall(rf"^[ \t]*{ADDRESS}[*+]?[ \t]+([@\w]+(?:@\d+)?)[ \t]*$",
                             contents.lower(), re.M))
    return modules, {re.sub(r"@\d+$", "", name).strip("_@") for _, _, name in symbols}


FORBIDDEN_9X_MODULES = ("ps2", "kbc", "ps2tp", "smbtp")
FORBIDDEN_9X_SYMBOLS = ("vxd_int15", "thk_int15", "vmm_hook_v86_int",
                       "vmm_unhook_v86_int", "kbc_kbd_sink", "vkd_force_keys")
STEP_B_MODULES = FORBIDDEN_9X_MODULES + ("ptp", "hidmouse")
# Functions and thunks retired from the 9x link in b47b2ce, including
# the legacy-only input paths and the in-tree I2C client.
STEP_B_SYMBOLS = FORBIDDEN_9X_SYMBOLS + STEP_B_MODULES + (
    "plat_mouse", "plat_mouse_abs", "plat_key", "vxd_hwint", "thk_hwint",
    "plat_aux_irq", "plat_aux_poll", "mouse_status", "mouse_event", "queue_mouse_event",
    "vxd_mouse_update", "vxd_mouse_stop", "vxd_mouse_release", "register_ps2",
    "vxd_kbd_sink", "keys_ready", "retry_keys", "vxd_keyretry", "thk_keyretry",
    "vxd_vmevent", "thk_vmevent", "vxd_event", "thk_event", "vkd_kbd_owner",
    "thk_dispatch_pointer_exit", "thk_pointer_exit_timer",
    "vxd_dispatch_pointer_exit", "vxd_pointer_exit_timer",
    "pointer_cancel_exit_work", "pointer_resume", "pointer_terminal",
    "pointer_resume_if_unscheduled", "pointer_wait", "pointer_release_attempt",
    "pointer_begin_exit", "pointer_close", "pointer_exit_veto_from", "pointer_exit_veto",
    "pointer_reserve_dynamic_exit", "shutdown_release_now",
    "plat_irq_attach", "plat_irq_detach", "plat_smbus_allowed", "queue_event",
    "vpicd_virtualize", "vpicd_force_default", "vpicd_phys_eoi", "vpicd_unmask", "vpicd_mask",
    "vxd_ps2_mouse", "vxd_input_init", "vxd_deliver_pointer", "deliver_pointer", "pointer_report",
    "owner_report", "le16", "reg_read", "hid_cmd", "irq_line", "read_input",
    "setup_cancelled", "try_device", "drop_device",
)
STEP_B_PATTERNS = ("hid_mouse_", "hidmouse_", "ptp_", "plat_aux_", "kbd_sink", "keyretry")


def check_step_a(contents):
    modules, symbols = map_names(contents)
    errors = [f"forbidden {name}.c" for name in FORBIDDEN_9X_MODULES if name in modules]
    errors.extend(f"forbidden {name}" for name in FORBIDDEN_9X_SYMBOLS
                  if name in symbols)
    errors.extend(f"missing {name}.c" for name in ("i2c", "ptp", "hidmouse") if name not in modules)
    if errors:
        raise ValueError(", ".join(errors))


# PLAT.386 has its own priority poll callback.
STEP_B_386_SYMBOLS = tuple(name for name in STEP_B_SYMBOLS
                          if name not in ("vxd_event", "thk_event")) + (
    "vmm_begin_nest", "vmm_resume_exec", "vmm_far_call",
    "vmm_global_event", "vmm_init_state", "vmm_get_system_init_state",
    "plat_kick", "vxd_coexist_check", "plat_pnp_ours",
    "vmm_profile_bool", "vmm_reg_enum", "vmm_reg_delete_value",
    "vmm_reg_open", "vmm_reg_close", "vmm_reg_query", "vmm_heap_free",
    "mmdevldr_register", "core_irq",
    "start_pnp_polling", "vxd_core_start_pnp", "vxd_core_start_pnp_appy",
    "core_pnp_start", "core_pnp_stop", "core_pnp_suspend",
    "pointer_poll_busy", "key_timer", "keyq", "keyq_head", "keyq_tail",
    "mcb_sel", "mcb_off", "mouse_registered", "mouse_driven", "m_pending",
    "m_dx", "m_dy", "m_dz", "m_dw", "m_buttons", "m_last_buttons",
    "m_usb_buttons", "m_ps2_buttons", "m_absx", "m_absy", "m_absnew",
    "m_bq", "m_bq_head", "m_bq_tail", "m_bq_last",
    "vids", "irqh", "irqn", "nirq", "saved_client",
)
STEP_B_386_PATTERNS = STEP_B_PATTERNS + ("cm_", "ps2_", "ps2tp_", "kbc_", "smbtp_", "vpicd_", "vkd_")


def check_step_b(contents, is_386=False):
    modules, symbols = map_names(contents)
    if is_386 and (not modules or not symbols):
        raise ValueError("PLAT.386 map must contain module and symbol rows")
    retired = STEP_B_386_SYMBOLS if is_386 else STEP_B_SYMBOLS
    patterns = STEP_B_386_PATTERNS if is_386 else STEP_B_PATTERNS
    errors = [f"forbidden module {name}" for name in sorted(modules)
              if name in STEP_B_MODULES or name.removesuffix("9x") in STEP_B_MODULES]
    errors.extend(f"forbidden symbol {name}" for name in sorted(symbols)
                  if name in retired or any(pattern in name for pattern in patterns))
    if errors:
        raise ValueError(", ".join(errors))


def step_b_self_test(contents, is_386=False):
    mutations = [(f"Module: vxd\\{name}.obj(vxd\\{name}.obj)", f"module {name}")
                 for base in STEP_B_MODULES for name in (base, base + "9x")]
    symbols = (STEP_B_386_SYMBOLS if is_386 else STEP_B_SYMBOLS) + ("hid_mouse_free", "hidmouse_report", "ptp_tick")
    if is_386:
        symbols += ("cm_get_version", "ps2_start", "kbc_begin", "smbtp_poll", "ps2tp_tick")
    mutations.extend((f"0001:00000001*  {label}", f"symbol {symbol}")
                     for symbol in symbols for label in (symbol, "_" + symbol, symbol + "_", f"_{symbol}@8", f"@{symbol}@4"))
    for row, expected in mutations:
        try:
            check_step_b(f"{contents}\n{row}\n", is_386)
        except ValueError as error:
            if f"forbidden {expected}" in str(error):
                continue
            raise
        raise ValueError(f"self-test accepted {expected}")


def link_inputs(path):
    """The object files the link script beside a map names."""
    script = Path(path).with_suffix(".lnk").read_text(encoding="ascii", errors="replace")
    return {line.split(None, 1)[1].strip().lower() for line in script.splitlines()
            if line.lower().startswith("file ")}


def check_no_library(contents, inputs):
    """PLATCORE.BIN and PLAT.386 hold only this build's objects: the map names every
    module as object(source), and a library's module by the library, whatever its name."""
    rows = [line.strip() for line in contents.splitlines() if line.startswith("Module:")]
    if not rows:
        raise ValueError("no module rows in the map")
    found = []
    for line in rows:
        module = re.match(r"Module:[ \t]+([^(]*)\(", line)
        if not module or module[1].lower() not in inputs:
            found.append(line)
    if found:
        raise ValueError("library modules in the image:\n  " + "\n  ".join(found))


def library_self_test(contents, inputs):
    for row in ("Module: C:\\WATCOM\\lib386\\dos\\clib3r.lib(i8d)",
                "Module: C:\\WATCOM\\lib386\\math387r.lib(sin)",
                "Module: C:\\tools\\runtime.a(i8d)",
                "Module: C:\\tools\\runtime.obj(i8d)"):
        try:
            check_no_library(f"{contents}\n{row}\n", inputs)
        except ValueError as error:
            if "library modules" in str(error):
                continue
            raise
        raise ValueError(f"self-test accepted {row}")


def check_pci_baseline(contents):
    symbols = re.findall(r"^[ 	]*[\da-f]+(?::[\da-f]+)?[*+]?[ 	]+(pci_\w+)[ 	]*$",
                         contents, re.M | re.I)
    if sorted(symbols) != sorted(PCI_9X):
        raise ValueError(f"unexpected PCI symbols {symbols}")


DOS_CLIENT = re.compile(
    r"^(?:ptp|hidmouse|kbc|ps2|ps2tp|smbtp|plat_mouse(?:_abs)?|plat_key|"
    r"wheel_to_keys|try_device|hid_cmd|read_input|(?:kq|ptp|hid_mouse|kbc)_\w+)$")


def check_dos_client_free(contents):
    modules = re.findall(r"^module:[ \t]+(?:[^\n(]*[\\/])?(\w+)\.obj\(",
                         contents.lower(), re.M)
    symbols = re.findall(r"^[ \t]*[0-9a-f]+(?::[0-9a-f]+)?[*+]?[ \t]+_?(\w+?)[_ ]*[ \t]*$",
                         contents.lower(), re.M)
    if not modules or not symbols:
        raise ValueError("DOS map must contain module and symbol rows")
    found = sorted({name for name in modules + symbols if DOS_CLIENT.fullmatch(name)})
    if found:
        raise ValueError("DOS input modules or symbols: " + ", ".join(found))


def dos_self_test():
    clean = "Module: i2c.obj(i2c.obj)\n80004000       i2c_start_owner_\n"
    check_dos_client_free(clean)
    for incomplete in ("", "unknown map format", *clean.splitlines()):
        try:
            check_dos_client_free(incomplete)
        except ValueError as error:
            if "must contain module and symbol rows" not in str(error):
                raise
        else:
            raise ValueError("incomplete DOS link map escaped")
    for row, name in (
            ("Module: src\\ptp.obj(ptp.obj)", "ptp"),
            ("Module: hidmouse.obj(hidmouse.obj)", "hidmouse"),
            ("0001:00000100*  _plat_mouse_abs", "plat_mouse_abs"),
            ("80004004       kq_drain_", "kq_drain"),
            ("80004004       read_input_", "read_input")):
        try:
            check_dos_client_free(clean + row + "\n")
        except ValueError as error:
            if str(error).endswith(": " + name):
                continue
            raise
        raise ValueError(f"DOS link mutation escaped: {name}")
    print("DOS link mutation tests passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("maps", nargs="+")
    parser.add_argument("--self-test", action="store_true", help="mutate each VxD map")
    steps = parser.add_mutually_exclusive_group()
    steps.add_argument("--step-a", action="store_true")
    steps.add_argument("--step-b", action="store_true")
    steps.add_argument("--step-b-386", action="store_true")
    parser.add_argument("--pci-baseline", action="store_true")
    parser.add_argument("--dos-client-free", action="store_true")
    args = parser.parse_args()
    if args.dos_client_free and args.self_test:
        dos_self_test()

    for path in args.maps:
        try:
            with open(path, encoding="ascii", errors="replace") as map_file:
                contents = map_file.read()
            found = [line for line in contents.splitlines()
                     if any(prefix in line.lower() for prefix in PREFIXES)]
            if found:
                raise ValueError("USB symbols in the core:\n  " + "\n  ".join(found))
            if args.dos_client_free:
                check_dos_client_free(contents)
            name = Path(path).name.lower()
            if name.endswith("core.map") or name == "vxd.map":
                inputs = link_inputs(path)
                check_no_library(contents, inputs)
                if args.self_test:
                    library_self_test(contents, inputs)
            if (args.self_test and not args.dos_client_free) or Path(path).name.lower() in VXD_MAPS:
                check_vxd_layout(contents)
            if args.step_a and Path(path).name.lower() == "vxd9x.map":
                check_step_a(contents)
            if args.step_b_386 or (args.step_b and Path(path).name.lower() == "vxd9x.map"):
                check_step_b(contents, args.step_b_386)
                if args.self_test:
                    step_b_self_test(contents, args.step_b_386)
                    print(f"Link check: {path} client-free mutation tests passed")
            if args.pci_baseline:
                check_pci_baseline(contents)
                print(f"Link check: {path} PCI symbols match the baseline")
            if args.self_test and not args.dos_client_free:
                self_test(contents)
                print(f"Link check: {path} layout mutation tests passed")
        except (OSError, ValueError) as error:
            print(f"Link check: {path}: {error}", file=sys.stderr)
            return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
