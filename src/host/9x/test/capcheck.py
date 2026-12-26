# Check the C and NASM definitions of the 9x capability marker.
from pathlib import Path
import ast
import hashlib
import re
import struct
import sys


WIN_DOS_VERSION = 0x0123
WIN_VERSION = 0x0122
WIN_386_VERSION = 0x0123
DOS_VERSION_STORE = r"^[ \t]*mov[ \t]+word[ \t]+\[cb[ \t]*\+[ \t]*4\],[ \t]*(\w+)[ \t]*(?:;.*)?$"
ASM_EQUATE = r"^[ \t]*%s[ \t]+equ[ \t]+([0-9A-Fa-f]+)[hH][ \t]*(?:;.*)?$"
C_DEFINE = r"^[ \t]*#[ \t]*define[ \t]+%s[ \t]+0[xX]([0-9A-Fa-f]+)[uUlL]*[ \t]*(?:/\*.*\*/)?$"
CAPS = ("PLAT_CAP_VALID", "PLAT_CAP_INPUT", "PLAT_CAP_BUS", "PLAT_CAP_RING",
        "PLAT_CAP_EXT", "PLAT_CAP_INTREE_I2C", "PLAT_CAP_I2C_SUFFIX", "PLAT_CAP_ACPI_IDS")
CAP_EXPRESSION = r"(PLAT_CAPS?_[A-Z0-9_]+(?:[ \t]*\|[ \t]*PLAT_CAPS?_[A-Z0-9_]+)*)"
C_COMPOSITE = r"^[ \t]*#[ \t]*define[ \t]+%s[ \t]+\([ \t]*" + CAP_EXPRESSION + r"[ \t]*\)[ \t]*(?:/\*.*\*/)?$"
ASM_COMPOSITE = r"^[ \t]*%s[ \t]+equ[ \t]+" + CAP_EXPRESSION + r"[ \t]*(?:;.*)?$"
DOS_CAPS = r"^[ \t]*mov[ \t]+dword[ \t]+\[cb\+CB_CAPS\],[ \t]*(PLAT_CAPS_DOS(?:_PREFIX)?)[ \t]*(?:;.*)?$"


def literal(source, pattern, label):
    matches = list(re.finditer(pattern, source, re.M))
    if len(matches) != 1:
        raise ValueError("expected one %s, found %d" % (label, len(matches)))
    return matches[0]


def flip_bit(source, pattern, label):
    match = literal(source, pattern, label)
    start, end = match.span(1)
    return source[:start] + "%X" % (int(match[1], 16) ^ 1) + source[end:]


def current_value(source, pattern, label, caps):
    value = 0
    for term in literal(source, pattern, label)[1].split("|"):
        name = term.strip()
        if name not in caps:
            raise ValueError("%s uses unknown capability %s" % (label, name))
        value |= caps[name]
    return value


def version_errors(header, loader, equates):
    errors = []
    for name, version in (("WIN_VERSION", WIN_VERSION), ("WIN_DOS_VERSION", WIN_DOS_VERSION),
                          ("WIN_386_VERSION", WIN_386_VERSION)):
        for source, pattern, label in ((header, C_DEFINE, "winapi.h"),
                                       (equates, ASM_EQUATE, "platid.inc")):
            label += " " + name
            try:
                value = int(literal(source, pattern % name, label)[1], 16)
                if value != version:
                    errors.append(f"{label}: expected {version:04X}h, got {value:04X}h")
            except ValueError as error:
                errors.append(str(error))
    if literal(loader, DOS_VERSION_STORE, "DOS control-block version store")[1] != "WIN_DOS_VERSION":
        errors.append("winstor.asm must store WIN_DOS_VERSION")
    return errors


def mismatches(header, loader, equates, enabled):
    pairs = []
    checked_caps = CAPS if identity_switch() else CAPS[:-1]
    pairs.extend((name, equates, ASM_EQUATE % name, "platid.inc " + name)
                 for name in checked_caps)
    errors = version_errors(header, loader, equates)
    c_caps = {}
    for name, source, pattern, label in pairs:
        c_value = int(literal(header, C_DEFINE % name, "winapi.h " + name)[1], 16)
        asm_value = int(literal(source, pattern, label)[1], 16)
        c_caps[name] = c_value
        if c_value != asm_value:
            errors.append("winapi.h %s = 0x%X, %s = 0x%X" % (name, c_value, label, asm_value))
    if c_caps["PLAT_CAP_INTREE_I2C"] != 0x00000010:
        errors.append("PLAT_CAP_INTREE_I2C must be 0x00000010")
    if c_caps["PLAT_CAP_I2C_SUFFIX"] != 0x20:
        errors.append("PLAT_CAP_I2C_SUFFIX must be 0x00000020")
    if identity_switch() and c_caps["PLAT_CAP_ACPI_IDS"] != 0x40:
        errors.append("PLAT_CAP_ACPI_IDS must be 0x00000040")
    for name, expected in step_a_words(enabled).items():
        errors.extend(step_a_word_errors(header, equates, name, expected))
    literal(loader, DOS_CAPS, "winstor.asm PLAT_CAPS_DOS store")
    errors.extend(step_a_word_errors(header, equates, "PLAT_CAPS_DOS_PREFIX",
                                    STEP_A_WORDS["PLAT_CAPS_DOS"]))
    return errors


