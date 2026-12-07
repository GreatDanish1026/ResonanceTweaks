"""Find rip-relative LEA refs to raw file offsets (hex) in Resonance.exe."""
import sys, re, pefile, struct
exe = sys.argv[1]
pe = pefile.PE(exe, fast_load=True)
data = open(exe, 'rb').read()
text = next(s for s in pe.sections if s.Name.startswith(b'.text'))
tb = data[text.PointerToRawData:text.PointerToRawData + text.SizeOfRawData]
def off2rva(off):
    for s in pe.sections:
        if s.PointerToRawData <= off < s.PointerToRawData + s.SizeOfRawData:
            return off - s.PointerToRawData + s.VirtualAddress
targets = {off2rva(int(a, 16)): a for a in sys.argv[2:]}
for m in re.finditer(rb'[\x48\x4c]\x8d[\x05\x0d\x15\x1d\x25\x2d\x35\x3d]', tb):
    i = m.start()
    tgt = text.VirtualAddress + i + 7 + struct.unpack_from('<i', tb, i + 3)[0]
    if tgt in targets:
        print('%08x  -> off %s' % (text.VirtualAddress + i, targets[tgt]))
