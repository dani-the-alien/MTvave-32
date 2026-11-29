#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 the MTvave-32 authors
"""Wrap the BSP's update loader (loader.bin, a RAM image) as the package's ota.bin, the way the SPL loads it.

ota.bin = an outer head (32 bytes) + an inner head (32 bytes) + the image in 4 KiB blocks, each
[compressed length u32][plain length u32][LZ4 block]. A head is CRC16 (poly 0x1021, init 0) of the 30
bytes after it, then: u16 data CRC16, u32 a, u32 b, u8 attribute, u8 0, u16 0, 16-byte name. Outer:
a = 0x20 (where the body starts), b = the body's length, attribute 0x41, CRC of the body. Inner: a = the
image's length, b = its load address (0x01C0A800, loader/loader.ld), attribute 0, CRC of the image. The
name is the file name the SPL looks for, "usb_hid_ota.bin". These are the facts chip/ota.c checks before it
stages a package's loader (ota_stage, step 2); this script checks them again on what it wrote.

The LZ4 block coder is our own (format: github.com/lz4/lz4/blob/dev/doc/lz4_Block_format.md).

    mkloader.py loader.bin ota.bin
"""
import struct
import sys

LOAD = 0x01C0A800
NAME = b"usb_hid_ota.bin"
MARK = b"FELUCCA-LOADER-1"   # the BSP loader's marker (crt0_ldr.S), which chip/ota.c looks for
BLOCK = 4096
MAX_IMAGE = 0x14000          # loader/loader.ld LDR length
OTA_AREA_LEN = 0x5000        # chip/ota.c: the staged body must be below OTA_AREA_LEN - 0x200


def crc16(d, c=0):
    for b in d:
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) if c & 0x8000 else c << 1
        c &= 0xFFFF
    return c


def head(dcrc, a, b, attr):
    body = struct.pack("<HIIBBH16s", dcrc, a, b, attr, 0, 0, NAME)
    return struct.pack("<H", crc16(body)) + body


def _lenbytes(n):
    out = bytearray()
    while n >= 255:
        out.append(255)
        n -= 255
    out.append(n)
    return out


def lz4_compress(src):
    """greedy LZ4 block: a 4-byte hash table, matches of 4+ bytes within 65535, the format's end rules"""
    n = len(src)
    out = bytearray()
    table = {}
    anchor = i = 0
    limit = n - 12                    # the last match starts at least 12 bytes before the end
    while i < limit:
        key = src[i:i + 4]
        cand = table.get(key)
        table[key] = i
        if cand is None or i - cand > 65535:
            i += 1
            continue
        mlen = 4
        while i + mlen < n - 5 and src[cand + mlen] == src[i + mlen]:   # the last 5 bytes stay literals
            mlen += 1
        lit = i - anchor
        token = (min(lit, 15) << 4) | min(mlen - 4, 15)
        out.append(token)
        if lit >= 15:
            out += _lenbytes(lit - 15)
        out += src[anchor:i]
        out += struct.pack("<H", i - cand)
        if mlen - 4 >= 15:
            out += _lenbytes(mlen - 4 - 15)
        for k in range(i + 1, min(i + mlen, limit)):
            table[src[k:k + 4]] = k
        i += mlen
        anchor = i
    lit = n - anchor
    out.append(min(lit, 15) << 4)
    if lit >= 15:
        out += _lenbytes(lit - 15)
    out += src[anchor:]
    return bytes(out)


def lz4_decompress(src, size):
    out = bytearray()
    i = 0
    while i < len(src):
        token = src[i]
        i += 1
        lit = token >> 4
        if lit == 15:
            while True:
                b = src[i]
                i += 1
                lit += b
                if b != 255:
                    break
        out += src[i:i + lit]
        i += lit
        if i >= len(src):
            break
        off = src[i] | src[i + 1] << 8
        i += 2
        mlen = token & 15
        if mlen == 15:
            while True:
                b = src[i]
                i += 1
                mlen += b
                if b != 255:
                    break
        mlen += 4
        if off == 0 or off > len(out):
            raise ValueError("bad offset")
        for _ in range(mlen):
            out.append(out[-off])
    if len(out) != size:
        raise ValueError("bad size")
    return bytes(out)


def wrap(image):
    blocks = bytearray()
    for i in range(0, len(image), BLOCK):
        raw = image[i:i + BLOCK]
        c = lz4_compress(raw)
        if len(c) > BLOCK or lz4_decompress(c, len(raw)) != raw:
            sys.exit(f"mkloader: block {i // BLOCK} does not compress below {BLOCK} B")
        blocks += struct.pack("<II", len(c), len(raw)) + c
    body = head(crc16(image), len(image), LOAD, 0) + bytes(blocks)
    return head(crc16(body), 0x20, len(body), 0x41) + body


def check(ota, image):
    """chip/ota.c ota_stage's checks of a package's loader, and a full decode"""
    rd16 = lambda o: struct.unpack_from("<H", ota, o)[0]
    rd32 = lambda o: struct.unpack_from("<I", ota, o)[0]
    ln = rd32(8)
    assert crc16(ota[2:32]) == rd16(0) and rd32(4) == 0x20 and ota[12] == 0x41, "outer head"
    assert len(ota) == ln + 0x20 and ln <= OTA_AREA_LEN - 0x200, f"body {ln} B: too big to stage"
    assert crc16(ota[0x22:0x40]) == rd16(0x20) and rd32(0x28) == LOAD, "inner head"
    assert crc16(ota[0x20:]) == rd16(2), "body CRC"
    own = any(ota[i:i + 16] == MARK for i in range(0x48, 0x48 + 64 - 16 + 1)) and rd32(0x24) <= MAX_IMAGE
    assert own, "the loader marker is not in the first literals (chip/ota.c then checks the package's head instead)"
    i, dec = 0x40, bytearray()
    while i < len(ota):
        cl, dl = struct.unpack_from("<II", ota, i)
        dec += lz4_decompress(ota[i + 8:i + 8 + cl], dl)
        i += 8 + cl
    assert bytes(dec) == image and crc16(dec) == rd16(0x22), "decode"


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    image = open(sys.argv[1], "rb").read()
    if not image or len(image) > MAX_IMAGE:
        sys.exit(f"mkloader: loader image of {len(image)} B (1 .. {MAX_IMAGE})")
    if MARK not in image[:64]:
        sys.exit("mkloader: the image does not start with the BSP loader's marker")
    ota = wrap(image)
    check(ota, image)
    open(sys.argv[2], "wb").write(ota)
    print(f"loader: image {len(image)} B at {LOAD:#x}, ota.bin {len(ota)} B (checked as chip/ota.c checks it)")


if __name__ == "__main__":
    main()
