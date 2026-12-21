#!/usr/bin/env python3
"""Statically extract the RT_GROUP_ICON/RT_ICON icon from a PE
(without running the binary) and write a PNG.
Usage: extract_icon.py EXE OUT.png [size]"""
import struct, sys
from PIL import Image
import io

data = open(sys.argv[1], "rb").read()
out = sys.argv[2]
size = int(sys.argv[3]) if len(sys.argv) > 3 else 256
assert data[:2] == b"MZ"
pe = struct.unpack_from("<I", data, 0x3c)[0]
assert data[pe:pe+4] == b"PE\0\0"
nsec = struct.unpack_from("<H", data, pe+6)[0]
opt = struct.unpack_from("<H", data, pe+20)[0]
magic = struct.unpack_from("<H", data, pe+24)[0]
dd = pe+24+(112 if magic == 0x20b else 96)
rsrc_rva, rsrc_size = struct.unpack_from("<II", data, dd+2*8)
secs = []
for i in range(nsec):
    o = pe+24+opt+i*40
    vs, va, rs, rp = struct.unpack_from("<IIII", data, o+8)
    secs.append((va, max(vs, rs), rp))
def rva2off(rva):
    for va, vs, rp in secs:
        if va <= rva < va+vs:
            return rp+(rva-va)
    raise ValueError(f"RVA {rva:#x} outside the sections")
base = rva2off(rsrc_rva)
def entries(off):
    _, _, _, _, named, ids = struct.unpack_from("<IIHHHH", data, off)
    res = []
    for i in range(named+ids):
        name, val = struct.unpack_from("<II", data, off+16+i*8)
        res.append((name & 0x7fffffff, val))
    return res
def leaf(val):
    # val with the high bit set = subdirectory; otherwise a data entry
    if val & 0x80000000:
        return entries(base+(val & 0x7fffffff))
    o = base+val
    rva, sz, _, _ = struct.unpack_from("<IIII", data, o)
    return data[rva2off(rva):rva2off(rva)+sz]
def first_leaf(val):
    r = leaf(val)
    while isinstance(r, list):
        r = leaf(r[0][1])
    return r
icons, groups = {}, []
for typ, val in entries(base):
    if typ == 3:      # RT_ICON
        for name, v2 in leaf(val):
            icons[name] = first_leaf(v2)
    elif typ == 14:   # RT_GROUP_ICON
        for name, v2 in leaf(val):
            groups.append(first_leaf(v2))
print(f"RT_ICON={sorted(icons)} groups={len(groups)}")
if not groups or not icons:
    sys.exit("no icon in the PE resources")
grp = groups[0]
reserved, typ, count = struct.unpack_from("<HHH", grp, 0)
print(f"group: type={typ} count={count}")
# Rebuild the .ico: header + entries with offsets, then the images
hdr = struct.pack("<HHH", 0, 1, count)
ents, blobs, off = b"", b"", 6+16*count
for i in range(count):
    e = grp[6+i*14:6+(i+1)*14]
    w, h, cc, res, planes, bits, sz, nid = struct.unpack("<BBBBHHIH", e)
    blob = icons[nid]
    print(f" entry {i}: {w or 256}x{h or 256} planes={planes} bits={bits} bytes={len(blob)} id={nid}")
    ents += struct.pack("<BBBBHHII", w, h, cc, res, planes, bits, len(blob), off)
    blobs += blob; off += len(blob)
ico = hdr+ents+blobs
open(out.rsplit(".",1)[0]+".ico","wb").write(ico)
img = Image.open(io.BytesIO(ico))
print("ico size:", img.size, img.mode, "sizes:", img.info.get("sizes"))
img = img.convert("RGBA")
img.save(out.rsplit(".",1)[0]+"_orig.png")
if img.size != (size, size):
    img = img.resize((size, size), Image.NEAREST)
img.save(out)
print("saved", out, img.size)