STEP_A_WORDS = {"PLAT_CAPS_VXD": 0x80000032, "PLAT_CAPS_386": 0x80000022,
                "PLAT_CAPS_DOS": 0x8000000E}


def step_a_word_errors(header, equates, name, expected):
    def read(source, literal_pattern, expression_pattern, label):
        if re.search(literal_pattern % name, source, re.M):
            return int(literal(source, literal_pattern % name, label + " " + name)[1], 16)
        # Read only the bits used by this word, including in older headers.
        expression = literal(source, expression_pattern % name, label + " " + name)[1]
        bits = {term.strip() for term in expression.split("|")}
        if not bits.issubset(CAPS):
            raise ValueError(f"{label} {name} must stand on its own capability bits")
        values = {bit: int(literal(source, literal_pattern % bit, label + " " + bit)[1], 16)
                  for bit in bits}
        return current_value(source, expression_pattern % name, label + " " + name, values)

    errors = []
    words = {}
    for source, number, expression, label in (
            (header, C_DEFINE, C_COMPOSITE, "winapi.h"),
            (equates, ASM_EQUATE, ASM_COMPOSITE, "platid.inc")):
        try:
            word = read(source, number, expression, label)
            words[label] = word
            if word != expected:
                errors.append(f"{label} {name}: expected {expected:08X}h, got {word:08X}h")
        except ValueError as error:
            errors.append(str(error))
    if len(words) == 2 and len(set(words.values())) != 1:
        errors.append(f"{name}: C/NASM mismatch")
    return errors


def check_dos_word(driver, version, expected, *, allow_prefix=False):
    # Locate the adjacent CB magic, version, caps and size stores. Their
    # addressing operands refer to a single resident control block.
    stores = literal(
        driver,
        rb"(?s)\x66\xc7\x06(..)W3CB\xc7\x06(..)(..)" +
        rb"\x66\xc7\x06(..)(....)\xc7\x06(..)\x00\x08",
        "DOS control block initialization")
    base, ver, caps, size = (struct.unpack("<H", stores[i])[0] for i in (1, 2, 4, 6))
    if (ver - base, caps - base, size - base) != (4, 16, 6):
        raise ValueError("PLATDRV.SYS: unexpected control-block store offsets")
    actual_version, = struct.unpack("<H", stores[3])
    if actual_version != version:
        raise ValueError(f"PLATDRV.SYS: expected DOS version {version:04X}h, got {actual_version:04X}h")
    actual, = struct.unpack("<I", stores[5])
    if actual != expected and not (allow_prefix and actual == STEP_A_WORDS["PLAT_CAPS_DOS"]):
        raise ValueError(f"PLATDRV.SYS: expected control-block caps {expected:08X}h, got {actual:08X}h")

    return caps


def step_a_self_test():
    for name, word in STEP_A_WORDS.items():
        header = f"#define {name} 0x{word:08X}UL"
        equate = f"{name} equ {word:08X}h"
        if step_a_word_errors(header, equate, name, word):
            raise ValueError(f"{name}: matching fixture rejected")
        mutation = word ^ 0x10
        bad = f"{name} equ {mutation:08X}h"
        if f"{name}: C/NASM mismatch" not in step_a_word_errors(header, bad, name, word):
            raise ValueError(f"{name}: C/NASM mismatch escaped")
        bad_header = f"#define {name} 0x{mutation:08X}UL"
        if len(step_a_word_errors(bad_header, bad, name, word)) != 2:
            raise ValueError(f"{name}: coordinated C/NASM mutation escaped")
    print("Step A capability self-tests: C/NASM word mutations rejected")


