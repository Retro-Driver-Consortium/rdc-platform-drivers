# SPDX-License-Identifier: GPL-2.0-only
"""Bound the legacy NT collector stack from its optimized x86 listing."""

import re
from functools import lru_cache


LIMIT = 2048
ARGUMENT_BYTES = 32
LEAF_BYTES = 64
# The adapter calls these reader accessors outside the collection unit.
EXTERNAL_LEAVES = {"_AcpiDsdt@0", "_AcpiIdentityTable@4"}
ENTRY = "_AcpiNtIdentCollect@24"
PROCEDURE = re.compile(r"^(\S+) PROC\b([^\n]*)\n(.*?)^\1 ENDP\b", re.M | re.S)


def instructions(body):
    code, labels = [], {}
    for line in body.splitlines():
        line = line.split(";", 1)[0].strip()
        if line.endswith(":"):
            labels[line[:-1]] = len(code)
        elif line:
            parts = line.split(None, 1)
            code.append((parts[0].lower(), parts[1] if len(parts) == 2 else ""))
    return code, labels


def jump_targets(operand, code, labels):
    target = operand.removeprefix("SHORT ")
    if target in labels:
        return [labels[target]]
    table = re.fullmatch(r"DWORD PTR (\$\w+)\[\w+\*4\]", target)
    if table and table[1] in labels:
        start = labels[table[1]]
        end = min((index for index in labels.values() if index > start), default=len(code))
        entries = code[start:end]
        if entries and all(op == "dd" and dest in labels for op, dest in entries):
            return [labels[dest] for _, dest in entries]
    raise ValueError("unresolved branch: " + operand)


def measure(listing):
    functions = {match[1]: instructions(match[3]) for match in PROCEDURE.finditer(listing)}
    active = set()

    @lru_cache(maxsize=None)
    def bound(name):
        if name in active:
            raise ValueError("recursive collection call: " + name)
        if name in EXTERNAL_LEAVES:
            return 4 + LEAF_BYTES, (name,)
        if name not in functions:
            raise ValueError("unresolved collection call: " + name)
        active.add(name)
        code, labels = functions[name]
        pending = [(0, 0, None)]
        states = {}
        peak = (4, (name,))  # Return address.
        while pending:
            index, depth, frame = pending.pop()
            # A frame pointer is relevant only while the saved frame is live.
            if frame is not None and depth < frame:
                frame = None
            if index in states:
                if states[index] != (depth, frame):
                    raise ValueError(name + ": inconsistent stack at instruction " + str(index))
                continue
            states[index] = depth, frame
            if not 0 <= index < len(code) or depth < 0:
                raise ValueError(name + ": invalid instruction or stack depth")
            peak = max(peak, (4 + depth, (name,)))
            op, arg = code[index]
            targets = [index + 1]
            if op == "push":
                depth += 4
            elif op == "pop" and arg != "esp":
                depth -= 4
            elif op in ("sub", "add") and arg.startswith("esp, "):
                amount = int(arg[5:])
                depth += amount if op == "sub" else -amount
            elif op == "mov" and arg == "ebp, esp":
                frame = depth
            elif (op == "leave" or (op == "mov" and arg == "esp, ebp")) and frame is not None:
                depth = frame - (4 if op == "leave" else 0)
            elif op == "call":
                size = re.fullmatch(r"[_$]\w+@(\d+)", arg)
                if not size:
                    raise ValueError(name + ": unsupported call: " + arg)
                outgoing = int(size[1])
                if outgoing > depth:
                    raise ValueError(name + ": invalid argument depth for " + arg)
                callee, chain = bound(arg)
                peak = max(peak, (4 + depth - outgoing + max(ARGUMENT_BYTES, outgoing) + callee,
                                  (name, *chain)))
                depth -= outgoing
            elif op == "ret":
                if depth:
                    raise ValueError(name + ": unbalanced return")
                continue
            elif op.startswith("j"):
                branches = jump_targets(arg, code, labels)
                targets = branches if op == "jmp" else targets + branches
            elif (op in {"enter", "leave", "pushad", "popad", "pushfd", "popfd", "db", "dd"}
                  or "esp" in arg.replace(" ", "").split(",") or op.startswith("loop")):
                raise ValueError(name + ": unsupported instruction: " + op + " " + arg)
            pending.extend((target, depth, frame) for target in targets)
        active.remove(name)
        return peak

    return bound(ENTRY)


def check(path):
    try:
        size, chain = measure(path.read_text(encoding="ascii"))
    except (OSError, ValueError) as error:
        return False, str(error)
    names = [re.sub(r"^_|@\d+$", "", name) for name in chain]
    return size <= LIMIT, "%d bytes (limit %d): %s" % (size, LIMIT, " -> ".join(names))
