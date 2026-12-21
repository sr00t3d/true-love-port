#!/usr/bin/env python3
"""save_edit.py — parser/editor do arquivo SAVE do True Love (T_LOVE95.EXE).

Layout cravado (docs/save_end_layout.md §1 + TRUE_LOVE_ENG_REA.md §8):
  SAVE = 9 slots × 1324 B (0x52c). Por slot:
    [   0.. 255] SYSVAR1 (bit-array 800 bits)
    [ 256.. 511] SYSVAR2 (idem)
    [ 512.. 767] STAT    (256 B bytewise)
    [ 768..1279] VAR     (u16[256], bytes LE)
    [1280..1295] FLAG    (16 B)
    [1296..1297] u16 LE pcA = this[0x105c] - scriptbuf_base
    [1298..1299] pad (0000)
    [1300..1307] 8 B nome-A, ROR-2 encoded (byte alvo = ROL2 => ASCII; encode = ROR2)
    [1308..1309] u16 LE sel  = this[0x1064] (0: reg-A é o corrente, 1: reg-B)
    [1310..1311] u16 LE pcB = this[0x1060] - base
    [1312..1313] pad (0000)
    [1314..1321] 8 B nome-B, ROR-2 encoded
    [1322..1323] u16 LE pcC = this[0x1068] - base

Transform de nome (FUN_00409c00 @0x409c00, §0.2 do save_end_layout.md):
  disco -> ASCII: b_rol2 = ((b<<2) | (b>>6)) & 0xff     (decode)
  ASCII -> disco: b_ror2 = ((b>>2) | (b<<6)) & 0xff     (encode)
  Verificação: 53505293 -> "MAIN"; 539155... -> "MENU"; 94d3d70c4c -> "RO_01".

Uso:
  python3 save_edit.py SAVE                 # dump resumido dos 9 slots
  python3 save_edit.py SAVE --verify        # reencode byte-identical (round-trip)
  python3 save_edit.py SAVE --json          # dump completo em JSON
  python3 save_edit.py SAVE --set-var 0 45 1234 [--out novo.bin]   # VAR[45]=1234
  python3 save_edit.py SAVE --set-stat 0 31 50     # STAT[31]=50
  python3 save_edit.py SAVE --set-sysvar1 0 17 1   # SYSVAR1 bit17=1
  python3 save_edit.py SAVE --set-name 5 A RO_02   # renomeia reg-A do slot 5
  python3 save_edit.py SAVE --set-pc 7 A 0x2be4 [--set-pc 7 C 0x1009]
  python3 save_edit.py SAVE --set-sel 0 1          # reg corrente = B

Gravação: só em --out (arquivo NOVO); o original fica intacto.
"""
import argparse
import json
import struct
import sys

SLOT = 1324
SLOTS = 9


def rol2(b: int) -> int:
    return ((b << 2) | (b >> 6)) & 0xFF


def ror2(b: int) -> int:
    return ((b >> 2) | (b << 6)) & 0xFF


def decode_name(raw: bytes) -> str:
    return bytes(rol2(b) for b in raw).rstrip(b"\x00").decode("latin-1")


def encode_name(name: str) -> bytes:
    out = bytes(ror2(b) for b in name.encode("latin-1")[:8])
    return out + b"\x00" * (8 - len(out))