def self_test():
    header = "#define WIN_VERSION 0x0122\n#define WIN_DOS_VERSION 0x0123\n#define WIN_386_VERSION 0x0123\n"
    equates = "WIN_VERSION equ 0122h\nWIN_DOS_VERSION equ 0123h\nWIN_386_VERSION equ 0123h\n"
    store = "mov word [cb+4], WIN_DOS_VERSION"
    if version_errors(header, store, equates):
        raise ValueError("matching DOS and Windows versions rejected")
    dos_c, c_edits = re.subn(C_DEFINE % "WIN_DOS_VERSION",
                              "#define WIN_DOS_VERSION 0x0122", header, flags=re.M)
    dos_asm, asm_edits = re.subn(ASM_EQUATE % "WIN_DOS_VERSION",
                                "WIN_DOS_VERSION equ 0124h", equates, flags=re.M)
    for edits, expected, errors in (
            (c_edits, "winapi.h WIN_DOS_VERSION: expected 0123h, got 0122h",
             version_errors(dos_c, store, equates)),
            (asm_edits, "platid.inc WIN_DOS_VERSION: expected 0123h, got 0124h",
             version_errors(header, store, dos_asm))):
        if edits != 1 or errors != [expected]:
            raise ValueError(f"DOS version mutation must make one edit and yield only {expected}")
    for c, asm, ids, expected in (
            (header.replace("WIN_386_VERSION 0x0123", "WIN_386_VERSION 0x0122"),
             store, equates, "winapi.h WIN_386_VERSION"),
            (header, store, equates.replace("WIN_386_VERSION equ 0123", "WIN_386_VERSION equ 0122"),
             "platid.inc WIN_386_VERSION"),
            (header.replace("0122", "0123"), store, equates.replace("0122", "0123"), "WIN_VERSION"),
            (header, store.replace("WIN_DOS_VERSION", "WIN_VERSION"), equates, "must store")):
        if not any(expected in error for error in version_errors(c, asm, ids)):
            raise ValueError(f"version mutation escaped: {expected}")
    prefix = b"W3CI" + struct.pack("<I", 0x80004000) + bytes(64)
    prefix += struct.pack("<I", WIN_DOS_VERSION)
    core = prefix + b"RCAP" + struct.pack("<I", 0x60)
    dos_skew_cases(core, prefix + bytes(8), WIN_DOS_VERSION, 84, b"RCAP", 0x60, True, core)
    try:
        dos_skew_cases(core, prefix + bytes(8), WIN_VERSION, 84, b"RCAP", 0x60, True, core)
    except ValueError as error:
        if "DOS suffix core" not in str(error):
            raise
    else:
        raise ValueError("DOS skew fixture accepted wrong expected version")
    driver = bytes.fromhex("66 c7 06 00 10 57 33 43 42 c7 06 04 10 23 01 "
                           "66 c7 06 10 10 6e 00 00 80 c7 06 06 10 00 08")
    check_dos_word(driver, WIN_DOS_VERSION, 0x8000006e)
    for bad, expected in ((driver.replace(b"\x23\x01", b"\x22\x01"), "DOS version"),
                          (driver.replace(b"\x6e", b"\x7f"), "control-block caps")):
        try:
            check_dos_word(bad, WIN_DOS_VERSION, 0x8000006e)
        except ValueError as error:
            if expected in str(error):
                continue
            raise
        raise ValueError(f"built DOS marker mutation escaped: {expected}")
    step_a_self_test()


# These checks cover source and bytes. The real loader reject path is
# covered by a guest leg proposed to main.
HEADER_READ = """mov ah, 3fh
mov cx, 76 + 8 * plat_i2c_suffix_published
mov dx, [ibuf]
int 21h
jc .nofile
cmp ax, 76
jb .bad
mov bx, [ibuf]
cmp dword [bx], 49433357h
jne .bad
cmp dword [bx+4], 80004000h
jne .bad
cmp dword [bx+72], win_dos_version
jne .bad"""


def check_pair_source(loader):
    source = "\n".join(" ".join(line.split(";", 1)[0].lower().split())
                       for line in loader.splitlines() if line.split(";", 1)[0].strip())
    start = source.index("\nload_core:\n")
    end = source.index("\n.header:\n", start)
    literal(source[start:end], r"^" + re.escape(HEADER_READ) + r"$",
            "loader header read and common reject branches")
    literal(source[end:], r"^\.bad: call close_core$", "loader header reject label")


def pair_source_self_test(loader):
    cases = (
        loader.replace("cmp dword [bx+72], WIN_DOS_VERSION\n        jne .bad",
                       "cmp dword [bx+72], WIN_DOS_VERSION\n        nop", 1),
        loader.replace("cmp dword [bx+72], WIN_DOS_VERSION\n        jne .bad",
                       "cmp dword [bx+72], WIN_DOS_VERSION\n        jne .header", 1),
        loader.replace("cmp ax, 76\n        jb .bad",
                       "cmp ax, 76\n        jb .nofile", 1),
    )
    for mutant in cases:
        try:
            check_pair_source(mutant)
        except ValueError:
            continue
        raise ValueError("DOS loader source accepted a header branch mutation")
    print("DOS loader source: 3/3 header branch mutations rejected")


A20_ORDER = """a20_enable:
mov byte [cs:a20_local], 0
call a20_check
jnc .ok
cmp byte [cs:irq_onstk], 0
jne .p92
test word [cs:cb+CB_OPTS], OPT_NOKBC
jz .xms
call .p92
jnc .ok
.xms: cmp dword [cs:xmsentry], 0
je .fallback
mov ah, 05h
call far [cs:xmsentry]
cmp ax, 1
jne .fallback
mov byte [cs:a20_local], 1
call a20_check
jnc .ok
mov ah, 06h
call far [cs:xmsentry]
mov byte [cs:a20_local], 0
.fallback:
test word [cs:cb+CB_OPTS], OPT_NOKBC
jnz .fail
.p92: in al, 92h"""


