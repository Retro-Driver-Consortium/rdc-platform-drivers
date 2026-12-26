"""Audit the direct I/O sites in the DOS platform and resident loader."""
import ast
from collections import defaultdict
from itertools import product
import operator
from pathlib import Path
import re
import sys

HOST = Path(__file__).resolve().parents[1]
DOS = HOST / "dos"
SRC = HOST.parents[1]
# C objects in the DOS core link in build.cmd.
CORE_SOURCES = {
    SRC / "common" / "winusb9x": "winlib pci acpi acpigpio",
    SRC / "i2c" / "i2chid": "i2c i2cif dwi2c gpio",
    SRC / "common" / "i2c": "i2c_result",
    HOST / "core": "corent evring hostopt modload",
    DOS: "platdos",
}
CORE_INCLUDES = (HOST / "core", HOST / "inc", SRC / "common/winusb9x",
                 SRC.parent / "include", SRC / "i2c/i2chid", SRC / "common/i2c",
                 SRC / "smbus/smbtp", SRC / "input/ps2tp")
C_INCLUDE = re.compile(r'^\s*#\s*include\s*(?:"([^"\n]+)"|<([^>\n]+)>)', re.M)
C_NAME = r"[a-zA-Z_]\w*"
C_DEFINE = re.compile(rf"^[ \t]*#[ \t]*define[ \t]+({C_NAME})\b(?!\()[ \t]*([^\n]+)", re.M)
C_ENUM = re.compile(rf"\benum(?:\s+{C_NAME})?\s*\{{([^{{}}]*)\}}")
C_INTEGER = re.compile(r"\b(0[xX][0-9A-Fa-f]+|[1-9][0-9]*|0[0-7]*)((?:[uU](?:ll|LL|[lL])?|(?:ll|LL|[lL])[uU]?)?)\b")
C_CHAR = r"'(?:\\.|[^'\\])*'"
C_TOKEN = re.compile(rf"{C_CHAR}|\w+|<<|>>|<=|>=|==|!=|&&|\|\||[^\s]")
C_QUALIFIERS = {"const", "volatile", "static", "extern", "auto", "register"}
C_INTEGER_TYPES = {"char", "short", "int", "long", "signed", "unsigned", "_Bool"}
C_TYPEDEF = re.compile(rf"\btypedef\s+((?:{C_NAME}\s+)+)({C_NAME})\s*;")
C_DECLARATOR = rf"(?:\(\s*)*{C_NAME}\s*(?:\)\s*)*"
C_INITIALIZER = re.compile(
    rf"\b((?:{C_NAME}\s+)+)((?:\*\s*)*{C_DECLARATOR}(?:\[[^;]*?\]\s*)?[=,][^;]+);")
C_UNARY = {"+": operator.pos, "-": operator.neg, "~": operator.invert,
           "!": lambda value: int(not value)}
# Precedence increases by row.
C_OPERATORS = (
    {"||": lambda a, b: int(bool(a or b))},
    {"&&": lambda a, b: int(bool(a and b))},
    {"|": operator.or_},
    {"^": operator.xor},
    {"&": operator.and_},
    {"==": operator.eq, "!=": operator.ne},
    {"<": operator.lt, "<=": operator.le, ">": operator.gt, ">=": operator.ge},
    {"<<": operator.lshift, ">>": operator.rshift},
    {"+": operator.add, "-": operator.sub},
    {"*": operator.mul, "/": None, "%": None},
)
C_BINARY = {op: (level, fn) for level, row in enumerate(C_OPERATORS, 1)
            for op, fn in row.items()}
