#!/usr/bin/env python3
"""Pack a linked RISC-V ELF (--emit-relocs, x4app.ld) into an X4 OS .x4app binary."""

import struct
import sys

X4_EXTAPP_MAGIC = 0x50504158  # "XAPP"
X4_EXTAPP_ABI_VER = 1

IRAM_BASE = 0x40380000
DRAM_BASE = 0x3FC80000

SHT_SYMTAB = 2
SHT_RELA = 4
SHT_NOBITS = 8
SHF_ALLOC = 0x2

R_RISCV_NONE = 0
R_RISCV_32 = 1

# Allowed PC-relative / control-flow / metadata relocations inside .text
ALLOWED_TEXT_RELOCS = {
    0,   # R_RISCV_NONE
    16,  # R_RISCV_BRANCH
    17,  # R_RISCV_JAL
    18,  # R_RISCV_CALL
    19,  # R_RISCV_CALL_PLT
    23,  # R_RISCV_PCREL_HI20 (auipc)
    24,  # R_RISCV_PCREL_LO12_I
    25,  # R_RISCV_PCREL_LO12_S
    33,  # R_RISCV_ADD8
    34,  # R_RISCV_ADD16
    35,  # R_RISCV_ADD32
    37,  # R_RISCV_SUB8
    38,  # R_RISCV_SUB16
    39,  # R_RISCV_SUB32
    43,  # R_RISCV_ALIGN
    44,  # R_RISCV_RVC_BRANCH
    45,  # R_RISCV_RVC_JUMP
    51,  # R_RISCV_RELAX
    53,  # R_RISCV_SET6
    54,  # R_RISCV_SET8
    55,  # R_RISCV_SET16
    56,  # R_RISCV_SET32
    57,  # R_RISCV_32_PCREL
}


def read_cstr(blob: bytes, off: int) -> str:
    end = blob.find(b"\x00", off)
    if end < 0:
        end = len(blob)
    return blob[off:end].decode("utf-8", errors="replace")