def check_a20_order(loader):
    source = "\n".join(" ".join(line.split(";", 1)[0].split())
                       for line in loader.splitlines() if line.split(";", 1)[0].strip())
    literal(source, r"^" + re.escape(A20_ORDER) + r"$",
            "A20 source order (/NOKBC port 92h before XMS, legacy XMS before port 92h)")


def a20_order_self_test(loader):
    mutant = loader.replace("        jz .xms\n", "        jmp .xms\n", 1)
    if mutant == loader:
        raise ValueError("A20 ordering mutation did not apply")
    try:
        check_a20_order(mutant)
    except ValueError:
        print("DOS A20 source order: 1/1 mutation rejected")
        return
    raise ValueError("A20 source accepted XMS before port 92h under /NOKBC")


OPTLINE_COPY_LIMIT = 95
NOKBC_LOOP = f"""push si
xor bx, bx
.oc: mov al, [es:si]
cmp al, 13
je .ocd
cmp al, 10
je .ocd
test al, al
jz .ocd
cmp al, 'a'
jb .oc1
cmp al, 'z'
ja .oc1
sub al, 20h
.oc1: mov [mod_options+bx], al
cmp bx, {OPTLINE_COPY_LIMIT}
jae .ocnext
mov [optline+bx], al
.ocnext:
inc si
inc bx
cmp bx, 254
jb .oc
mov byte [mod_options+bx], '?'
inc bx
.ocd: mov byte [mod_options+bx], 0
cmp bx, {OPTLINE_COPY_LIMIT}
jae .ocdone
mov byte [optline+bx], 0
.ocdone:
mov si, optline
.nokbc_next:
mov al, [si]
test al, al
jz .nokbc_done
cmp al, ' '
je .nokbc_skip
cmp al, 9
je .nokbc_skip
cmp al, ','
je .nokbc_skip
cmp al, '/'
je .nokbc_prefix
cmp al, '-'
jne .nokbc_start
.nokbc_prefix:
inc si
.nokbc_start:
mov bx, si
xor cx, cx
.nokbc_byte:
mov al, [si]
test al, al
jz .nokbc_match
cmp al, ' '
je .nokbc_match
cmp al, 9
je .nokbc_match
cmp al, ','
je .nokbc_match
inc si
inc cx
cmp cx, 23
jb .nokbc_byte
.nokbc_match:
cmp cx, 5
jb .nokbc_next
cmp dword [bx], 'NOKB'
jne .nokbc_next
cmp byte [bx+4], 'C'
jne .nokbc_next
cmp cx, 5
je .nokbc_set
cmp byte [bx+5], ':'
jne .nokbc_next
.nokbc_set:
or word [cb+CB_OPTS], OPT_NOKBC
jmp .nokbc_done
.nokbc_skip:
inc si
jmp .nokbc_next
.nokbc_done:
pop si"""


def model_nokbc(tail):
    # Follow the optline copy, then the resident loop checked against NOKBC_LOOP.
    line = re.split(r"[\0\r\n]", tail, maxsplit=1)[0][:OPTLINE_COPY_LIMIT].upper() + "\0"
    separators = " \t,"
    si = 0
    while line[si] != "\0":
        if line[si] in separators:
            si += 1
            continue
        if line[si] in "/-":
            si += 1
        bx = si
        while line[si] not in separators + "\0" and si - bx < 23:
            si += 1
        size = si - bx
        if size >= 5 and line[bx:bx + 5] == "NOKBC" and (size == 5 or line[bx + 5] == ":"):
            return True
    return False


def check_early_nokbc(loader):
    source = "\n".join(" ".join(line.split(";", 1)[0].split())
                       for line in loader.splitlines() if line.split(";", 1)[0].strip())
    init = literal(source, r"(?s)^do_init:\n(.*?)^init_fail:", "DOS init entry")[1]
    parser = literal(source, r"^parse_cmdline:\n((?:(?!^\w+:).+\n)+)",
                     "DOS command-line parser")[1]
    calls = re.findall(r"^call (?:parse_cmdline|callcore)$", init, re.M)
    if calls[:2] != ["call parse_cmdline", "call callcore"]:
        raise ValueError("DOS init must parse options before its first callcore")
    literal(init, r"^mov eax, FN_INIT\nmov ebx, \[drv_lin\]\nadd ebx, params\ncall callcore$",
            "DOS FN_INIT callcore")
    literal(source, r"^callcore:\n(?:(?!^[a-z_]\w*:).*\n)*?call a20_enable$",
            "DOS callcore raw A20 entry")
    # At the cap the copy relies on the last initialized byte staying zero.
    literal(source, rf"^optline times {OPTLINE_COPY_LIMIT + 1} db 0$",
            "DOS zero-initialized option buffer with room for a terminator")
    literal(parser, r"^" + re.escape(NOKBC_LOOP) + r"$",
            "DOS option copy limit, terminator and resident NOKBC parser")


