"""Validate the probe build destination before it is created or written."""

import os
from pathlib import Path
import stat
import sys


def checked_stat(path):
    info = path.lstat()
    if (stat.S_ISLNK(info.st_mode) or
            getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT):
        raise ValueError(f"reparse point at {path}")
    return info


def disk_name(path, names):
    # Exact directory entries take precedence over filesystem aliases.
    if path.name in names:
        return path.name
    try:
        name = path.resolve(strict=True).name
    except FileNotFoundError:
        return path.name
    if name not in names:
        raise ValueError(f"{path} did not resolve to a listed directory entry")
    return name


def check_tree(probe):
    pending = [probe]
    while pending:
        path = pending.pop()
        info = checked_stat(path)
        resolved = path.resolve(strict=True)
        if resolved.parts[:len(probe.parts)] != probe.parts:
            raise ValueError(f"{path} resolves outside the probe directory: {resolved}")
        if stat.S_ISDIR(info.st_mode):
            with os.scandir(path) as entries:
                pending.extend(path / entry.name for entry in entries)
        elif path.parts == probe.parts:
            raise ValueError(f"{probe} is not a directory")


def check_output(parent, probe):
    for path in (*reversed(probe.parents), probe):
        try:
            checked_stat(path)
        except FileNotFoundError:
            pass

    parent = parent.resolve()
    if probe.parent.resolve().parts != parent.parts:
        raise ValueError(f"{probe} is outside the expected probe output path")
    try:
        with os.scandir(parent) as entries:
            names = {entry.name for entry in entries}
    except FileNotFoundError:
        names = set()

    name = disk_name(probe, names)
    if name != disk_name(parent / "probe", names):
        raise ValueError(f"{probe} is outside the expected probe output path")
    if name in names:
        check_tree(parent / name)


if __name__ == "__main__":
    try:
        check_output(*(Path(path).absolute() for path in sys.argv[1:]))
    except (OSError, ValueError) as exc:
        sys.exit(f"Refusing probe output: {exc}")
