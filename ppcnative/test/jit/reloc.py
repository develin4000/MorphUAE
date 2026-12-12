"""Relocates guest.elf (one section, MorphOS ld leaves it relocatable) to a
fixed address and writes it as a flat binary: reloc.py in.elf out.bin base"""
import struct, sys

data = open(sys.argv[1], 'rb').read()
base = int(sys.argv[3], 0)

def u16(o): return struct.unpack('>H', data[o:o + 2])[0]
def u32(o): return struct.unpack('>I', data[o:o + 4])[0]

shoff, shentsize, shnum = u32(0x20), u16(0x2e), u16(0x30)
sections = []
for i in range(shnum):
    o = shoff + i * shentsize
    sections.append(dict(type=u32(o + 4), offset=u32(o + 16), size=u32(o + 20),
                         link=u32(o + 24), info=u32(o + 28), entsize=u32(o + 36)))

# the one code section and its relocations
text_index = next(i for i, s in enumerate(sections) if s['type'] == 1 and s['size'])
text = bytearray(data[sections[text_index]['offset']:][:sections[text_index]['size']])
rela = next(s for s in sections if s['type'] == 4 and s['info'] == text_index)
symtab = sections[rela['link']]

def symbol(n):
    o = symtab['offset'] + n * 16
    value, shndx = u32(o + 4), u16(o + 14)
    if shndx not in (text_index, 0xfff1):
        raise SystemExit('symbol %d in section %d' % (n, shndx))
    return value + (base if shndx == text_index else 0)

def put16(o, v): text[o:o + 2] = struct.pack('>H', v & 0xffff)
def put32(o, v): text[o:o + 4] = struct.pack('>I', v & 0xffffffff)
def get32(o): return struct.unpack('>I', text[o:o + 4])[0]

for i in range(rela['size'] // 12):
    o = rela['offset'] + i * 12
    offset, info, addend = u32(o), u32(o + 4), struct.unpack('>i', data[o + 8:o + 12])[0]
    kind, s = info & 0xff, symbol(info >> 8) + addend
    place = base + offset
    if kind == 1:   put32(offset, s)                                   # ADDR32
    elif kind == 4: put16(offset, s)                                   # ADDR16_LO
    elif kind == 5: put16(offset, s >> 16)                             # ADDR16_HI
    elif kind == 6: put16(offset, (s + 0x8000) >> 16)                  # ADDR16_HA
    elif kind == 10: put32(offset, (get32(offset) & 0xfc000003) | ((s - place) & 0x03fffffc))  # REL24
    elif kind == 11: put32(offset, (get32(offset) & 0xffff0003) | ((s - place) & 0xfffc))      # REL14
    elif kind == 26: put32(offset, s - place)                          # REL32
    else: raise SystemExit('relocation type %d' % kind)

open(sys.argv[2], 'wb').write(text)
