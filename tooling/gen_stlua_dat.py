#!/usr/bin/env python3
"""gen_stlua_dat.py — build stlua.dat v1 from il2cppdumper script.json.
Usage: python gen_stlua_dat.py OUT_DIR
Writes OUT_DIR/stlua.dat + OUT_DIR/stlua_dat_blob.S (clang .incbin blob).

Row layouts match src/stlua.h (sl_method_t 32B, sl_typeinfo_t 12B, sl_dat_hdr_t 132B).
"""
import json, struct, hashlib, os, sys

SCRIPT_JSON = r"D:\il2cppdumper\script.json"
LIBIL2CPP   = r"D:\huocairen\lib\arm64-v8a\libil2cpp.so"

K_VOID, K_I32, K_I64, K_F32, K_F64, K_PTR = 0, 1, 2, 3, 4, 5

def fnv1a32(s: bytes) -> int:
    h = 0x811C9DC5
    for b in s:
        h ^= b
        h = (h * 0x01000193) & 0xFFFFFFFF
    return h

def kind_of_type(tok: str):
    t = tok.strip()
    if t in ("int32_t", "bool", "int8_t", "uint8_t", "int16_t", "uint16_t"):
        return K_I32
    if t in ("int64_t", "intptr_t", "uint64_t"):
        return K_I64
    if t == "float":
        return K_F32
    if t == "double":
        return K_F64
    if "*" in t:
        return K_PTR
    return None

def split_params(sig: str):
    """'Type Owner__Meth (t1 n1, t2 n2, const MethodInfo* method);' -> (ret_tok, [(type,name)...])"""
    i = sig.find("(")
    if i < 0:
        return None, []
    j = sig.rfind(")")
    inner = sig[i + 1:j].strip()
    ret_tok = sig[:i].rsplit(" ", 1)[0].strip() or "void"
    if not inner:
        return ret_tok, []
    out = []
    for p in inner.split(","):
        p = p.strip()
        sp = p.rsplit(" ", 1)
        out.append((sp[0] if len(sp) > 1 else p, sp[1] if len(sp) > 1 else ""))
    return ret_tok, out

