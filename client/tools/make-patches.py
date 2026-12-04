#!/usr/bin/env python3
"""Builds the patch list from an archive of .pnach files.

    make-patches.py patches.zip

Writes src/patch_data.c, the list compiled into the client.

Every group of a .pnach file whose name matches a kind below becomes a
record, its lines turned into the entries of protocol/ra_watch.h
(struct ra_patch). A group with a line the console cannot run, or
with a write below 0x100000, is left out whole.

File layout, little endian:
    "XPL1", records, entries
    records * (crc u32, serial char[12], first u32, count u32, kind u32),
              by crc
    entries * (w u32, value u32)
"""
import pathlib
import re
import struct
import sys
import zipfile

# The kinds, in the order of src/patches.c: a group belongs to the
# first kind whose pattern matches its whole name.
KINDS = [
    r"widescreen 16:9",
    r"no[- ]interlac(ing|e)",
    r"(480p mode|mode 480p|progressive scan)",
    r"(60 fps|50/60 fps)",
    r"50 fps",
    r"ntsc mode",
    r"remove black ?bars",
    r"(remove|disable|no) .*(blur|bloom|ghosting).*",
]


def kind_of(name):
    for k, pattern in enumerate(KINDS):
        if re.fullmatch(pattern, name.lower()):
            return k
    return None


W8, W16, W32, COND = 0, 1, 2, 3
ONCE, EXT = 0x08000000, 0x04000000
LOW, HIGH = 0x00100000, 0x02000000
MAX_ENTRIES = 1024


def pack(op, flags, addr):
    return (op << 28) | flags | (addr & 0x01FFFFFF)


def ram(addr, size):
    """Address inside the game's memory, mirrors folded; None outside."""
    addr &= 0x0FFFFFFF
    if addr >= 0x02000000:
        return None
    if addr < LOW or addr + size > HIGH:
        return None
    return addr


def convert(lines):
    """Lines of one group -> entries, or None when a line is unsupported."""
    out = []
    for place, cpu, addr_s, kind, data_s in lines:
        if cpu.upper() != "EE" or place not in ("0", "1", "2", "3"):
            return None
        flags = ONCE if place in ("0", "3") else 0
        try:
            addr = int(addr_s, 16)
            data = int(data_s.split()[0], 16)
        except ValueError:
            return None
        kind = kind.lower()

        if kind in ("byte", "short", "word"):
            op = {"byte": W8, "short": W16, "word": W32}[kind]
            a = ram(addr, 1 << op)
            if a is None:
                return None
            out.append((pack(op, flags, a), data & (0xFFFFFFFF >> (32 - (8 << op)))))
            continue

        if kind != "extended":
            return None

        code = addr >> 28
        if code in (0, 1, 2):
            a = ram(addr, 1 << code)
            if a is None:
                return None
            out.append((pack(code, flags | EXT, a), data & (0xFFFFFFFF >> (32 - (8 << code)))))
            continue

        if code in (0xD, 0xE):
            if code == 0xE:
                # Ezyyvvvv taaaaaaa -> Daaaaaaa yytzvvvv
                caddr = data & 0x0FFFFFFF
                cdata = ((addr & 0xFFFF) | ((addr & 0x00FF0000) << 8) |
                         ((addr & 0x0F000000) >> 8) | ((data & 0xF0000000) >> 8))
            else:
                caddr = addr & 0x0FFFFFFF
                cdata = data
            width8 = (cdata >> 16) & 15
            cmp_kind = (cdata >> 20) & 15
            if width8 > 1 or cmp_kind > 5:
                return None
            a = ram(caddr, 1 if width8 else 2)
            if a is None:
                return None
            out.append((pack(COND, EXT, a), cdata & 0xFFF1FFFF))
            continue

        return None

    if not out or len(out) > MAX_ENTRIES:
        return None
    return out


def groups(text):
    name, lines = None, []
    for raw in text.splitlines():
        line = raw.split("//")[0].strip()
        if not line:
            continue
        m = re.match(r"\[(.+)\]$", line)
        if m:
            if name is not None:
                yield name, lines
            name, lines = m.group(1).strip(), []
            continue
        if name is not None and line.lower().startswith("patch="):
            parts = [x.strip() for x in line.split("=", 1)[1].split(",")]
            lines.append(tuple(parts) if len(parts) == 5 else ("?",) * 5)
    if name is not None:
        yield name, lines


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)

    recs, entries = [], []
    kept, dropped = [0] * len(KINDS), [0] * len(KINDS)
    z = zipfile.ZipFile(sys.argv[1])
    for name in sorted(z.namelist()):
        m = re.match(r"(?:([A-Za-z]{4}-\d{5})_)?([0-9A-Fa-f]{8})\.pnach$", name)
        if not m:
            continue
        serial, crc = (m.group(1) or "").upper(), int(m.group(2), 16)
        text = z.read(name).decode("utf-8", "replace")
        for gname, lines in groups(text):
            kind = kind_of(gname)
            if kind is None:
                continue
            conv = convert(lines)
            if conv is None:
                dropped[kind] += 1
                continue
            kept[kind] += 1
            recs.append((crc, serial, kind, len(entries), len(conv)))
            entries.extend(conv)

    recs.sort()
    blob = [b"XPL1" + struct.pack("<II", len(recs), len(entries))]
    for crc, serial, kind, first, count in recs:
        blob.append(struct.pack("<I12sIII", crc, serial.encode("ascii"), first, count, kind))
    for w, v in entries:
        blob.append(struct.pack("<II", w, v))
    blob = b"".join(blob)

    src = pathlib.Path(__file__).resolve().parent.parent / "src"
    out = ["/* Generated by tools/make-patches.py. Do not edit. */\n\n",
           '#include "patch_data.h"\n\n',
           "const unsigned char patch_data[] = {\n"]
    for i in range(0, len(blob), 16):
        out.append("    " + " ".join("0x%02x," % c for c in blob[i:i + 16]) + "\n")
    out.append("};\n\nconst unsigned int patch_data_size = sizeof(patch_data);\n")
    (src / "patch_data.c").write_text("".join(out), encoding="ascii", newline="\n")
    (src / "patch_data.h").write_text(
        "/* Generated by tools/make-patches.py. Do not edit. */\n"
        "#ifndef XERABORA_PATCH_DATA_H\n#define XERABORA_PATCH_DATA_H\n\n"
        "extern const unsigned char patch_data[];\n"
        "extern const unsigned int patch_data_size;\n\n#endif\n",
        encoding="ascii", newline="\n")

    print("%d records, %d entries" % (len(recs), len(entries)))
    for k, pattern in enumerate(KINDS):
        print("  kind %d %-45s kept %4d, left out %3d" % (k, pattern, kept[k], dropped[k]))


if __name__ == "__main__":
    main()
