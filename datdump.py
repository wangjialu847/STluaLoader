#!/usr/bin/env python3
# datdump.py — scan stlua.dat for static + FAST_OK methods with simple signatures.
import struct, re

PATH = r"D:\agens\stlua\out\stlua.dat"
data = open(PATH, "rb").read()
print("dat size:", len(data))

def U32(o): return struct.unpack_from("<I", data, o)[0]

magic = data[0:4]
version      = U32(4)
n_m          = U32(8)
n_t          = U32(12)
n_s          = U32(16)
npl          = U32(20)
methods_off  = U32(24)
typeinfo_off = U32(28)
strings_off  = U32(32)
namepool_off = U32(36)
idxA_off     = U32(40)
idxB_off     = U32(44)
idxT_off     = U32(48)
tail_off     = U32(52)
print(f"magic={magic} ver={version} n_methods={n_m} n_typeinfo={n_t} n_strings={n_s}")
print(f"methods_off={methods_off:#x} namepool_off={namepool_off:#x} (npl={npl})")

def name(off, ln):
    return data[off:off+ln].decode("utf-8", "replace")

RETK = {0:"void",1:"i32",2:"i64",3:"f32",4:"f64",5:"ptr"}

cand = []
for i in range(n_m):
    o = methods_off + i*32
    code_rva, minfo_rva, n_off = struct.unpack_from("<3I", data, o)
    n_len, nargs, pad0 = struct.unpack_from("<HBB", data, o+12)
    kinds, ret_kind, flags = struct.unpack_from("<IBB", data, o+16)
    if minfo_rva == 0:            # need minfo for fast path
        continue
    if (flags & 1) == 0:         # not FAST_OK
        continue
    if (flags & 2) != 0:         # INSTANCE -> skip, want static
        continue
    for a in range(nargs):
        if ((kinds >> (a*3)) & 7) in (3,4):
            break
    else:
        if ret_kind in (0,1,2,5):
            cand.append((i, code_rva, minfo_rva, nargs, ret_kind, flags, name(n_off, n_len)))

print(f"\nstatic+fast_ok+no-f/d-args: {len(cand)} candidates\n")
zero = [c for c in cand if c[3]==0]
print(f"0-arg static fast_ok: {len(zero)}\n")
shown = 0
for c in zero:
    nm = c[6]
    if re.match(r"^(System|UnityEngine|Unity|Mono)", nm):
        print(f"  [{c[0]:>5}] ret={RETK[c[4]]:>4}  {nm}   (code={c[1]:#x} minfo={c[2]:#x})")
        shown += 1
        if shown >= 50: break
print(f"(shown {shown} of {len(zero)} 0-arg system candidates)")