def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else r"D:\agens\stlua\out"
    data = json.load(open(SCRIPT_JSON, encoding="utf-8"))
    sm, smm, meta = data["ScriptMethod"], data["ScriptMetadataMethod"], data["ScriptMetadata"]
    print(f"SM={len(sm)} SMM={len(smm)} META={len(meta)}")

    # minfo join: SMM.MethodAddress -> SMM.Address
    smm_by_addr = {}
    for m in smm:
        ma = m.get("MethodAddress")
        if ma is not None:
            smm_by_addr.setdefault(ma, []).append(m)

    # interner
    pool = bytearray()
    intern = {}
    def intern_str(s):
        off = intern.get(s)
        if off is None:
            off = len(pool)
            b = s.encode("utf-8")
            pool.extend(b)
            intern[s] = off
        return off, len(s.encode("utf-8"))

    rows = []
    n_fast = n_unsafe = n_nominfo = 0
    for e in sm:
        addr, name = e.get("Address"), e.get("Name", "")
        if addr is None or not name:
            continue
        lst = smm_by_addr.get(addr)
        minfo = (lst[0].get("Address") or 0) if lst else 0
        ret_tok, params = split_params(e.get("Signature", ""))
        ret_kind = kind_of_type(ret_tok) or K_VOID
        is_inst = bool(params) and params[0][1] == "__this"
        user = params[1:] if is_inst else params
        kinds, ok = [], True
        for (t, _nm) in user:
            k = kind_of_type(t)
            if k is None:
                ok = False
                break
            kinds.append(k)
        nargs = min(len(kinds), 8)
        kindbits = 0
        for i, k in enumerate(kinds[:8]):
            kindbits |= (k & 7) << (i * 3)
        flags = (0x1 if minfo else 0) | (0x2 if is_inst else 0)
        if ok and minfo:
            n_fast += 1
        elif minfo:
            n_unsafe += 1
        else:
            n_nominfo += 1
        name_off, name_len = intern_str(name)
        head, meth = (name.split("$$", 1) + [None])[:2] if "$$" in name else (None, name)
        if head:
            short = f"{head.rsplit('.', 1)[-1]}$$ {meth.split('<', 1)[0]}".replace("$$ ", "$$")
            short_off, short_len = intern_str(short)
        else:
            short, short_off, short_len = "", 0xFFFFFFFF, 0
        rows.append({
            "code_rva": addr & 0xFFFFFFFF, "minfo_rva": minfo & 0xFFFFFFFF,
            "name_off": name_off, "name_len": name_len,
            "nargs": nargs, "kinds": kindbits & 0xFFFFFFFF,
            "ret_kind": ret_kind, "flags": flags,
            "short_off": short_off, "short_len": short_len,
            "name": name, "short": short,
        })
    print(f"rows={len(rows)} fast_ok={n_fast} unsafe_kinds={n_unsafe} no_minfo={n_nominfo}")

    tis = []
    for m in meta:
        a, nm = m.get("Address"), m.get("Name", "")
        if a is None or not nm:
            continue
        dotted = nm[:-8] if nm.endswith("_TypeInfo") else nm
        noff, nlen = intern_str(dotted)
        tis.append((a & 0xFFFFFFFF, noff, nlen))
    probe_rva = 0
    probe_name = ""
    for a, noff, nlen in tis:
        nm = pool[noff:noff+nlen].decode("utf-8", "replace")
        if "MonoBehaviour" in nm:
            probe_rva, probe_name = a, nm
            break
    if not probe_rva and tis:
        probe_rva = min(x[0] for x in tis if x[0])
    poff, plen = intern_str(probe_name)
    print(f"typeinfo={len(tis)} probe_rva=0x{probe_rva:x}")

    N, NT = len(rows), len(tis)
    pool = bytes(pool)

    def padto(off, align=4):
        return off + (-off) % align

    hlen = 132
    off_methods = hlen
    off_ti = off_methods + N * 32
    off_strings = off_ti + NT * 12            # v1: no strings section
    off_pool = off_strings
    off_idxA = padto(off_pool + len(pool))
    off_idxB = off_idxA + N * 8
    off_idxT = off_idxB + N * 8
    total = off_idxT + NT * 8

    sha = bytes(64)
    if os.path.exists(LIBIL2CPP):
        sha = hashlib.sha256(open(LIBIL2CPP, "rb").read()).digest()
    hdr = struct.pack(
        "<4s13I64s3I",
        b"SLU\x01",
        1, N, NT, 0, len(pool),
        off_methods, off_ti, off_strings, off_pool,
        off_idxA, off_idxB, off_idxT,
        total,
        sha,
        probe_rva & 0xFFFFFFFF, plen, poff,
    )
    assert len(hdr) == hlen

    methods_blob = bytearray()
    for m in rows:
        methods_blob += struct.pack("<IIIHBBIBB2xIHH",
            m["code_rva"], m["minfo_rva"], m["name_off"], m["name_len"],
            m["nargs"], 0, m["kinds"] & 0xFFFFFFFF, m["ret_kind"], m["flags"] & 0xFF,
            m["short_off"], m["short_len"], 0)
    assert len(methods_blob) == N * 32

    ti_blob = bytearray()
    for a, noff, nlen in tis:
        ti_blob += struct.pack("<IIHH", a, noff, nlen, 0)
    assert len(ti_blob) == NT * 12

    idxA = sorted(((fnv1a32(m["name"].encode("utf-8")), i) for i, m in enumerate(rows)), key=lambda x: (x[0], x[1]))
    idxB = sorted(((fnv1a32(m["short"].encode("utf-8")), i) for i, m in enumerate(rows) if m["short_off"] != 0xFFFFFFFF),
                  key=lambda x: (x[0], x[1]))
    idxT = sorted(((fnv1a32(pool[t[1]:t[1]+t[2]].decode("utf-8","replace").encode("utf-8")), i)
                   for i, t in enumerate(tis)), key=lambda x: (x[0], x[1]))

    out = bytearray()
    out += hdr
    out += methods_blob
    out += ti_blob
    out += pool
    if len(out) < off_idxA:
        out += b"\x00" * (off_idxA - len(out))
    assert len(out) == off_idxA, (len(out), off_idxA)
    out += struct.pack(f"<{len(idxA)}Q", *[(h << 32) | i for h, i in idxA])
    out += struct.pack(f"<{len(idxB)}Q", *[(h << 32) | i for h, i in idxB])
    out += struct.pack(f"<{len(idxT)}Q", *[(h << 32) | i for h, i in idxT])
    assert len(out) == total

    os.makedirs(out_dir, exist_ok=True)
    dat_path = os.path.join(out_dir, "stlua.dat")
    open(dat_path, "wb").write(bytes(out))
    print(f"wrote {dat_path}: {len(out)} bytes")

    asm_path = os.path.join(out_dir, "stlua_dat_blob.S")
    with open(asm_path, "w") as f:
        f.write(".section .data\n")
        f.write(".align 4\n")
        f.write(".globl sl_dat_blob\n")
        f.write(".type sl_dat_blob, @object\n")
        f.write("sl_dat_blob:\n")
        # Relative .incbin (resolved from the repo root at clang time, via
        # build_stlua.ps1's Push-Location $root) so the blob is portable
        # across machines/clones. The dat must sit at <root>/out/stlua.dat.
        f.write('.incbin "out/stlua.dat", 0, {}\n'.format(len(out)))
        f.write(".globl sl_dat_blob_len\n")
        f.write(".type sl_dat_blob_len, @object\n")
        f.write("sl_dat_blob_len:\n")
        f.write(f".quad {len(out)}\n")
        f.write(".globl sl_probe_rva\n")
        f.write(".type sl_probe_rva, @object\n")
        f.write("sl_probe_rva:\n")
        f.write(f".quad {probe_rva & 0xFFFFFFFF}\n")
        f.write(".globl sl_probe_min\n")
        f.write(".type sl_probe_min, @object\n")
        f.write("sl_probe_min:\n")
        f.write(".quad 1\n")
    print(f"wrote {asm_path}")

if __name__ == "__main__":
    main()
