"""Check VxD RT_VERSION, the exported PLAT services and their capability word."""
import argparse
from pathlib import Path
import re
import struct

from capcheck import C_DEFINE, WIN_386_VERSION, WIN_VERSION, identity_switch, literal, publication_switch


HOST = Path(__file__).resolve().parents[1]


def read_version(data):
    le, = struct.unpack_from("<I", data, 0x3c)
    if data[:2] != b"MZ" or data[le:le + 4] != b"LE\0\0":
        raise ValueError("expected an MZ/LE VxD")
    offset, size = struct.unpack_from("<II", data, le + 0xb8)
    if offset < le + 0xc4 or size < 84 or offset + size > len(data):
        raise ValueError("invalid or missing LE Windows resource table")
    end = offset + size
    while offset + 12 <= end:
        type_tag, kind, name_tag, name, _, length = struct.unpack_from("<BHBHHI", data, offset)
        offset += 12
        if type_tag != 0xff or name_tag != 0xff or offset + length > end:
            raise ValueError("invalid ordinal resource entry")
        if kind == 16 and name == 1:
            total, fixed_size, key = struct.unpack_from("<HH16s", data, offset)
            if not 72 <= total <= length or fixed_size != 52 or key != b"VS_VERSION_INFO\0":
                raise ValueError("invalid VS_VERSION_INFO")
            signature, _, ms, ls = struct.unpack_from("<4I", data, offset + 20)
            if signature != 0xfeef04bd:
                raise ValueError("invalid VS_FIXEDFILEINFO signature")
            return (ms, ls), offset + 20
        offset += length
    raise ValueError("RT_VERSION id 1 missing")


def read_version_texts(data):
    """The StringFileInfo texts, each block walked by the lengths it states."""
    start = read_version(data)[1] - 20
    texts = {}

    def block(at, end, depth):
        length, value_size = struct.unpack_from("<HH", data, at)
        if length < 5 or at + length > end:
            raise ValueError("version block length outside its parent")
        stop = at + length
        key_end = data.index(b"\0", at + 4, stop)
        key = data[at + 4:key_end].decode("ascii")
        value = start + ((key_end + 4 - start) & ~3)
        if value_size and value + value_size > stop:
            raise ValueError("version value outside its block: " + key)
        if depth == 3 and path[1] == "StringFileInfo":
            text = data[value:value + value_size]
            if b"\0" not in text:
                raise ValueError("version text without its end: " + key)
            texts[key] = text.split(b"\0")[0].decode("ascii")
        del path[depth:]
        path.append(key)
        child = start + ((value + value_size + 3 - start) & ~3)
        while child + 5 <= stop:
            child = start + ((block(child, stop, depth + 1) + 3 - start) & ~3)
        return stop

    path = []
    block(start, start + struct.unpack_from("<H", data, start)[0], 0)
    return texts


def check_version_texts(data, name):
    (ms, ls), _ = read_version(data)
    number = "%d.%d.%d.%d" % (ms >> 16, ms & 0xffff, ls >> 16, ls & 0xffff)
    texts = read_version_texts(data)
    description = texts.pop("FileDescription", "")
    if not description.startswith("PLAT platform driver for Windows "):
        raise ValueError("unexpected file description")
    if texts != {"CompanyName": "Retro Driver Consortium", "ProductName": "rdc-platform-drivers",
                 "InternalName": name, "OriginalFilename": name,
                 "FileVersion": number, "ProductVersion": number}:
        raise ValueError("unexpected version texts: %r" % texts)


REDUCED = (2, 0)
CLIENT_FREE = (3, 0)
STEP_A_IMAGES = {"PLAT.VXD": ((2, 0x10000), 0x80000032)}


