"""Generate the DOS Setup catalogue from retired-files.txt."""
from pathlib import Path
import sys


def generate(source, target):
    rows = []
    for line in source.read_text(encoding="ascii").splitlines():
        fields = line.split("#", 1)[0].split()
        if not fields:
            continue
        name, size, digest, _ = fields
        if size == "-":
            continue
        expected = bytes.fromhex(digest)
        if len(expected) != 32:
            raise ValueError(name)
        values = ", ".join(f"0x{byte:02x}" for byte in expected)
        rows.append(f'    {{ "{name}", {int(size)}L, {{ {values} }} }},')
    target.write_bytes(("\r\n".join(rows) + "\r\n").encode("ascii"))


if __name__ == "__main__":
    generate(Path(sys.argv[1]), Path(sys.argv[2]))