def set_bit(block: bytearray, bit: int, val: int) -> None:
    if val:
        block[bit // 8] |= 1 << (bit % 8)
    else:
        block[bit // 8] &= ~(1 << (bit % 8)) & 0xFF


def parse_slot(blk: bytes) -> dict:
    pcA, pad1 = struct.unpack_from("<HH", blk, 1296)
    sel = struct.unpack_from("<H", blk, 1308)[0]
    pcB, pad2 = struct.unpack_from("<HH", blk, 1310)
    pcC = struct.unpack_from("<H", blk, 1322)[0]
    var = [struct.unpack_from("<H", blk, 768 + 2 * i)[0] for i in range(256)]
    return {
        "pcA": pcA, "pad1": pad1, "nameA": decode_name(blk[1300:1308]),
        "sel": sel, "pcB": pcB, "pad2": pad2,
        "nameB": decode_name(blk[1314:1322]), "pcC": pcC,
        "sysvar1": list(blk[:256]), "sysvar2": list(blk[256:512]),
        "stat": list(blk[512:768]), "var": var, "flag": list(blk[1280:1296]),
        "rawTail": blk[1296:].hex(),
    }


def components(slot: dict) -> tuple:
    sys1 = bytes(slot["sysvar1"]); sys2 = bytes(slot["sysvar2"])
    stat = bytes(slot["stat"]);    var = b"".join(struct.pack("<H", v) for v in slot["var"])
    flag = bytes(slot["flag"])
    tail = struct.pack("<HH", slot["pcA"], 0) + encode_name(slot["nameA"]) \
        + struct.pack("<HHH", slot["sel"], slot["pcB"], 0) \
        + encode_name(slot["nameB"]) + struct.pack("<H", slot["pcC"])
    return sys1 + sys2 + stat + var + flag + tail


def dump(d: bytes) -> None:
    for s in range(SLOTS):
        st = parse_slot(d[s * SLOT:(s + 1) * SLOT])
        n_s1 = sum(1 for b in st["sysvar1"] if b)
        n_st = sum(1 for b in st["stat"] if b)
        n_v = sum(1 for v in st["var"] if v)
        n_f = sum(1 for b in st["flag"] if b)
        print(f"slot {s}: PCs(A={st['pcA']:#06x} B={st['pcB']:#06x} C={st['pcC']:#06x}) "
              f"sel={st['sel']} A={st['nameA']!r:9} B={st['nameB']!r:7} "
              f"| nz: sys1={n_s1} stat={n_st} var={n_v}/256 flag={n_f} "
              f"| tail@1300={st['rawTail'][8:16]}")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("save", help="arquivo SAVE (11916 B) — lido read-only")
    ap.add_argument("--json", action="store_true", help="dump completo em JSON")
    ap.add_argument("--verify", action="store_true", help="re-encode e compara byte a byte")
    ap.add_argument("--out", help="grava o resultado em um NOVO arquivo (nunca o original)")
    ap.add_argument("--set-var", nargs=3, metavar=("SLOT", "IDX", "VAL"), action="append")
    ap.add_argument("--set-stat", nargs=3, metavar=("SLOT", "IDX", "VAL"), action="append")
    ap.add_argument("--set-flag", nargs=3, metavar=("SLOT", "IDX", "VAL"), action="append")
    ap.add_argument("--set-sysvar1", nargs=3, metavar=("SLOT", "BIT", "VAL"), action="append")
    ap.add_argument("--set-sysvar2", nargs=3, metavar=("SLOT", "BIT", "VAL"), action="append")
    ap.add_argument("--set-name", nargs=3, metavar=("SLOT", "A|B", "STR"), action="append")
    ap.add_argument("--set-pc", nargs=3, metavar=("SLOT", "A|B|C", "HEXVAL"), action="append")
    ap.add_argument("--set-sel", nargs=2, metavar=("SLOT", "VAL"), action="append")
    args = ap.parse_args()

    d = open(args.save, "rb").read()
    if len(d) != SLOTS * SLOT:
        sys.exit(f"tamanho inesperado: {len(d)} (esperado {SLOTS * SLOT})")

    slots = [parse_slot(d[i * SLOT:(i + 1) * SLOT]) for i in range(SLOTS)]
    data = bytearray(d)

    def apply_slot(s: int, fn) -> None:
        comp = bytearray(components(slots[s]))
        base = s * SLOT
        new = fn(comp)
        data[base:base + SLOT] = new
        slots[s] = parse_slot(bytes(new))

    def hex_int(v: str) -> int:
        return int(v, 0)

    for a in (args.set_var or []):
        s, i, v = map(int, a); apply_slot(s, lambda c: bytearray(cfg(c, 768 + 2 * i, v)))
    for a in (args.set_stat or []):
        s, i, v = map(int, a); apply_slot(s, lambda c: bytearray(setter(c, 512 + i, v)))
    for a in (args.set_flag or []):
        s, i, v = map(int, a); apply_slot(s, lambda c: bytearray(setter(c, 1280 + i, v)))
    for a in (args.set_sysvar1 or []):
        s, b, v = map(int, a); apply_slot(s, lambda c: bytearray(setbit(c, b, v)))
    for a in (args.set_sysvar2 or []):
        s, b, v = map(int, a); apply_slot(s, lambda c: bytearray(setbit(c, 256 * 8 + b, v)))
    for a in (args.set_name or []):
        s, reg, name = a; s = int(s)
        assert reg in ("A", "B"), "reg = A|B"
        apply_slot(s, lambda c: bytearray(repl_name(c, reg, name)))
    for a in (args.set_pc or []):
        s, reg, v = a; s = int(s); v = hex_int(v)
        assert reg in ("A", "B", "C")
        off = {"A": 1296, "B": 1310, "C": 1322}[reg]
        apply_slot(s, lambda c: bytearray(cfg(c, off, v)))

    if args.verify:
        orig = bytes(d)
        rebuilt = b"".join(components(st) for st in slots)
        ok = rebuilt == orig
        print(f"verify: {'OK — byte-identical (9/9 slots)' if ok else 'FALHOU'}")
        return 0 if ok else 1

    for a in (args.set_sel or []):
        s, v = int(a[0]), int(a[1])
        if not args.out:
            sys.exit("edições exigem --out (arquivo novo; original intacto)")
        apply_slot(s, lambda c, _v=v: bytearray(cfg(c, 1308, _v)))

    if args.out:
        open(args.out, "wb").write(bytes(data))
        print(f"gravado: {args.out} ({len(data)} B)")

    if args.json:
        print(json.dumps(slots, ensure_ascii=False))
    else:
        dump(bytes(data))
    return 0


def cfg(buf: bytearray, off: int, val: int) -> bytearray:
    struct.pack_into("<H", buf, off, val)
    return buf


def setter(buf: bytearray, off: int, val: int) -> bytearray:
    buf[off] = val & 0xFF
    return buf


def setbit(buf: bytearray, bit: int, val: int) -> bytearray:
    if val:
        buf[bit // 8] |= 1 << (bit % 8)
    else:
        buf[bit // 8] &= ~(1 << (bit % 8)) & 0xFF
    return buf


def repl_name(buf: bytearray, reg: str, name: str) -> bytearray:
    enc = encode_name(name)
    if reg == "B":
        buf[1314:1322] = enc
    else:
        buf[1300:1308] = enc
    return buf


if __name__ == "__main__":
    sys.exit(main())