def early_nokbc_self_test(loader):
    check_early_nokbc(loader)
    mutations = {
        "copy limit": loader.replace(f"cmp bx, {OPTLINE_COPY_LIMIT}\n",
                                     f"cmp bx, {OPTLINE_COPY_LIMIT - 1}\n", 1),
        "missing terminator": loader.replace("mov byte [optline+bx], 0", "nop", 1),
        "missing bit": loader.replace("or word [cb+CB_OPTS], OPT_NOKBC", "nop", 1),
        "late parse": loader.replace("        call parse_cmdline\n", "", 1).replace(
            "        call callcore\n        test eax, eax\n        jnz .skip_modules\n",
            "        call callcore\n        call parse_cmdline\n"
            "        test eax, eax\n        jnz .skip_modules\n", 1),
    }
    for name, mutant in mutations.items():
        if mutant == loader:
            raise ValueError(f"DOS NOKBC mutation did not apply ({name})")
        try:
            check_early_nokbc(mutant)
        except ValueError:
            continue
        raise ValueError(f"DOS resident parser accepted a mutation ({name})")
    print(f"DOS resident NOKBC before FN_INIT: {len(mutations)}/{len(mutations)} mutations rejected")
    print(f"DOS option copy: {OPTLINE_COPY_LIMIT}-byte limit and NUL termination checked")

    table = Path(__file__).with_name("nokbc_cases.h").read_text(encoding="ascii")
    rows = table.splitlines()[1:]
    for row in rows:
        match = re.fullmatch(r'NOKBC_CASE\(("(?:[^"\\]|\\.)*"), ([01])\)', row)
        if not match:
            raise ValueError(f"invalid DOS NOKBC test vector: {row}")
        tail, expected = ast.literal_eval(match[1]), int(match[2])
        if model_nokbc(tail) != expected:
            raise ValueError(f"DOS resident NOKBC model disagrees for {tail!r}")
    print(f"DOS resident NOKBC model: {len(rows)} shared option vectors passed")