C_INT = (32, True)
C_UINT = (32, False)
KBC_PORTS = {0x60, 0x64}
C_IO = re.compile(r"\b(?:in|out)[bwl]\b")
C_FUNCTION = re.compile(r"^\w[\w *]*?\b(\w+)\([^;{}]*\)\s*\{(.*?)^\}", re.M | re.S)
ASM_LABEL = re.compile(r"^([a-z_.$?][\w.$?@]*):\s*", re.I)
ASM_BRANCH = re.compile(r"\b(j\w+|call|loop\w*)\s+(.*)$")
ASM_TARGET = re.compile(r"(?<![\w.$?@])[a-z_.$?][\w.$?@]*")
ASM_BARE_LABEL = re.compile(r"^([a-z_.$?][\w.$?@]*)(?:\s+|$)")
ASM_ALIAS = re.compile(r"^(?:%define\s+\S+|\S+:?\s+equ)\s+(.*)$")
ASM_IO = re.compile(r"\b(in|out|ins[bwd]?|outs[bwd]?)\s+([^;]+)$", re.I)
# The only computed port operands are the checked video ports and fixed COM1.
C_COMPUTED = {
    "scr_putc": {"crtc", "(u16)(crtc+1)"},
    "plat_putc": {"com_port", "(u16)(com_port+5)"},
}


def asm_port(operand):
    operand = re.sub(r"^(?:strict|byte)\s+", "", operand.strip().lower())
    if re.fullmatch(r"[0-9][0-9a-f]*h", operand):
        return int(operand[:-1], 16)
    if re.fullmatch(r"0x[0-9a-f]+", operand):
        return int(operand, 16)
    if re.fullmatch(r"[0-9]+", operand):
        return int(operand, 10)
    raise ValueError(f"unresolved I/O port {operand!r}")


def asm_listing(source):
    scope = block = ""
    labels = {}
    listing = []
    # Strip quoted data and comments before looking for instruction tokens.
    source = re.sub(r"\\[ \t]*\n", " ", source)
    lines = [re.sub(r"('[^']*'|\"[^\"]*\")", "", line).split(";", 1)[0].strip().lower()
             for line in source.splitlines()]
    targets = {name for line in lines if (branch := ASM_BRANCH.search(line))
               for name in ASM_TARGET.findall(branch[2])}
    targets.update(name for line in lines if (alias := ASM_ALIAS.match(line))
                   for name in ASM_TARGET.findall(alias[1]))
    # NASM permits a referenced label to be declared without a colon.
    targets.update("." + name.rsplit(".", 1)[1] for name in list(targets) if "." in name)
    for line_no, line in enumerate(lines, 1):
        if ASM_ALIAS.match(line):
            listing.append((line_no, scope, block, line))
            continue
        label = ASM_LABEL.match(line)
        if not label:
            bare = ASM_BARE_LABEL.match(line)
            if bare and bare[1] in targets:
                label = bare
        while label:
            name = label[1]
            if not name.startswith("."):
                scope = name
            block = scope + name if name.startswith(".") else name
            if block in labels:
                raise ValueError(f"winstor.asm:{line_no}: duplicate label {block}")
            labels[block] = len(listing)
            line = line[label.end():]
            label = ASM_LABEL.match(line)
        if line:
            asm = re.sub(r"\s*,\s*", ", ", " ".join(line.split()))
            listing.append((line_no, scope, block, asm))
    return listing, labels


def check_asm(source, name="winstor.asm"):
    listing, _ = asm_listing(source)
    for line_no, scope, _, line in listing:
        io = ASM_IO.search(line)
        if not io:
            continue
        op, operands = io.groups()
        args = operands.split(",")
        try:
            if line[:io.start()].strip():
                raise ValueError("unexpected label or prefix on I/O instruction")
            if op not in ("in", "out") or len(args) != 2:
                raise ValueError("indirect I/O instruction")
            port = asm_port(args[1 if op == "in" else 0])
            if port in KBC_PORTS:
                raise ValueError(f"8042 I/O under {scope or 'no label'}")
        except ValueError as error:
            raise ValueError(f"{name}:{line_no}: {error}") from error