class VxdImage:
    """Resolve internal 32-bit pointers in the Watcom LE images."""

    def __init__(self, data):
        self.data = data
        le, = struct.unpack_from("<I", data, 0x3c)
        if data[:2] != b"MZ" or data[le:le + 4] != b"LE\0\0":
            raise ValueError("expected an MZ/LE VxD")
        self.pages = self.word(le + 0x14)
        self.page_size = self.word(le + 0x28)
        self.last_page_size = self.word(le + 0x2c) or self.page_size
        objects, count, page_map = struct.unpack_from("<III", data, le + 0x40)
        self.page_map = le + page_map
        self.entries = le + self.word(le + 0x5c)
        self.fixup_pages = le + self.word(le + 0x68)
        self.fixups = le + self.word(le + 0x6c)
        self.fixup_end = le + self.word(le + 0x70)
        self.page_data = self.word(le + 0x80)
        self.names, self.names_size = struct.unpack_from("<II", data, le + 0x88)
        if not (0 < self.last_page_size <= self.page_size and
                le + 0xc4 <= le + objects <= self.page_map <= self.entries <=
                self.fixup_pages <= self.fixups <= self.fixup_end <= self.page_data <= len(data) and
                le + objects + 24 * count <= self.page_map and
                self.page_map + 4 * self.pages <= self.entries and
                self.fixup_pages + 4 * (self.pages + 1) <= self.fixups and
                self.names + self.names_size <= len(data)):
            raise ValueError("invalid LE table bounds")
        self.objects = list(struct.iter_unpack("<6I", data[le + objects:le + objects + 24 * count]))

    def word(self, offset):
        return struct.unpack_from("<I", self.data, offset)[0]

    def locate(self, obj, offset, size):
        if not 1 <= obj <= len(self.objects):
            raise ValueError("invalid LE object number")
        extent, _, _, first, count, _ = self.objects[obj - 1]
        page, within = divmod(offset, self.page_size)
        index = first - 1 + page
        if not (0 <= offset and offset + size <= extent and page < count and 0 <= index < self.pages):
            raise ValueError("LE address outside backed object pages")
        row = self.page_map + 4 * index
        physical = int.from_bytes(self.data[row:row + 3], "big")
        if self.data[row + 3] or not 1 <= physical <= self.pages:
            raise ValueError("expected an enumerated LE page")
        length = self.last_page_size if physical == self.pages else self.page_size
        available = min(length - within, extent - offset)
        pos = self.page_data + (physical - 1) * self.page_size + within
        if size > available or pos + available > len(self.data):
            raise ValueError("LE address outside file-backed page data")
        return index, within, pos, available

    def ddb(self):
        pos, end = self.names, self.names + self.names_size
        ordinals = []
        while pos < end and self.data[pos]:
            length = self.data[pos]
            pos += 1
            if pos + length + 2 > end:
                raise ValueError("truncated LE name table")
            if self.data[pos:pos + length] == b"WINCORE_DDB":
                ordinals.append(struct.unpack_from("<H", self.data, pos + length)[0])
            pos += length + 2
        if len(ordinals) != 1 or ordinals[0] == 0:
            raise ValueError("expected one WINCORE_DDB export")

        ordinal = ordinals[0]
        pos = self.entries
        while pos + 2 <= self.fixup_pages:
            count, kind = struct.unpack_from("<BB", self.data, pos)
            pos += 2
            if not count:
                break
            if not kind:  # Unused ordinal bundle has no object or entries.
                ordinal -= count
                if ordinal <= 0:
                    break
                continue
            widths = {1: 3, 2: 5, 3: 5}
            width = widths.get(kind)
            if width is None or pos + 2 + count * width > self.fixup_pages:
                raise ValueError("unsupported or truncated LE entry bundle")
            obj, = struct.unpack_from("<H", self.data, pos)
            pos += 2
            if ordinal <= count:
                pos += (ordinal - 1) * width
                if kind != 3 or not self.data[pos] & 1:
                    raise ValueError("WINCORE_DDB must be an exported 32-bit entry")
                return obj, self.word(pos + 1)
            ordinal -= count
            pos += count * width
        raise ValueError("WINCORE_DDB export has no LE entry")

    def pointer(self, obj, offset):
        page, source, _, _ = self.locate(obj, offset, 4)
        first, end = struct.unpack_from("<II", self.data, self.fixup_pages + 4 * page)
        if not first <= end <= self.fixup_end - self.fixups:
            raise ValueError("invalid LE fixup page bounds")
        pos, end = self.fixups + first, self.fixups + end
        matches = []
        while pos < end:
            if pos + 4 > end:
                raise ValueError("truncated LE fixup record")
            kind, flags, origin = struct.unpack_from("<BBh", self.data, pos)
            pos += 4
            # Watcom emits single-source internal offset fixups on these pages.
            if kind not in (7, 8) or flags & ~0x50:
                raise ValueError("unsupported LE fixup record")
            obj_width, width = (2 if flags & 0x40 else 1), (4 if flags & 0x10 else 2)
            stop = pos + obj_width + width
            if stop > end:
                raise ValueError("truncated LE fixup target")
            if origin == source and kind == 7:
                target_obj = int.from_bytes(self.data[pos:pos + obj_width], "little")
                target_offset = int.from_bytes(self.data[pos + obj_width:stop], "little")
                matches.append(((target_obj, target_offset), slice(pos, stop)))
            pos = stop
        if len(matches) != 1:
            raise ValueError("expected one internal LE pointer fixup")
        return matches[0]

    def services(self):
        obj, offset = self.ddb()
        _, _, pos, _ = self.locate(obj, offset, 56)
        if self.data[pos + 12:pos + 20] != b"PLAT    ":
            raise ValueError("exported DDB has the wrong name")
        ids = (HOST / "inc" / "platid.h").read_text(encoding="ascii")
        expected = int(literal(ids, C_DEFINE % "PLAT_VXD_ID", "PLAT_VXD_ID")[1], 16)
        device_id = pos + 6
        actual, = struct.unpack_from("<H", self.data, device_id)
        if actual == 0 or actual != expected:
            raise ValueError("exported DDB has the wrong PLAT device ID")
        count = pos + 52
        if self.word(count) != 2:
            raise ValueError("exported DDB must provide exactly two services")
        table, _ = self.pointer(obj, offset + 48)
        table_obj, table_offset = table
        services = [self.pointer(table_obj, table_offset + 4 * index) for index in range(2)]
        return device_id, count, services


