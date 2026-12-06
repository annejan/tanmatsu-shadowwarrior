#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compiler launcher that moves a source file's initialised data to PSRAM.

The game has about 180 KB of tables with start values (the states of every
actor, the list of sounds, the menus). ESP-IDF puts such data in internal
RAM, because the bootloader fills it in before PSRAM works. Internal RAM is
what the 8 bit picture of the renderer needs.

CMakeLists.txt runs this script in front of the compiler:

    data_image_cc.py <compiler> <the compiler's arguments>

A command with -DSW_DATA_IMAGE=1 is compiled in three steps. Every other
command runs as it is.

 1. The compiler makes assembly text, not an object file.
 2. This script changes the text:
     - the .data sections become one section .ext_ram.bss.sw_data. ESP-IDF's
       linker script puts every section with a name like that in PSRAM, as
       memory without contents;
     - a copy of the same data, without its labels, goes to a read-only
       section in flash: the image. A pointer in the image still points to
       the real table in PSRAM;
     - a start-up function (a "constructor") gives the place of the data,
       the place of the image and the size to sw_data_image_add()
       (port/sw_tanmatsu.c), which copies the image before the game starts.
 3. The assembler makes the object file. The script then reads that file
    and checks that data and image have the same bytes and the same list of
    places for the linker to fill in. So what the linker makes of the image
    is what it would have made of the data.

