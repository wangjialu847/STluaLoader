import struct, sys
P = sys.argv[1] if len(sys.argv) > 1 else r'D:\agens\stlua\out\stlua.dat'
data = open(P, 'rb').read()
print('dat size', len(data))

# header
magic = data[:4]
version, n_methods, n_typeinfo, n_strings, name_pool_len = struct.unpack_from('<IIIII', data, 4)
methods_off, typeinfo_off, strings_off, namepool_off = struct.unpack_from('<IIII', data, 36)
idxA_off, idxB_off, idxT_off, tail_off = struct.unpack_from('<IIII', data, 52)
print(f'magic={magic!r} ver={version} n_methods={n_methods} n_typeinfo={n_typeinfo} n_strings={n_strings} namepool={name_pool_len}')
print(f'methods_off={methods_off} typeinfo_off={typeinfo_off} strings_off={strings_off} namepool_off={namepool_off}')

METHOD_SZ = 32
base = data

def mrow(i):
    o = methods_off + i * METHOD_SZ
    code_rva, minfo_rva, name_off = struct.unpack_from('<III', base, o)
    name_len, = struct.unpack_from('<H', base, o+12)
    nargs, pad0, kinds = struct.unpack_from('<BBI', base, o+14)
    ret_kind, flags = struct.unpack_from('<BB', base, o+21)
    short_off, short_len = struct.unpack_from('<IH', base, o+24)
    return dict(code_rva=code_rva, minfo_rva=minfo_rva, name_off=name_off, name_len=name_len,
                nargs=nargs, kinds=kinds, ret_kind=ret_kind, flags=flags, short_off=short_off, short_len=short_len)

def nm(r):
    o = namepool_off + r['name_off']
    return base[o:o+r['name_len']].decode('utf8','replace')

def knames(kinds, nargs):
    out=[]
    for i in range(nargs):
        k=(kinds>>(i*3))&7
        out.append({0:'void',1:'i32',2:'i64',3:'f32',4:'f64',5:'ptr'}.get(k,'?'))
    return out

# FAST_OK = flags bit0 (minfo present). Count them + sample getters.
fast = [i for i in range(n_methods) if mrow(i)['flags'] & 1]
print('FAST_OK (minfo present) methods:', len(fast))

# find by short-name substring
def find(sub, limit=8):
    res=[]
    for i in range(n_methods):
        r=mrow(i)
        n=nm(r)
        if sub.lower() in n.lower():
            res.append((i,r,n))
            if len(res)>=limit: break
    return res

for q in ['get_Version','AddGems','AddCoin','GetGem','PlayerData','gems','Gems','version','Version','is_']:
    hits = find(q, 6)
    if hits:
        print(f'\n== query "{q}" ==')
        for i,r,n in hits:
            print(f'  m#{i} {n!r} nargs={r["nargs"]} kinds={r["kinds"]:012b}({knames(r["kinds"],r["nargs"])}) ret={r["ret_kind"]} flags={r["flags"]:b} minfo_rva={r["minfo_rva"]:#x} code_rva={r["code_rva"]:#x}')