def map_bus_interface(path):
    symbols = re.findall(r"^([0-9a-fA-F]{4}):([0-9a-fA-F]{8})[ 	]+"
                         r"_vxd_get_bus_interface[ 	]*$",
                         path.read_text(encoding="ascii"), re.MULTILINE)
    if len(symbols) != 1:
        raise ValueError("expected one _vxd_get_bus_interface in the link map")
    return tuple(int(value, 16) for value in symbols[0])


def service0_code(data, client_free, bus_interface=None, is_386=False):
    image = VxdImage(data)
    device_id, _, ((target, _), (bus_target, _)) = image.services()
    if is_386 and (image.word(device_id + 14) != 0xA0000000 or
                   struct.unpack_from("<H", data, device_id)[0] != 0x6D41):
        raise ValueError("PLAT.386 DDB device ID or init order changed")
    _, _, pos, available = image.locate(*target, 1)
    if not image.objects[target[0] - 1][2] & 4:
        raise ValueError("exported service 0 must point to executable code")
    if bus_target == target or bus_target[0] != target[0]:
        raise ValueError("service targets must be distinct and in the same code object")
    _, _, bus_pos, _ = image.locate(*bus_target, 15)
    # pushfd, pushad, cld, call rel32, mov [esp+28], eax, popad, popfd, ret
    if (data[bus_pos:bus_pos + 4] != b"\x9c\x60\xfc\xe8" or
            data[bus_pos + 8:bus_pos + 15] != b"\x89\x44\x24\x1c\x61\x9d\xc3"):
        raise ValueError("exported service 1 does not implement PlatGetBusInterface")
    displacement, = struct.unpack_from("<i", data, bus_pos + 4)
    callee = bus_target[0], bus_target[1] + 8 + displacement
    image.locate(*callee, 1)
    if client_free and callee != bus_interface:
        raise ValueError("exported service 1 must call the linked _vxd_get_bus_interface")
    mask = rb"(?:\x81\xe1(.{4})|\x83\xe1(.))" if client_free else b""
    version = WIN_386_VERSION if is_386 else WIN_VERSION
    code = re.compile(rb"\xb8" + re.escape(struct.pack("<I", version)) +
                      rb"\xb9(.{4})" + mask + rb"\xf8\xc3", re.DOTALL)
    match = code.match(data, pos, pos + available)
    if match is None:
        raise ValueError("exported service 0 does not implement PlatGetVersion")
    return match


