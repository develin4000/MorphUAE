# test/pup: checks the image pupload made: recomputes the layout and every
# relocation from the ELF file independently.  verify.py ELF IMAGE BASE STUBS
import struct, sys
f = open(sys.argv[1], 'rb').read(); img = open(sys.argv[2], 'rb').read()
base = int(sys.argv[3], 16); stubs = int(sys.argv[4], 16)
u32 = lambda d, o: struct.unpack_from('>I', d, o)[0]
u16 = lambda d, o: struct.unpack_from('>H', d, o)[0]
shoff, shnum, shstr = u32(f, 32), u16(f, 48), u16(f, 50)
sec = [struct.unpack_from('>10I', f, shoff + 40 * i) for i in range(shnum)]
nm = lambda i: f[sec[shstr][4] + sec[i][0]:].split(b'\0')[0].decode()
symtab = [i for i in range(shnum) if sec[i][1] == 2][0]
strtab = sec[symtab][6]
syms = [struct.unpack_from('>IIIBBH', f, sec[symtab][4] + 16 * k) for k in range(sec[symtab][5] // 16)]
sname = lambda s: f[sec[strtab][4] + s[0]:].split(b'\0')[0].decode()
imports = [k for k, s in enumerate(syms) if k and s[5] == 0 and s[0]]
pos = 64 + 32 * len(imports)
where = {}
for i in range(shnum):
    if sec[i][2] & 2 and sec[i][5]:
        a = max(sec[i][8], 4); pos = (pos + a - 1) & ~(a - 1); where[i] = base + pos; pos += sec[i][5]
order = ['(unknown)', 'PPCCallOS', 'PPCGetTaskAttr', 'PPCOpen', 'PPCClose', 'PPCRead', 'PPCWrite', 'PPCSeek',
         'PPCSetSignal', 'PPCAllocVec', 'PPCFreeVec', 'PPCCreatePool', 'PPCDeletePool', 'PPCAllocPooled',
         'PPCFreePooled', 'PPCCacheFlush']
value = {}
for n, k in enumerate(imports):
    t = base + 64 + 32 * n; value[k] = t
    stub = stubs + 8 * order.index(sname(syms[k]))
    w = [u32(img, t - base + 4 * i) for i in range(6)]
    assert w[2] == 0x3d800000 | stub >> 16 and w[3] == 0x618c0000 | (stub & 0xffff), sname(syms[k])
    assert w[4] == 0x7d8903a6 and w[5] == 0x4e800420
    nameAt = (w[0] & 0xffff) << 16 | (w[1] & 0xffff)
    assert img[nameAt - base:].split(b'\0')[0].decode() == sname(syms[k])
for k, s in enumerate(syms):
    if k not in value:
        value[k] = where.get(s[5], 0) + s[1] if s[5] not in (0, 0xfff1) else s[1]
# expected image: the sections' bytes, then the relocations on top
exp = bytearray(img)
for i, w in where.items():
    o = w - base
    exp[o:o + sec[i][5]] = f[sec[i][4]:sec[i][4] + sec[i][5]] if sec[i][1] != 8 else bytes(sec[i][5])
count = {}
for i in range(shnum):
    if sec[i][1] != 4 or sec[i][7] not in where: continue
    t = sec[i][7]
    for r in range(sec[i][5] // 12):
        off, info, add = struct.unpack_from('>IIi', f, sec[i][4] + 12 * r)
        typ, k = info & 0xff, info >> 8
        P = where[t] + off; V = (value[k] + add) & 0xffffffff; o = P - base
        count[typ] = count.get(typ, 0) + 1
        if typ == 1: struct.pack_into('>I', exp, o, V)
        elif typ == 4: struct.pack_into('>H', exp, o, V & 0xffff)
        elif typ == 6: struct.pack_into('>H', exp, o, ((V + 0x8000) >> 16) & 0xffff)
        elif typ == 10:
            d = (V - P) & 0xffffffff
            struct.pack_into('>I', exp, o, (u32(exp, o) & ~0x03fffffc & 0xffffffff) | (d & 0x03fffffc))
            assert u32(exp, o) >> 26 == 18
        else: raise SystemExit('type %d not checked' % typ)
bad = [i for i in range(len(img)) if img[i] != exp[i]]
print('relocations', count, 'differing bytes', len(bad), [hex(base + b) for b in bad[:8]])
print('entry section .text at', hex(where[[i for i in where if nm(i) == '.text'][0]]))
sys.exit(1 if bad else 0)