Small data (.sdata) and data without start values (.bss, COMMON) are not
changed: the first is a few bytes, the second goes to PSRAM through
linker.lf.
"""

import os
import re
import struct
import subprocess
import sys

MARK = "-DSW_DATA_IMAGE=1"

DATA_SECTION = ".ext_ram.bss.sw_data"
IMAGE_SECTION = ".rodata.sw_data_image"

# Directives that make bytes, or space between them. These are copied.
COPY = {
    ".word", ".half", ".byte", ".zero", ".align", ".p2align", ".balign",
    ".base64", ".string", ".ascii", ".asciz", ".dword", ".quad", ".long",
    ".short", ".2byte", ".4byte", ".8byte", ".float", ".double", ".space",
    ".skip", ".fill",
}
# Directives that say something about a symbol or the file. Not copied.
SKIP = {
    ".type", ".size", ".globl", ".global", ".local", ".weak", ".comm",
    ".hidden", ".internal", ".protected", ".ident", ".file",
}
# Directives that change the section in a way this script does not follow.
REFUSE = {".pushsection", ".popsection", ".previous", ".subsection", ".struct", ".set", ".equ"}

LABEL = re.compile(r"^[A-Za-z_.$][\w.$]*:$")


def fail(message):
    sys.exit("data_image_cc.py: " + message)


def is_data_section(name):
    return name == ".data" or name.startswith(".data.")


def transform(text, source):
    """Return the changed assembly text, or None when there is no data."""
    out = []
    image = []
    in_data = False
    seen_data = False
    for number, line in enumerate(text.split("\n"), 1):
        words = line.split()
        first = words[0] if words else ""
        section = None
        if first == ".section":
            section = words[1].split(",")[0]
        elif first in (".text", ".data", ".bss") and len(words) == 1:
            section = first
        if section is not None:
            in_data = is_data_section(section)
            if in_data:
                out.append('\t.section\t%s,"aw",@progbits' % DATA_SECTION)
                if not seen_data:
                    out.append(".Lsw_data_start:")
                    seen_data = True
            else:
                out.append(line)
            continue
        out.append(line)
        if not in_data or not first or first.startswith("#"):
            continue
        if first in COPY:
            image.append(line)
        elif first in SKIP or LABEL.match(line.strip()):
            pass
        elif first in REFUSE:
            fail("%s: line %d: '%s' in a data section" % (source, number, first))
        else:
            fail("%s: line %d: do not know '%s' in a data section" % (source, number, line.strip()))
    if not seen_data:
        return None
    out += [
        '\t.section\t%s,"a",@progbits' % IMAGE_SECTION,
        ".Lsw_data_image:",
    ]
    out += image
    out += [
        ".Lsw_data_image_end:",
        # Where the data is, where its image is, and the size.
        '\t.section\t.rodata.sw_data_desc,"a",@progbits',
        "\t.align\t2",
        ".Lsw_data_desc:",
        "\t.word\t.Lsw_data_start",
        "\t.word\t.Lsw_data_image",
        "\t.word\t.Lsw_data_image_end-.Lsw_data_image",
        # The constructor. The linker script keeps .init_array, and so
        # everything above: nothing else names it.
        '\t.section\t.text.sw_data_ctor,"ax",@progbits',
        "\t.align\t1",
        "\t.type\tsw_data_ctor, @function",
        "sw_data_ctor:",
        "\tlui\ta0,%hi(.Lsw_data_desc)",
        "\taddi\ta0,a0,%lo(.Lsw_data_desc)",
        "\ttail\tsw_data_image_add",
        "\t.size\tsw_data_ctor, .-sw_data_ctor",
        '\t.section\t.init_array,"aw",@init_array',
        "\t.align\t2",
        "\t.word\tsw_data_ctor",
        '\t.section\t.note.GNU-stack,"",@progbits',
        "",
    ]
    return "\n".join(out)


def check_object(path):
    """Stop when data and image in the object file are not the same."""
    with open(path, "rb") as f:
        elf = f.read()
    if elf[:6] != b"\x7fELF\x01\x01":
        fail("%s: not a 32 bit little endian ELF file" % path)
    shoff, = struct.unpack_from("<I", elf, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", elf, 0x2E)
    sections = []
    for i in range(shnum):
        # name, type, flags, addr, offset, size, link, info, addralign, entsize
        sections.append(struct.unpack_from("<10I", elf, shoff + i * shentsize))
    strings = sections[shstrndx]

    def name_at(table, offset):
        start = table[4] + offset
        return elf[start:elf.index(b"\0", start)].decode()

    names = [name_at(strings, s[0]) for s in sections]

    def body(index):
        s = sections[index]
        return elf[s[4]:s[4] + s[5]]

    def relocations(index):
        found = []
        for i, s in enumerate(sections):
            if s[1] != 4 or s[7] != index:  # SHT_RELA for this section
                continue
            symtab = sections[s[6]]
            symstr = sections[symtab[6]]
            for at in range(s[4], s[4] + s[5], 12):
                offset, info, addend = struct.unpack_from("<IIi", elf, at)
                st_name, st_value, _, st_info, _, st_shndx = struct.unpack_from(
                    "<IIIBBH", elf, symtab[4] + (info >> 8) * 16)
                if st_info & 15 == 3:  # a section, which has no name of its own
                    symbol = names[st_shndx]
                else:
                    symbol = name_at(symstr, st_name)
                found.append((offset, info & 255, symbol, st_value, st_shndx, addend))
        return sorted(found)

    if DATA_SECTION not in names or IMAGE_SECTION not in names:
        fail("%s: the data or its image is missing" % path)
    data = names.index(DATA_SECTION)
    image = names.index(IMAGE_SECTION)
    if sections[data][8] != sections[image][8]:
        fail("%s: data and image are not aligned the same" % path)
    if body(data) != body(image):
        fail("%s: data and image differ" % path)
    data_relocations = relocations(data)
    if data_relocations != relocations(image):
        fail("%s: data and image have other relocations" % path)
    for relocation in data_relocations:
        # R_RISCV_32 only: an address. Anything else could depend on where
        # the section is, and the image is somewhere else.
        if relocation[1] != 1:
            fail("%s: relocation of type %d in the data" % (path, relocation[1]))


def main():
    compiler = sys.argv[1:]
    if MARK not in compiler or "-c" not in compiler or "-o" not in compiler:
        os.execvp(compiler[0], compiler)
    obj = compiler[compiler.index("-o") + 1]
    source = compiler[compiler.index("-c") + 1]
    asm = obj + ".s"

    step1 = list(compiler)
    step1[step1.index("-c")] = "-S"
    step1[step1.index("-o") + 1] = asm
    result = subprocess.call(step1)
    if result != 0:
        sys.exit(result)
    with open(asm) as f:
        text = f.read()
    changed = transform(text, source)
    if changed is not None:
        with open(asm, "w") as f:
            f.write(changed)

    # The assembler needs the options for the processor, which ESP-IDF
    # gives in a file (@file), and nothing of the rest.
    step2 = [compiler[0]]
    step2 += [a for a in compiler[1:] if a.startswith("@") or a.startswith("-march=") or a.startswith("-mabi=")]
    step2 += ["-c", asm, "-o", obj]
    result = subprocess.call(step2)
    if result != 0:
        sys.exit(result)
    if changed is not None:
        check_object(obj)
    os.remove(asm)


if __name__ == "__main__":
    main()