def read_service0_word(data, client_free, bus_interface=None, is_386=False):
    match = service0_code(data, client_free, bus_interface, is_386)
    word, = struct.unpack("<I", match[1])
    if client_free:
        mask = int.from_bytes(match[match.lastindex], "little", signed=True)
        if mask != ~0x10:
            raise ValueError("PlatGetVersion must clear exactly the INTREE_I2C bit")
        word &= mask
    return word


def check_service0_word(data, expected, bus_interface, is_386=False):
    actual = read_service0_word(data, True, bus_interface, is_386)
    if actual != expected:
        raise ValueError(f"PlatGetVersion returns {actual:08X}h, expected {expected:08X}h")
    return actual


def check_step_a_policy(version, word):
    input_bit, intree_bit = 0x01, 0x10
    if version < REDUCED:
        if not word & input_bit:
            raise ValueError("below 0.2.0.0 INPUT must be set")
    elif version < CLIENT_FREE:
        if word & input_bit or not word & intree_bit:
            raise ValueError("from 0.2.0.0 to below 0.3.0.0 INPUT must be clear and INTREE_I2C set")
    elif word & (input_bit | intree_bit):
        raise ValueError("from 0.3.0.0 INPUT and INTREE_I2C must both be clear")


def check_file_version(data, expected):
    actual, _ = read_version(data)
    if actual != expected:
        fields = (actual[0] >> 16, actual[0] & 0xffff, actual[1] >> 16, actual[1] & 0xffff)
        raise ValueError("expected RT_VERSION 0.%d.%d.0, got %s" %
                         (expected[0], expected[1] >> 16, ".".join(map(str, fields))))