def pack_elf(elf_path: str, out_path: str) -> None:
    with open(elf_path, "rb") as f:
        elf = f.read()

    if elf[:4] != b"\x7fELF" or elf[4] != 1 or elf[5] != 1:
        raise RuntimeError("Expected 32-bit little-endian RISC-V ELF")

    (
        e_type,
        e_machine,
        _e_version,
        e_entry,
        _e_phoff,
        e_shoff,
        _e_flags,
        _e_ehsize,
        _e_phentsize,
        _e_phnum,
        e_shentsize,
        e_shnum,
        e_shstrndx,
    ) = struct.unpack_from("<HHIIIIIHHHHHH", elf, 16)

    if e_machine != 243:  # EM_RISCV
        raise RuntimeError(f"Unexpected ELF machine {e_machine} (expected EM_RISCV=243)")

    sections = []
    for i in range(e_shnum):
        sh = struct.unpack_from("<IIIIIIIIII", elf, e_shoff + i * e_shentsize)
        sections.append(
            {
                "idx": i,
                "name_off": sh[0],
                "type": sh[1],
                "flags": sh[2],
                "addr": sh[3],
                "offset": sh[4],
                "size": sh[5],
                "link": sh[6],
                "info": sh[7],
                "addralign": sh[8],
                "entsize": sh[9],
            }
        )

    shstr = elf[
        sections[e_shstrndx]["offset"] : sections[e_shstrndx]["offset"]
        + sections[e_shstrndx]["size"]
    ]
    for s in sections:
        s["name"] = read_cstr(shstr, s["name_off"])

    sec_by_name = {s["name"]: s for s in sections}
    if ".text" not in sec_by_name:
        raise RuntimeError("Missing .text section")

    text_sec = sec_by_name[".text"]
    if text_sec["addr"] != IRAM_BASE:
        raise RuntimeError(f".text VMA 0x{text_sec['addr']:08x} != 0x{IRAM_BASE:08x}")

    text_bytes = elf[text_sec["offset"] : text_sec["offset"] + text_sec["size"]]
    text_size = len(text_bytes)
    if text_size % 16 != 0:
        pad = 16 - (text_size % 16)
        text_bytes += b"\x00" * pad
        text_size += pad

    # Build contiguous image: [0 .. text_size) = .text, [text_size .. code_size) = DRAM sections
    code_end_off = text_size
    bss_end_off = text_size
    dram_blobs = []

    for s in sections:
        if not (s["flags"] & SHF_ALLOC) or s["name"] == ".text" or s["size"] == 0:
            continue
        vma = s["addr"]
        if vma < DRAM_BASE + text_size or vma >= DRAM_BASE + 0x60000:
            raise RuntimeError(
                f"Section {s['name']} VMA 0x{vma:08x} outside expected DRAM window"
            )
        img_off = vma - DRAM_BASE
        if s["type"] == SHT_NOBITS:
            bss_end_off = max(bss_end_off, img_off + s["size"])
        else:
            data = elf[s["offset"] : s["offset"] + s["size"]]
            dram_blobs.append((img_off, data, s["name"]))
            code_end_off = max(code_end_off, img_off + len(data))

    if code_end_off % 16 != 0:
        code_end_off += 16 - (code_end_off % 16)
    bss_end_off = max(bss_end_off, code_end_off)
    if bss_end_off % 16 != 0:
        bss_end_off += 16 - (bss_end_off % 16)

    image = bytearray(code_end_off)
    image[0:text_size] = text_bytes
    for img_off, data, _sname in dram_blobs:
        image[img_off : img_off + len(data)] = data

    code_size = len(image)
    bss_size = bss_end_off - code_size

    if not (IRAM_BASE <= e_entry < IRAM_BASE + text_size):
        raise RuntimeError(
            f"Entry 0x{e_entry:08x} outside .text [0x{IRAM_BASE:08x}..0x{IRAM_BASE + text_size:08x})"
        )
    entry_offset = e_entry - IRAM_BASE

    # Verify symbols (no unresolved undefined symbols) & extract R_RISCV_32 relocations
    for s in sections:
        if s["type"] == SHT_SYMTAB:
            str_sec = sections[s["link"]]
            strtab = elf[str_sec["offset"] : str_sec["offset"] + str_sec["size"]]
            ent_sz = s["entsize"] or 16
            for k in range(1, s["size"] // ent_sz):
                st_name, st_val, _st_sz, st_info, _st_other, st_shndx = (
                    struct.unpack_from("<IIIBBH", elf, s["offset"] + k * ent_sz)
                )
                if st_shndx == 0:  # SHN_UNDEF
                    sym_name = read_cstr(strtab, st_name)
                    if sym_name:
                        raise RuntimeError(
                            f"Unresolved external symbol '{sym_name}' (use sdk->... API table)"
                        )

    reloc_offsets = []
    for s in sections:
        if s["type"] != SHT_RELA:
            continue
        target_sec = sections[s["info"]]
        if not (target_sec["flags"] & SHF_ALLOC):
            continue
        ent_sz = s["entsize"] or 12
        for k in range(s["size"] // ent_sz):
            r_offset, r_info, _r_addend = struct.unpack_from(
                "<IIi", elf, s["offset"] + k * ent_sz
            )
            r_type = r_info & 0xFF
            if target_sec["name"] == ".text":
                if r_type not in ALLOWED_TEXT_RELOCS:
                    raise RuntimeError(
                        f"Forbidden non-PC-relative relocation type {r_type} in .text "
                        f"@ 0x{r_offset:08x} (compile with -mcmodel=medany -msmall-data-limit=0 -mno-relax)"
                    )
                continue
            if r_type == R_RISCV_32:
                if target_sec["name"] == ".text" or r_offset < DRAM_BASE + text_size:
                    raise RuntimeError(
                        f"32-bit absolute relocation inside .text @ 0x{r_offset:08x} "
                        "(ESP32-C3 IRAM is not byte-writable; keep pointer tables in DRAM)"
                    )
                img_off = r_offset - DRAM_BASE
                if img_off + 4 > code_size:
                    raise RuntimeError(f"Relocation offset 0x{img_off:x} out of bounds")
                # Validate target pointer lies within IRAM .text or DRAM .rodata/.data/.bss
                (ptr_val,) = struct.unpack_from("<I", image, img_off)
                in_iram = IRAM_BASE <= ptr_val < (IRAM_BASE + text_size)
                in_dram = DRAM_BASE <= ptr_val < (DRAM_BASE + code_size + bss_size)
                if not (in_iram or in_dram):
                    raise RuntimeError(
                        f"Relocated pointer 0x{ptr_val:08x} @ +0x{img_off:x} outside app segments"
                    )
                reloc_offsets.append(img_off)

    reloc_offsets = sorted(set(reloc_offsets))

    # Extract optional .x4app.meta
    icon_id = 0
    app_name = b"MicroSD App"
    app_sub = b"External .x4app applet"
    if ".x4app.meta" in sec_by_name and sec_by_name[".x4app.meta"]["size"] >= 100:
        ms = sec_by_name[".x4app.meta"]
        mdata = elf[ms["offset"] : ms["offset"] + 100]
        icon_id, _pad, raw_name, raw_sub = struct.unpack("<HH32s64s", mdata)
        app_name = raw_name.split(b"\x00", 1)[0] or app_name
        app_sub = raw_sub.split(b"\x00", 1)[0] or app_sub

    hdr = struct.pack(
        "<IHH6I32s64s",
        X4_EXTAPP_MAGIC,
        X4_EXTAPP_ABI_VER,
        icon_id,
        code_size,
        bss_size,
        entry_offset,
        len(reloc_offsets),
        0,
        0,
        app_name[:31],
        app_sub[:63],
    )
    assert len(hdr) == 128

    reloc_blob = (
        struct.pack(f"<{len(reloc_offsets)}I", *reloc_offsets)
        if reloc_offsets
        else b""
    )

    with open(out_path, "wb") as out:
        out.write(hdr)
        out.write(image)
        out.write(reloc_blob)

    print(
        f"[pack_x4app] Packed {out_path}: title='{app_name.decode()}' "
        f"code={code_size}B (text={text_size}B) bss={bss_size}B "
        f"entry=+0x{entry_offset:x} relocs={len(reloc_offsets)} "
        f"total_file={len(hdr) + len(image) + len(reloc_blob)}B"
    )


if __name__ == "__main__":
    if len(sys.argv) != 3:
        print(f"Usage: {sys.argv[0]} <input.elf> <output.x4app>", file=sys.stderr)
        sys.exit(1)
    pack_elf(sys.argv[1], sys.argv[2])