def c_operand(source):
    """Return the first argument, keeping nested casts and parentheses."""
    start = re.match(r"\s*\(", source)
    if not start:
        raise ValueError("indirect reference to a port helper")
    depth = 0
    for match in C_TOKEN.finditer(source, start.end()):
        token = match[0]
        if depth == 0 and token in (",", ")"):
            return source[start.end():match.start()].strip()
        if token in ("(", "[", "{"):
            depth += 1
        elif token in (")", "]", "}"):
            depth -= 1
    raise ValueError("unterminated port operand")


def c_code(source, keep_strings=False, keep_chars=False):
    return re.sub(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'',
                    lambda m: m[0] if (keep_strings and m[0].startswith('"')
                                       or keep_chars and m[0].startswith("'"))
                  else "\n" * m[0].count("\n") or " ", source, flags=re.S)


def c_integer(match):
    digits, suffix = match.groups()
    suffix = (suffix or "").lower()
    base = 8 if digits.startswith("0") and digits[1:2].lower() != "x" else 0
    value = int(digits, base)
    # int and long have the same width and range on Watcom 32-bit.
    widths = (64,) if "ll" in suffix else (32, 64)
    signs = (False,) if "u" in suffix else (True, False) if digits.startswith("0") else (True,)
    for bits, signed in product(widths, signs):
        if value < 1 << (bits - signed):
            return value, (bits, signed)
    raise ValueError("C integer literal out of range")


def c_integer_type(words, typedefs):
    words = [word for word in words if word not in C_QUALIFIERS]
    if len(words) == 1 and words[0] in typedefs:
        return typedefs[words[0]]
    if not words or not C_INTEGER_TYPES.issuperset(words):
        return None
    # The linked DOS core uses Watcom's 32-bit C model.
    if "_Bool" in words:
        return 1, False
    bits = (8 if "char" in words else 16 if "short" in words else
            64 if words.count("long") == 2 else 32)
    return bits, "unsigned" not in words and ("char" not in words or "signed" in words)


def c_convert(value, integer_type):
    bits, signed = integer_type
    if bits == 1:
        return int(bool(value))
    value %= 1 << bits
    if signed and value >= 1 << (bits - 1):
        value -= 1 << bits
    return value


def c_promote(integer_type):
    return C_INT if integer_type[0] < 32 else integer_type


def c_common_type(left_type, right_type):
    # Both operands have already been promoted. A wider signed type can
    # represent every value of a narrower unsigned type.
    if left_type[0] == right_type[0]:
        return left_type[0], left_type[1] and right_type[1]
    return max(left_type, right_type)


def c_binary_values(op, fn, left_values, right_values):
    result = set()
    if op in ("&&", "||"):
        known = {bool(value) for value, _ in left_values | right_values}
        if op == "&&" and False in known:
            result.add((0, C_INT))
        if op == "||" and True in known:
            result.add((1, C_INT))
    for (left, left_type), (right, right_type) in product(left_values, right_values):
        left_type, right_type = c_promote(left_type), c_promote(right_type)
        if op in ("<<", ">>"):
            result_type = left_type
            if not 0 <= right < left_type[0]:
                continue
        else:
            result_type = c_common_type(left_type, right_type)
            left = c_convert(left, result_type)
            right = c_convert(right, result_type)
        if op in ("&&", "||", "==", "!=", "<", "<=", ">", ">="):
            result_type = C_INT
        if fn is not None:
            value = int(fn(left, right))
        elif right:
            quotient = abs(left) // abs(right)
            if (left < 0) != (right < 0):
                quotient = -quotient
            value = quotient if op == "/" else left - quotient * right
        else:
            continue
        result.add((c_convert(value, result_type), result_type))
    return result


def c_conditional_values(condition, yes, no):
    tests = {bool(value) for value, _ in condition}
    result = set()
    for selected, other, take_branch in ((yes, no, True), (no, yes, False)):
        if tests and take_branch not in tests:
            continue
        if not other:
            result.update(selected)
        for (value, kind), (_, other_kind) in product(selected, other):
            result_type = c_common_type(c_promote(kind), c_promote(other_kind))
            result.add((c_convert(value, result_type), result_type))
    return result