def check_step_a(images, ids, self_test, client_free=False, link_map=None):
    if client_free and link_map is None:
        raise ValueError("client-free image check requires its link map")
    bus_interface = map_bus_interface(link_map) if client_free else None
    if self_test:
        for version, word in (*STEP_A_IMAGES.values(), (CLIENT_FREE, 0x80000002),
                              ((2, 1), 0x80000012)):
            check_step_a_policy(version, word)
        for version, word in (((1, 0), 0x80000012), (REDUCED, 0x80000002),
                              (REDUCED, 0x80000013), (CLIENT_FREE, 0x80000012),
                              (CLIENT_FREE, 0x80000003)):
            rejected(check_step_a_policy, version, word)
        print("Step A version self-tests: five invalid version/capability pairs rejected")

    errors = []
    for name, (ms, ls) in (
            ("PLAT_FIRST_REDUCED_FILE_VERSION", REDUCED),
            ("PLAT_FIRST_CLIENT_FREE_FILE_VERSION", CLIENT_FREE)):
        try:
            packed = int(literal(ids, C_DEFINE % name, name)[1], 16)
            if packed != (ms << 32) | ls:
                errors.append(f"{name} must encode 0.{ms}.0.0")
        except ValueError as error:
            errors.append(str(error))
    enabled = publication_switch()
    revision = enabled + identity_switch()
    for image in images:
        is_386 = image.name.upper() == "PLAT.386"
        if is_386 and not client_free:
            raise ValueError("PLAT.386 requires --client-free")
        expected, word = (((3, 0x10000), 0x80000022) if client_free else
                          STEP_A_IMAGES[image.name.upper()])
        if not enabled:
            expected = (expected[0], 0)
            word &= ~0x20
        if identity_switch():
            expected = expected[0], 0x20000
            word |= 0x40
        data = image.read_bytes()
        actual, signature = read_version(data)
        if self_test:
            corrupt = bytearray(data)
            corrupt[signature] ^= 1
            rejected(read_version, corrupt)
            rejected(read_version, data[:signature])
            for old, new in ((b"Consortium\0", b"ConsortiumX"), (b"Retro", b"Metro"), (b"CompanyName", b"CompanyNone")):
                if data.count(old) != 1:
                    raise ValueError("version text to alter is not there once")
                rejected(check_version_texts, data.replace(old, new), image.name.upper())
        try:
            check_file_version(data, expected)
            check_version_texts(data, image.name.upper())
            if client_free:
                word = check_service0_word(data, word, bus_interface, is_386)
                if self_test:
                    linked = VxdImage(data)
                    device_id, count, ((target, first), (wrapper, second)) = linked.services()
                    for size in (0, 1, 3):
                        bad_count = bytearray(data)
                        struct.pack_into("<I", bad_count, count, size)
                        rejected(check_service0_word, bad_count, word, bus_interface, is_386)
                    zero_id = bytearray(data)
                    struct.pack_into("<H", zero_id, device_id, 0)
                    rejected(check_service0_word, zero_id, word, bus_interface, is_386)
                    bad_bus_target = bytearray(data)
                    bad_bus_target[second] = (1).to_bytes(second.stop - second.start, "little")
                    rejected(check_service0_word, bad_bus_target, word, bus_interface, is_386)
                    swapped = bytearray(data)
                    if first.stop - first.start != second.stop - second.start:
                        raise ValueError("self-test requires equal-width service fixups")
                    swapped[first], swapped[second] = data[second], data[first]
                    rejected(check_service0_word, swapped, word, bus_interface, is_386)
                    _, _, wrapper_pos, _ = linked.locate(*wrapper, 15)
                    wrong_callee = bytearray(data)
                    struct.pack_into("<i", wrong_callee, wrapper_pos + 4, target[1] - wrapper[1] - 8)
                    rejected(check_service0_word, wrong_callee, word, bus_interface, is_386)
                    code = service0_code(data, True, bus_interface, is_386)
                    start, end = code.span(code.lastindex)
                    wrong_mask = bytearray(data)
                    wrong_mask[start:end] = b"\xff" * (end - start)
                    rejected(check_service0_word, wrong_mask, word, bus_interface, is_386)
                    missing_mask = bytearray(data)
                    missing_mask[code.end(1):code.end()] = (
                        b"\xf8\xc3" + b"\x90" * (end - code.end(1))
                    )
                    rejected(check_service0_word, missing_mask, word, bus_interface, is_386)
                    wrong_version = bytearray(data)
                    struct.pack_into("<I", wrong_version, code.start() + 1,
                                     WIN_VERSION if is_386 else WIN_386_VERSION)
                    rejected(check_service0_word, wrong_version, word, bus_interface, is_386)
                    input_word = bytearray(data)
                    input_word[code.start(1)] |= 1
                    rejected(check_service0_word, input_word, word, bus_interface, is_386)
                    if is_386:
                        wrong_order = bytearray(data)
                        struct.pack_into("<I", wrong_order, device_id + 14, 0x15000000)
                        rejected(check_service0_word, wrong_order, word, bus_interface, is_386)
                        for major in (1, 2):
                            old_file = bytearray(data)
                            struct.pack_into("<I", old_file, signature + 8, major)
                            rejected(check_file_version, old_file, expected)
                    print(f"{image.name} service self-tests: bad counts, zero device ID, bad service 1 "
                          "target, swapped targets, wrong callee, version, INPUT bit and masks rejected")
                print(f"{image.name} service 0 capability word: {word:08X}h")
            check_step_a_policy(actual, word)
        except ValueError as error:
            errors.append(f"{image.name}: {error}")
        else:
            print(f"{image.name} RT_VERSION 0.{expected[0]}.{revision}.0")
    if errors:
        raise ValueError("\n".join(errors))


def rejected(check, *args):
    try:
        check(*args)
    except ValueError:
        return
    raise ValueError("self-test accepted an invalid VxD resource or capability word")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs="+", type=Path)
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--step-a", action="store_true")
    parser.add_argument("--client-free", action="store_true")
    parser.add_argument("--map", type=Path, dest="link_map")
    args = parser.parse_args()
    try:
        ids = (HOST / "inc" / "platid.h").read_text(encoding="ascii")
        check_step_a(args.images, ids, args.self_test, args.client_free, args.link_map)
    except (OSError, ValueError, struct.error) as exc:
        parser.exit(1, "VxD version: %s\n" % exc)


if __name__ == "__main__":
    main()
