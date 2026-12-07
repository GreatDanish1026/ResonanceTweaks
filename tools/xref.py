"""Find rip-relative LEA/MOV references to strings in Resonance.exe.
usage: xref.py exe "string1" "string2" ...   (exact, NUL-terminated ASCII)
"""
import sys, re, pefile, struct

exe = sys.argv[1]
pe = pefile.PE(exe, fast_load=True)
data = open(exe, 'rb').read()
base = pe.OPTIONAL_HEADER.ImageBase
text = next(s for s in pe.sections if s.Name.startswith(b'.text'))
t_raw, t_va, t_size = text.PointerToRawData, text.VirtualAddress, text.SizeOfRawData
tb = data[t_raw:t_raw + t_size]

def off2rva(off):
    for s in pe.sections:
        if s.PointerToRawData <= off < s.PointerToRawData + s.SizeOfRawData:
            return off - s.PointerToRawData + s.VirtualAddress
    return None

targets = {}
for s in sys.argv[2:]:
    pat = b'\x00' + s.encode() + b'\x00'
    for m in re.finditer(re.escape(pat), data):
        rva = off2rva(m.start() + 1)
        if rva is not None:
            targets[rva] = s

# scan for disp32 operands: lea r, [rip+disp] = (REX) 8D modrm(00 reg 101)
hits = []
for m in re.finditer(rb'[\x48\x4c]\x8d[\x05\x0d\x15\x1d\x25\x2d\x35\x3d]', tb):
    i = m.start()
    disp = struct.unpack_from('<i', tb, i + 3)[0]
    tgt = t_va + i + 7 + disp
    if tgt in targets:
        hits.append((t_va + i, targets[tgt]))
for rva, s in hits:
    print('%08x  %s' % (rva, s))
