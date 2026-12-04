#!/usr/bin/env python3
"""The entries of every lift's dispatch table against the ud2 entry traps (src/common/jpt_guest_dep.c, src/host/dep_arm.c):
every entry lies in .text, and each entry the two-byte trap cannot reach, because another entry is a byte after it, is
shown by the original image to be reachable only from lifted code: no pointer to it exists anywhere in the image and every
branch to it, if any, starts in lifted .text (es117 0x610073 has none: nothing in the image reaches it), so no native caller (Windows, the CRT, SelfMod) can land on it. Headless; reads
generated C and the guest images: py -3 -m unittest discover -s tests -p "test_guest_dep_entries.py" -v
"""
import re
import struct
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LIFTS = {
    "lift116": (ROOT / "src" / "recomp" / "gen", "en-116"),
    "lift_es117": (ROOT / "src" / "recomp" / "gen_es117", "es-117"),
    "lift_ptbr117": (ROOT / "src" / "recomp" / "gen_ptbr117", "ptbr-117"),
}
ENTRY = re.compile(r"\{ 0x([0-9A-F]{8})u, (\w+) \}")
META = re.compile(r'"\w+", "[^"]+", "[0-9a-f]{64}",\s*\d+u, \d+u, 0x[0-9A-F]{8}u, 0x[0-9A-F]{8}u,\s*'
                  r"0x([0-9A-F]{8})u, 0x([0-9A-F]{8})u, 0x([0-9A-F]{8})u, 0x([0-9A-F]{8})u")
TRAP_BYTES = 2
RET = 0xC3
# The entries each lift leaves untrapped, by the rule of the host: of two entries a byte apart the earlier keeps its trap
# unless it is a lone ret.
UNTRAPPED = {
    "lift116": {0x482C90, 0x626DF3},
    "lift_es117": {0x487DD0, 0x60D513, 0x610073},
    "lift_ptbr117": {0x4CD395, 0x60FA23},
}


def load_dispatch(lift):
    text = (LIFTS[lift][0] / "recomp_dispatch.c").read_text(encoding="utf-8", errors="replace")
    ranges = tuple(int(g, 16) for g in META.search(text).groups())
    return [int(a, 16) for a, _ in ENTRY.findall(text)], ranges


def load_image(version):
    path = ROOT / "game" / "versions" / version / "guest.img"
    if not path.is_file():
        return None
    data = path.read_bytes()
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    count = struct.unpack_from("<H", data, pe + 6)[0]
    optional = pe + 24
    base = struct.unpack_from("<I", data, optional + 28)[0]
    table = optional + struct.unpack_from("<H", data, pe + 20)[0]
    sections = [struct.unpack_from("<IIII", data, table + i * 40 + 8) for i in range(count)]
    image = bytearray(max(va + max(vs, rs) for vs, va, rs, _ in sections))
    for _, va, raw_size, raw in sections:
        image[va:va + raw_size] = data[raw:raw + raw_size]
    return base, bytes(image)


def plan(entries, lo, hi, gives_way):
    """src/common/jpt_guest_dep.c: later entries first, an entry a byte before the kept one replaces it unless it gives way."""
    kept, limit = [], hi
    for va in reversed(entries):
        if va < lo or va >= limit:
            continue
        if limit - va < TRAP_BYTES:
            if kept and not gives_way(va):
                kept[-1] = va
                limit = va
            continue
        kept.append(va)
        limit = va
    return sorted(kept)


def inside_utf16_text(image, at):
    """The four bytes at `at` are two characters of a UTF-16LE string: each of them and the two before and after has a zero high byte."""
    if image[at + 1] or image[at + 3] or not image[at] or not image[at + 2]:
        return False
    for d in (-4, -2, 4, 6):
        if not 0 <= at + d <= len(image) - 2 or image[at + d + 1] or not (image[at + d] >= 0x20 or image[at + d] in (9, 10, 13)):
            return False
    return True


def pointers_to(image_base, image, target):
    """Every dword of the image equal to target that is not part of a UTF-16 string."""
    needle = struct.pack("<I", target)
    found, at = [], image.find(needle)
    while at >= 0:
        if not inside_utf16_text(image, at):
            found.append(image_base + at)
        at = image.find(needle, at + 1)
    return found


def branch_sources(image_base, image, lo, hi, target):
    """Starts of the relative branches in [lo, hi) that land on target."""
    found = []
    for va in range(lo, hi - 5):
        o = va - image_base
        op = image[o]
        if op in (0xE8, 0xE9):
            landing = (va + 5 + struct.unpack_from("<i", image, o + 1)[0]) & 0xFFFFFFFF
        elif op == 0xEB or 0x70 <= op <= 0x7F:
            landing = va + 2 + struct.unpack_from("<b", image, o + 1)[0]
        elif op == 0x0F and 0x80 <= image[o + 1] <= 0x8F:
            landing = (va + 6 + struct.unpack_from("<i", image, o + 2)[0]) & 0xFFFFFFFF
        else:
            continue
        if landing == target:
            found.append(va)
    return found


class GuestDepEntries(unittest.TestCase):
    def test_every_entry_lies_in_the_text_in_order(self):
        for lift in LIFTS:
            entries, (text_start, text_end, _, _) = load_dispatch(lift)
            self.assertEqual(entries, sorted(set(entries)), f"{lift}: dispatch not sorted and unique")
            self.assertTrue(all(text_start <= a < text_end - 1 for a in entries),
                            f"{lift}: an entry outside .text would keep its original bytes")

    def test_no_entry_is_three_deep(self):
        for lift in LIFTS:
            entries, _ = load_dispatch(lift)
            for i in range(len(entries) - 2):
                self.assertGreaterEqual(entries[i + 2] - entries[i], 3, f"{lift}: 0x{entries[i]:08X}")

    def test_the_untrapped_entries_are_the_pinned_ones(self):
        for lift, (_, version) in LIFTS.items():
            loaded = load_image(version)
            if loaded is None:
                self.skipTest(f"{version}: no guest image")
            base, image = loaded
            entries, (text_start, text_end, _, _) = load_dispatch(lift)
            planned = plan(entries, text_start, text_end, lambda va: image[va - base] == RET)
            self.assertEqual({e for e in entries if e not in set(planned)}, UNTRAPPED[lift], lift)
            for a, b in zip(planned, planned[1:]):
                self.assertGreaterEqual(b - a, TRAP_BYTES, f"{lift}: overlapping traps at 0x{a:08X}")

    def test_an_untrapped_entry_is_reached_only_from_lifted_code(self):
        for lift, (_, version) in LIFTS.items():
            loaded = load_image(version)
            if loaded is None:
                self.skipTest(f"{version}: no guest image")
            base, image = loaded
            _, (text_start, text_end, selfmod_start, selfmod_end) = load_dispatch(lift)
            for target in sorted(UNTRAPPED[lift]):
                self.assertEqual(pointers_to(base, image, target), [],
                                 f"{lift}: 0x{target:08X} is stored in the image, so Windows or a table could call it")
                sources = branch_sources(base, image, text_start, selfmod_end, target)
                for source in sources:
                    self.assertTrue(text_start <= source < text_end,
                                    f"{lift}: 0x{target:08X} is branched to from 0x{source:08X}, outside lifted .text")


if __name__ == "__main__":
    unittest.main()