def c_expand_macros(tokens, constants, expanding=frozenset()):
    # Substitute object-like macros before parsing so their operators retain C precedence.
    choices = []
    for token in tokens:
        definitions = constants.get(token, ())
        replacements = [value for value, kind in definitions if kind is None]
        forms = []
        if token not in expanding:
            for replacement in replacements:
                forms.extend(c_expand_macros(C_TOKEN.findall(replacement), constants,
                                            expanding | {token}))
        if not forms or any(kind is not None for _, kind in definitions):
            forms.append((token,))
        choices.append(forms)
    for selection in product(*choices):
        yield tuple(token for form in selection for token in form)


def c_port_values(expression, constants, typedefs):
    return {value for value, _ in c_expression_values(expression, constants, typedefs, frozenset())}


def c_expression_values(expression, constants, typedefs, expanding):
    return {value
            for tokens in c_expand_macros(C_TOKEN.findall(expression), constants, expanding)
            for value in c_evaluate(tokens, constants, typedefs, expanding)}


def c_evaluate(tokens, constants, typedefs, expanding):
    index = 0

    def peek():
        return tokens[index] if index < len(tokens) else ""

    def take():
        nonlocal index
        token = peek()
        index += 1
        return token

    def require(token):
        if take() != token:
            raise ValueError("unsupported C expression")

    def unary():
        token = take()
        if token in C_UNARY:
            values = unary()
            if token == "!":
                return {(int(not value), C_INT) for value, _ in values}
            promoted = ((value, c_promote(kind)) for value, kind in values)
            return {(c_convert(C_UNARY[token](value), kind), kind)
                    for value, kind in promoted}
        if token in ("(", "sizeof"):
            if token == "sizeof":
                require("(")
            close = index
            while close < len(tokens) and re.fullmatch(C_NAME, tokens[close]):
                close += 1
            integer_type = (c_integer_type(tokens[index:close], typedefs)
                            if close < len(tokens) and tokens[close] == ")" else None)
            if integer_type:
                while index <= close:
                    take()
                if token == "sizeof":
                    return {(max(1, integer_type[0] // 8), C_UINT)}
                return {(c_convert(value, integer_type), integer_type) for value, _ in unary()}
            if token == "(":
                values = expr()
                require(")")
                return values
            raise ValueError("unsupported sizeof operand")
        if match := C_INTEGER.fullmatch(token):
            return {c_integer(match)}
        if re.fullmatch(C_CHAR, token):
            char = ast.literal_eval(token)
            return {(ord(char), C_INT)} if len(char) == 1 else set()
        if re.fullmatch(C_NAME, token):
            if token in expanding:
                return set()
            return {
                (c_convert(value, integer_type), integer_type)
                for definition, integer_type in constants.get(token, ())
                if integer_type is not None
                for value, _ in c_expression_values(definition, constants, typedefs,
                                                    expanding | {token})
            }
        raise ValueError("unsupported C expression")

    def expr(min_level=0):
        values = unary()
        while (entry := C_BINARY.get(peek())) and entry[0] >= min_level:
            level, fn = entry
            op = take()
            values = c_binary_values(op, fn, values, expr(level + 1))
        if min_level == 0 and peek() == "?":
            take()
            yes = expr()
            require(":")
            no = expr()
            return c_conditional_values(values, yes, no)
        return values

    try:
        values = expr()
        return values if not peek() else set()
    except (SyntaxError, ValueError):
        return set()


def check_com_base(source):
    for write in re.finditer(
            r"\bcom_port\s*(?:(?P<assign>=(?!=))|[+*/%&|^<>-]+=|\+\+|--)\s*"
            r"|(?:\+\+|--|(?<!&)&(?!&))\s*\bcom_port\b", source):
        value = re.match(r"(0|0x3f8)\s*;", source[write.end():], re.I)
        if not write["assign"] or not value:
            raise ValueError("platdos.c: com_port must be assigned only 0 or 0x3F8")


def c_entries(body):
    """Split declarators or enumerators at top-level commas."""
    depth = start = 0
    for match in C_TOKEN.finditer(body):
        token = match[0]
        if token == "," and depth == 0:
            yield body[start:match.start()].strip()
            start = match.end()
        elif token in ("(", "[", "{"):
            depth += 1
        elif token in (")", "]", "}"):
            depth -= 1
    yield body[start:].strip()


def c_constants(code, typedefs):
    for name, value in C_DEFINE.findall(code):
        yield name, value, None

    code = re.sub(r"^[ \t]*#[^\n]*", "", code, flags=re.M)
    for specifiers, declarators in C_INITIALIZER.findall(C_ENUM.sub("int ", code)):
        words = [word for word in specifiers.split() if word not in C_QUALIFIERS]
        enum_type = len(words) == 2 and words[0] == "enum"
        integer_type = (32, True) if enum_type else c_integer_type(words, typedefs)
        if integer_type:
            for entry in c_entries(declarators):
                if match := re.fullmatch(rf"({C_DECLARATOR})=\s*(.+)", entry, re.S):
                    name = re.search(C_NAME, match[1])[0]
                    value = match[2]
                    if value.startswith("{") and value.endswith("}"):
                        value = value[1:-1].strip().removesuffix(",")
                    yield name, value, integer_type

    for body in C_ENUM.findall(code):
        previous = None
        for entry in c_entries(body):
            match = re.fullmatch(rf"({C_NAME})(?:\s*=\s*(.+))?", entry, re.S)
            if match:
                name, value = match.groups()
                yield name, value or (f"{previous} + 1" if previous else "0"), (32, True)
                previous = name


def read_c_header(path):
    return path.read_text(encoding="ascii")


def linked_sources(path, source, read_header):
    seen = {path.resolve()}
    pending = [(path, source)]
    while pending:
        current, text = pending.pop()
        yield text
        for quoted, angled in C_INCLUDE.findall(c_code(text, keep_strings=True)):
            directories = (current.parent, *CORE_INCLUDES) if quoted else CORE_INCLUDES
            for directory in directories:
                header = (directory / (quoted or angled)).resolve()
                if header.is_relative_to(SRC.parent) and header.is_file():
                    if header not in seen:
                        seen.add(header)
                        pending.append((header, read_header(header)))
                    break


def check_core_literals(source, path=None, read_header=read_c_header):
    constants = defaultdict(set)
    sources = (source,) if path is None else linked_sources(path, source, read_header)
    code = [c_code(re.sub(r"\\\n", "", text), keep_chars=True) for text in sources]
    typedefs = {}
    pending = {name: words.split() for text in code for words, name in C_TYPEDEF.findall(text)}
    while pending:
        resolved = {name: kind for name, words in pending.items()
                    if (kind := c_integer_type(words, typedefs))}
        if not resolved:
            break
        typedefs.update(resolved)
        pending = {name: words for name, words in pending.items() if name not in resolved}
    for text in code:
        for name, value, integer_type in c_constants(text, typedefs):
            # Keep all candidates, even across scopes and preprocessing branches.
            constants[name].add((value.strip(), integer_type))

    source = code[0]
    calls = re.sub(C_CHAR, lambda match: " " * len(match[0]), source)
    for io in re.finditer(C_IO.pattern + r"(?=\s*\()", calls):
        port = c_operand(source[io.end():])
        values = c_port_values(port, constants, typedefs)
        # An unsupported expression cannot clear a known 8042 name.
        unresolved_kbc = not values and any(
            c_port_values(name, constants, typedefs) & KBC_PORTS
            for name in C_TOKEN.findall(port) if name in constants)
        if {value & 0xffff for value in values} & KBC_PORTS or unresolved_kbc:
            line = source.count("\n", 0, io.start()) + 1
            filename = path.name if path else "DOS core"
            raise ValueError(f"{filename}:{line}: literal 8042 I/O port {port}")


def check_c(source, filename="platdos.c"):
    source = c_code(source)
    if filename == "platdos.c":
        check_com_base(source)
    functions = list(C_FUNCTION.finditer(source))
    for io in C_IO.finditer(source):
        name = next((fn[1] for fn in functions if fn.start(2) <= io.start() < fn.end(2)), "")
        try:
            port = c_operand(source[io.end():])
            if re.sub(r"\s+", "", port) in C_COMPUTED.get(name, ()):
                continue
            if not re.fullmatch(r"0[xX][0-9A-Fa-f]+|[1-9][0-9]*|0[0-7]*", port):
                raise ValueError(f"unresolved I/O port {port!r}")
            value = int(port, 8 if port.startswith("0") and port[1:2].lower() != "x" else 0)
            if value not in KBC_PORTS:
                continue
            raise ValueError(f"8042 I/O in {name or 'unknown scope'}")
        except ValueError as error:
            line = source.count("\n", 0, io.start()) + 1
            raise ValueError(f"{filename}:{line}: {error}") from error

def self_test():
    asm = "a20: in al, 92h\n    out 92h, al\n"
    c = "void timer(void)\n{\n    outb(0x61, 0);\n}\n"
    check_asm(asm)
    check_c(c)
    com = "static u16 com_port = 0;\nvoid init(void) { com_port = 0x3F8; }"
    pci = "void pci(void) { outl(0xCF8, 0); inl(0xCFC); }"
    check_c(com)
    check_core_literals(pci)
    corent = HOST / "core/corent.c"
    original = corent.read_text(encoding="ascii")
    anchor = "    f = irq_save();"
    if anchor not in original:
        raise ValueError("corent.c mutation anchor missing")
    named = original.replace(anchor, "    inb((u16)KBC_STATUS);\n" + anchor, 1)

    def check_linked(text):
        check_core_literals(text, corent)

    def mutated_header(path):
        text = read_c_header(path)
        if path == (SRC.parent / "include/plat_smb_bus.h").resolve():
            text += "\n#define KBC_STATUS (0x60u)\n"
        return text

    def at_anchor(text):
        return original.replace(anchor, "    " + text + "\n" + anchor, 1)

    for prefix, text in (
            ("const unsigned short KBC_STATUS = 0x64;\n", "inb(KBC_STATUS);"),
            ("", "{ const unsigned short KBC_STATUS = 0x60; outb(KBC_STATUS, 0); }"),
            ("enum { KBC_STATUS = 0x64 };\n", "inw(KBC_STATUS);"),
            ("const int KBC_BASE = 0x60;\nstatic const int KBC_STATUS = KBC_BASE + 4;\n",
             "outw(KBC_STATUS, 0);"),
            ("static const unsigned port = (~0u >> 26) + 0x25;\n", "inb(port);"),
            ("static const unsigned long mask = ~0UL;\n", "inb((mask >> 26) + 0x25);"),
            ("", "inb(((0xFFFFFFFFu + 1) >> 26) + 0x64);"),
            ("", "inb((-1 < 1u) ? 0x65 : 0x64);"),
            ("", "inb((0xffffffff >> 26u) + 0x25);"),
            ("", "inb(((-1 >> 26u) == -1) ? 0x64 : 0x65);"),
            ("", "inb((((1 ? -1 : 0u) >> 26) + 0x25));"),
            ("", "inb((((unsigned short)0xffff >> 1u) == 0x7fff) ? 0x64 : 0x65);"),
            ("volatile unsigned short KBC_STATUS = 0x10064UL;\n", "inl(KBC_STATUS);"),
            ("", "{ register const int unused, KBC_STATUS = (1 ? 0x64 : 0x65); "
             "outl(KBC_STATUS, 0); }"),
            ("", "inb((1 ? 0x64 : 0x65));"),
            ("", "inb(((u16)0x10064UL));"),
            ("const int KBC_STATUS = 0x64;\n",
             "inb(KBC_STATUS + runtime_offset());"),
            ("#define KBC_BASE 0x60 + 2\n"
             "const int KBC_STATUS = KBC_BASE * 2;\n", "inb(KBC_STATUS);"),
            ("const int *unused, KBC_STATUS = 0x64;\n", "inb(KBC_STATUS);"),
            ("extern const int (KBC_STATUS) = {0x64};\n", "inb(KBC_STATUS);"),
            ("const int KBC_STATUS = 0x61;\n"
             "void other(void) { const int KBC_STATUS = 0x64; }\n", "inb(KBC_STATUS);")):
        try:
            check_linked(prefix + at_anchor(text))
        except ValueError as error:
            if "literal 8042 I/O" not in str(error):
                raise
        else:
            raise ValueError(f"linked I/O mutation escaped: {prefix}{text}")

    check_linked("const int KBC_STATUS = 0x64;\n" + at_anchor("inb(KBC_STATUS + 1);"))
    check_linked(at_anchor("inb((0 ? 0x64 : 0x65));"))

    check_linked(at_anchor("inb((~0L >> 26) + 0x25);"))
    check_linked(at_anchor("inb(((signed short)-1 < 1) ? 0x65 : 0x64);"))
    check_linked(at_anchor("inb((-1LL < 1U) ? 0x65 : 0x64);"))

    for check, mutant, expected in (
            (check_linked, "#define KBC_STATUS 0x64\n" + named, "literal 8042 I/O"),
            (check_linked, "#define KBC_COMMAND 0x64\n#define KBC_DATA KBC_COMMAND\n"
                           "#define KBC_STATUS KBC_DATA\n" + named, "literal 8042 I/O"),
            (check_linked, "#define KBC_STATUS (((3u << 5) | 2) + 2)\n" + named,
             "literal 8042 I/O"),
            (check_linked, "static const unsigned short KBC_STATUS = (0x60 + 4);\n" + named,
             "literal 8042 I/O"),
            (check_linked, "enum { KBC_BASE = 0x63, KBC_STATUS };\n" + named,
             "literal 8042 I/O"),
            (lambda text: check_core_literals(text, corent, mutated_header), named,
             "literal 8042 I/O"),
            (check_asm, asm + "read: in al, 64h", "8042 I/O"),
            (check_asm, asm + "write: out 0x60, al", "8042 I/O"),
            (check_asm, asm + "write: out dx, al", "unresolved I/O port"),
            (check_c, c.replace("0x61", "0x60"), "8042 I/O"),
            (check_c, com.replace("0x3F8", "0x60"), "com_port"),
            (check_core_literals, pci.replace("0xCF8", "0x64"), "literal 8042 I/O"),
            (check_linked, '#include "core.h"\n' + pci.replace("0xCFC", "((u16)(0x60u))"),
             "literal 8042 I/O"),
            (check_c, c.replace("outb(0x61, 0)", "inb(100)"), "8042 I/O")):
        try:
            check(mutant)
        except ValueError as error:
            if expected in str(error):
                continue
            raise
        raise ValueError(f"I/O mutation escaped: {mutant}")
    print("DOS I/O audit: mutation tests passed")


def main():
    if "--self-test" in sys.argv:
        self_test()
    for path in sorted(DOS.iterdir()):
        if path.suffix in (".asm", ".inc", ".c"):
            check = check_c if path.suffix == ".c" else check_asm
            check(path.read_text(encoding="ascii"), path.name)
    for directory, names in CORE_SOURCES.items():
        for name in names.split():
            path = directory / (name + ".c")
            source = path.read_text(encoding="ascii")
            check_core_literals(source, path)
    print("DOS I/O audit: KBC_PORTS none")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as error:
        sys.exit(str(error))
