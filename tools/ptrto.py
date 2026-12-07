"""Find 8-byte absolute pointers (preferred image base) to given RVAs in Resonance.exe, and dump
the 0x40 bytes around each hit as qwords (to see table layouts).
usage: ptrto.py exe rva_hex...
"""
import sys, struct, pefile
pe = pefile.PE(sys.argv[1], fast_load=True)
data = open(sys.argv[1], 'rb').read()
base = pe.OPTIONAL_HEADER.ImageBase
def rva(off):
    for s in pe.sections:
        if s.PointerToRawData <= off < s.PointerToRawData + s.SizeOfRawData:
            return off - s.PointerToRawData + s.VirtualAddress
for a in sys.argv[2:]:
    pat = struct.pack('<Q', base + int(a, 16))
    i = data.find(pat)
    if i < 0: print(a, 'no pointer'); continue
    while i >= 0:
        r = rva(i)
        print('%s <- %08x' % (a, r))
        for k in range(-2, 6):
            q, = struct.unpack_from('<Q', data, i + 8 * k)
            t = q - base if base <= q < base + 0x10000000 else None
            print('    %+3d  %016x %s' % (k, q, ('rva %08x' % t) if t is not None else ''))
        i = data.find(pat, i + 1)