def check_pair(core, driver, version):
    if len(core) < 76 or struct.unpack_from("<I", core, 72)[0] != version:
        raise ValueError("PLATCORE.BIN pairing dword at +72 must equal WIN_DOS_VERSION")
    # Match the read and comparisons in order with their adjacent Jcc
    # instructions. In 16-bit code these have signed rel8 or rel16 offsets.
    jb = rb"(?:\x72.|\x0f\x82..)"
    jne = rb"(?:\x75.|\x0f\x85..)"
    match = literal(
        driver,
        rb"(?s)\xb4\x3f\xb9\x54\x00\x8b\x16..\xcd\x21" + jb +
        rb"\x83\xf8\x4c(?P<short_read>" + jb + rb")" +
        rb"\x8b\x1e..\x66\x81\x3fW3CI(?P<magic>" + jne + rb")" +
        rb"\x66\x81\x7f\x04\x00\x40\x00\x80" + jne +
        rb"\x66\x81\x7f\x48(?P<version>.{4})(?P<pairing>" + jne + rb")",
        "assembled loader header read and reject branches")
    if struct.unpack("<I", match["version"])[0] != version:
        raise ValueError("PLATDRV.SYS pairing comparison must use WIN_DOS_VERSION")
    targets = set()
    for name in ("short_read", "magic", "pairing"):
        branch = match[name]
        displacement = int.from_bytes(branch[len(branch) // 2:], "little", signed=True)
        targets.add(match.end(name) + displacement)
    if len(targets) != 1 or not match.end() < next(iter(targets)) < len(driver):
        raise ValueError("PLATDRV.SYS header checks must jump to the same reject address")
    return match


def dos_skew_cases(core, prefix, version, length, sig, mask, require_suffix, l_core):
    if len(prefix) < 84 or prefix[76:80] == b"RCAP":
        raise ValueError("expected a real prefix core with code after its old header")
    wrong_pair = prefix[:72] + struct.pack("<I", version ^ 1) + prefix[76:]
    cases = [
        ("suffix core", core[:80] + struct.pack("<I", 0x20), 84, 0x8000002e),
        ("identity-only core", core[:80] + struct.pack("<I", 0x40), 84, 0x8000000e),
        ("same-pair prefix core", prefix, 84, 0x8000000e),
        ("wrong-pair prefix core", wrong_pair, 84, None),
        ("field without suffix bit", core[:80] + struct.pack("<I", 1), 84, 0x8000000e),
        ("bad field signature", core[:76] + b"BAD!" + core[80:84], 84, 0x8000000e),
    ]
    if l_core is not None:
        cases.insert(1, ("slice L core" if require_suffix else "older loader, slice L core",
                         l_core, 84, 0x8000006e if require_suffix else 0x8000002e))
    for read in range(76, 84):
        cases.append((f"suffix core short read {read} with stale tail", core, read, 0x8000000e))
        cases.append((f"prefix core short read {read} with stale tail", prefix, read, 0x8000000e))
    for name, image, read, expected in cases:
        header = image[:read] + core[read:84]
        actual = None
        if read >= 76 and header[:4] == b"W3CI" and struct.unpack_from(
                "<I", header, 4)[0] == 0x80004000 and struct.unpack_from(
                "<I", header, 72)[0] == version:
            actual = STEP_A_WORDS["PLAT_CAPS_DOS"]
            if read >= length and header[76:80] == sig:
                core_word, = struct.unpack_from("<I", header, 80)
                if not require_suffix or core_word & 0x20:
                    actual |= core_word & mask
        if actual != expected:
            raise ValueError(f"DOS {name}: expected {expected!r}, got {actual!r}")
        print(f"DOS {name}: " + ("rejected" if actual is None else f"{actual:08X}h"))


def check_dos_suffix(core, driver, version, start, prefix, identity, l_core=None):
    baseline = STEP_A_WORDS["PLAT_CAPS_DOS"]
    caps = check_dos_word(driver, version, baseline | (0x60 if identity else 0x20),
                          allow_prefix=True)
    # Match the assembled optional-field block and verify that both branches
    # skip the OR and resume at the common image-size calculation.
    body = literal(driver[start:],
                   rb"(?s)^\x66\x81\x7f\x40RMOD\x75(?P<no_mod>.)"
                   rb"\x66\x8b\x57\x44\x66\x81\xfa\x4c\x40\x00\x80"
                   rb"\x72(?P<low_mod>.)\x66\x3b\x57\x08\x73(?P<high_mod>.)"
                   rb"\x66\x89\x16.."
                   rb"(?P<guard>\x83\xf8(?P<length>.)\x72(?P<short>.))"
                   rb"\x66\x81\x7f\x4c(?P<sig>.{4})\x75(?P<wrong>.)"
                   rb"\x66\x8b\x47\x50(?P<prereq>\xa8\x20\x74(?P<absent>.))?"
                   rb"\x66\x83\xe0(?P<mask>.)"
                   rb"\x66\x09\x06" + struct.pack("<H", caps) +
                   rb"(?=\x66\x8b\x47\x08)", "assembled DOS suffix capability block")
    require_suffix = body["prereq"] is not None
    branches = ["no_mod", "low_mod", "high_mod", "short", "wrong"]
    if require_suffix:
        branches.append("absent")
    for name in branches:
        end = body.start("guard") if name.endswith("_mod") else body.end()
        if body.end(name) + int.from_bytes(body[name], "little", signed=True) != end:
            raise ValueError(f"DOS loader {name} branch has the wrong target")
    length = body["length"][0]
    sig = body["sig"]
    mask = body["mask"][0]
    expected_mask = 0x60 if identity else 0x20
    if require_suffix != bool(identity) or (length, sig, mask) != (84, b"RCAP", expected_mask):
        raise ValueError("DOS loader optional capability field has the wrong guard")
    core_word, = struct.unpack_from("<I", core, 80)
    if core[76:80] != b"RCAP" or core_word != expected_mask:
        raise ValueError("linked DOS core capability field disagrees with publication")
    dos_skew_cases(core, prefix, version, length, sig, mask, require_suffix,
                   core if identity else l_core)
    return start + body.start("wrong"), start + body.start("mask")


def check_provider_extent(core, mapping, expected):
    # Follow the linked i2cif_get entry to the provider it actually returns.
    # Watcom emits MOV EAX, imm32 / RET for this leaf getter.
    base = struct.unpack_from("<I", core, 4)[0]
    symbol = literal(mapping, r"^([0-9a-fA-F]+)\s+i2cif_get_\s*$",
                     "linked i2cif_get")
    entry = int(symbol[1], 16) - base
    if not 0 <= entry <= len(core) - 6 or core[entry] != 0xB8 or core[entry + 5] != 0xC3:
        raise ValueError("DOS core: unexpected provider getter")
    table = struct.unpack_from("<I", core, entry + 1)[0] - base
    if not 0 <= table <= len(core) - expected:
        raise ValueError("DOS core: provider is outside the image")
    size, abi = struct.unpack_from("<II", core, table)
    if (size, abi) != (expected, 1):
        raise ValueError(f"DOS core: expected size {expected}, ABI 1, got size {size}, ABI {abi}")
    if expected == 92 and not all(struct.unpack_from("<II", core, table + 84)):
        raise ValueError("DOS core: missing identity slot")
    print(f"DOS core: linked provider size {size}, ABI {abi}")


def check_built_pair(out, version, self_test, prefix=None):
    core = (out / "PLATCORE.BIN").read_bytes()
    driver = (out / "PLATDRV.SYS").read_bytes()
    match = check_pair(core, driver, version)
    if prefix is None:
        prefix = out / "prefix-core.bin"
    mapping = prefix.with_suffix(".map").read_text(encoding="ascii")
    prefix = prefix.read_bytes()
    check_provider_extent(prefix, mapping, 44)
    identity = identity_switch()
    suffix_branch, _ = check_dos_suffix(core, driver, version, match.end(), prefix, identity)
    if identity:
        suffix = (out / "suffix-core.bin").read_bytes()
        suffix_driver = (out / "suffix-driver.sys").read_bytes()
        check_provider_extent(suffix, (out / "suffix-core.map").read_text(encoding="ascii"), 84)
        suffix_match = check_pair(suffix, suffix_driver, version)
        # Check skew using the new core's actual RCAP word and the old loader's
        # decoded guard and mask. The same decoder checks the old core's RCAP.
        _, old_mask = check_dos_suffix(suffix, suffix_driver, version, suffix_match.end(),
                                       prefix, False, core)
        if self_test:
            bad = suffix_driver[:old_mask] + b"\x60" + suffix_driver[old_mask + 1:]
            try:
                check_dos_suffix(suffix, bad, version, suffix_match.end(), prefix, False)
            except ValueError:
                print("DOS suffix-only loader: linked mask mutation rejected")
            else:
                raise ValueError("DOS suffix-only loader accepted an identity mask")
    print("DOS build pair: PLATCORE.BIN +72 and PLATDRV.SYS compare match WIN_DOS_VERSION %04Xh" % version)
    print("DOS build pair: assembled short-read, W3CI magic and pairing branches share the reject address")
    if self_test:
        wrong = struct.pack("<I", version ^ 1)
        start, end = match.span("version")
        cases = [(core[:75], driver),
                 (core[:72] + wrong + core[76:], driver),
                 (core, driver[:start] + wrong + driver[end:])]
        start, end = match.span("pairing")
        cases.append((core, driver[:start] + b"\x90" * (end - start) + driver[end:]))
        for name in ("pairing", "short_read"):
            start, end = match.span(name)
            displacement_size = (end - start) // 2
            cases.append((core, driver[:end - displacement_size] +
                          b"\0" * displacement_size + driver[end:]))
        for bad_core, bad_driver in cases:
            try:
                check_pair(bad_core, bad_driver, version)
            except ValueError:
                continue
            raise ValueError("DOS build pair accepted a mutation")
        print(f"DOS build pair: {len(cases)}/{len(cases)} mutations rejected")
        bad_driver = driver[:suffix_branch] + b"\0" + driver[suffix_branch + 1:]
        try:
            check_dos_suffix(core, bad_driver, version, match.end(), prefix, identity)
        except ValueError:
            print("DOS suffix: bad signature branch mutation rejected")
        else:
            raise ValueError("DOS suffix capability check accepted a branch mutation")


def publication_words(header, equates, enabled):
    # Resolve project expressions for the existing literal/composite checks.
    # The old literal definitions can be staged independently at switch 0.
    bit = enabled * (0x20 | (0x40 if identity_switch() else 0))
    for name in ("PLAT_CAPS_VXD", "PLAT_CAPS_386", "PLAT_CAPS_DOS"):
        prefix = name + "_PREFIX"
        c = f"#define {name} ({prefix} | PLAT_SUFFIX_CAP | PLAT_IDENT_CAP)"
        asm = f"{name} equ {prefix} | PLAT_SUFFIX_CAP | PLAT_IDENT_CAP"
        old_c = f"#define {name} ({prefix} | PLAT_SUFFIX_CAP)"
        definition = old_c if not identity_switch() and old_c in header.splitlines() else c
        if definition in header.splitlines():
            literal(header, r"^#define PLAT_SUFFIX_CAP \(PLAT_I2C_SUFFIX_PUBLISHED \* PLAT_CAP_I2C_SUFFIX\)$",
                    "C publication expression")
            value = int(literal(header, C_DEFINE % prefix, prefix)[1], 16)
            header = header.replace(definition, f"#define {name} 0x{value | bit:08X}UL")
        if asm in equates.splitlines():
            literal(equates, r"^PLAT_SUFFIX_CAP equ PLAT_I2C_SUFFIX_PUBLISHED \* PLAT_CAP_I2C_SUFFIX$",
                    "NASM publication expression")
            value = int(literal(equates, ASM_EQUATE % prefix, prefix)[1], 16)
            equates = equates.replace(asm, f"{name} equ {value | bit:08X}h")
    return header, equates


def publication_switch():
    root = Path(__file__).resolve().parents[3]
    switch = (root / "common/winusb9x/platpublish.h").read_text(encoding="ascii")
    return int(literal(switch, r"^#define PLAT_I2C_SUFFIX_PUBLISHED ([01])$",
                       "publication switch")[1])


def identity_switch():
    root = Path(__file__).resolve().parents[3]
    switch = (root / "common/winusb9x/platpublish.h").read_text(encoding="ascii")
    return publication_switch() * int(literal(switch, r"^#define PLAT_ACPI_IDS_PUBLISHED ([01])$",
                                              "ACPI identity publication switch")[1])


def step_a_words(enabled=None):
    if enabled is None:
        enabled = publication_switch()
    bits = (0x20 if enabled else 0) | (0x40 if identity_switch() else 0)
    return {name: (expected & ~0x20) | bits for name, expected in STEP_A_WORDS.items()}


def write_candidate_manifest(out):
    from vxdversion import map_bus_interface, read_service0_word, read_version

    words = step_a_words()
    lines = []
    for name in ("PLAT.VXD", "PLAT.386"):
        image = (out / name).read_bytes()
        (major, minor), _ = read_version(image)
        version = f"{major >> 16}.{major & 0xffff}.{minor >> 16}.{minor & 0xffff}"
        is_386 = name == "PLAT.386"
        bus_interface = map_bus_interface(out / ("vxd.map" if is_386 else "vxd9x.map"))
        word = read_service0_word(image, True, bus_interface, is_386)
        lines.extend((f"[{name}]", f"version={version}", f"capabilities={word:08X}h",
                      f"sha256={hashlib.sha256(image).hexdigest()}", ""))

    driver = (out / "PLATDRV.SYS").read_bytes()
    core = (out / "PLATCORE.BIN").read_bytes()
    pair_version, = struct.unpack_from("<I", core, 72)
    check_pair(core, driver, pair_version)
    base = STEP_A_WORDS["PLAT_CAPS_DOS"]
    check_dos_word(driver, pair_version, base)
    extension = (publication_switch() << 5) | (identity_switch() << 6)
    if extension and (core[76:80] != b"RCAP" or
                      struct.unpack_from("<I", core, 80)[0] != extension):
        raise ValueError("candidate DOS core capability field disagrees with publication")
    extent = 44 + 40 * publication_switch() + 8 * identity_switch()
    check_provider_extent(core, (out / "core.map").read_text(encoding="ascii"), extent)
    lines.extend(("[DOS]", f"version=0.1.{identity_switch()}.0",
                  f"capabilities={base | extension:08X}h",
                  f"PLATDRV.SYS.sha256={hashlib.sha256(driver).hexdigest()}",
                  f"PLATCORE.BIN.sha256={hashlib.sha256(core).hexdigest()}", ""))
    (out / "candidate.ini").write_bytes("\r\n".join(lines).encode("ascii"))


def main():
    host = Path(__file__).resolve().parents[1]
    header = host.parents[1] / "common" / "winusb9x" / "winapi.h"
    try:
        enabled = publication_switch()
        if "--asm-switch" in sys.argv[1:]:
            print(enabled)
            return 0
        if "--asm-ident-switch" in sys.argv[1:]:
            print(identity_switch())
            return 0
        if "--candidate-manifest" in sys.argv[1:]:
            write_candidate_manifest(Path(sys.argv[sys.argv.index("--candidate-manifest") + 1]))
            return 0
        definitions = header.read_text(encoding="ascii")
        loader = (host / "dos" / "winstor.asm").read_text(encoding="ascii")
        equates = (host / "inc" / "platid.inc").read_text(encoding="ascii")
        definitions, equates = publication_words(definitions, equates, enabled)
        if "--self-test" in sys.argv[1:]:
            self_test()
        if "--step-a" in sys.argv[1:]:
            errors = version_errors(definitions, loader, equates)
            if identity_switch():
                name = "PLAT_CAP_ACPI_IDS"
                c_bit = int(literal(definitions, C_DEFINE % name, "winapi.h " + name)[1], 16)
                asm_bit = int(literal(equates, ASM_EQUATE % name, "platid.inc " + name)[1], 16)
                if (c_bit, asm_bit) != (0x40, 0x40):
                    errors.append(f"{name} must be 0x00000040 in C and NASM")
            for name, expected in step_a_words(enabled).items():
                failures = step_a_word_errors(definitions, equates, name, expected)
                errors.extend(failures)
                if not failures:
                    print(f"Step A capability: {name} = {expected:08X}h")
            if errors:
                raise ValueError("\n".join(errors))
            if "--built-pair" in sys.argv[1:]:
                out = Path(sys.argv[sys.argv.index("--built-pair") + 1])
                version = WIN_DOS_VERSION
                check_built_pair(out, version, "--self-test" in sys.argv[1:])
                print(f"Step A DOS pair: capability word {step_a_words(enabled)['PLAT_CAPS_DOS']:08X}h")
            return 0
        errors = mismatches(definitions, loader, equates, enabled)
        if errors:
            raise ValueError("\n".join(errors))
        check_pair_source(loader)
        print("DOS loader source: short-read, W3CI magic and pairing branches share .bad")
        print("Capability check: DOS version and published capability constants match")
        if "--built-pair" in sys.argv[1:]:
            out = Path(sys.argv[sys.argv.index("--built-pair") + 1])
            version = WIN_DOS_VERSION
            prefix = (Path(sys.argv[sys.argv.index("--prefix-core") + 1])
                      if "--prefix-core" in sys.argv[1:] else None)
            check_built_pair(out, version, "--self-test" in sys.argv[1:], prefix)
        elif "--self-test" in sys.argv[1:]:
            pair_source_self_test(loader)
            check_a20_order(loader)
            print("DOS A20 source order: /NOKBC tries port 92h before XMS, legacy tries XMS first")
            a20_order_self_test(loader)
            early_nokbc_self_test(loader)
    except (OSError, ValueError, struct.error) as error:
        print("Capability check: %s" % error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
