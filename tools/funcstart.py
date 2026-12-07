"""Find the start/end of the function containing an RVA using .pdata (x64 unwind table).
usage: funcstart.py exe rva_hex [...]
"""
import sys, pefile, struct
exe = sys.argv[1]
pe = pefile.PE(exe, fast_load=True)
data = open(exe, 'rb').read()
d = pe.OPTIONAL_HEADER.DATA_DIRECTORY[3]
sec = next(s for s in pe.sections if s.VirtualAddress <= d.VirtualAddress < s.VirtualAddress + s.Misc_VirtualSize)
off = d.VirtualAddress - sec.VirtualAddress + sec.PointerToRawData
ents = [struct.unpack_from('<III', data, off + i * 12) for i in range(d.Size // 12)]
for a in sys.argv[2:]:
    r = int(a, 16)
    for b, e, u in ents:
        if b <= r < e:
            print('%s in %08x-%08x' % (a, b, e))
            break
    else:
        print(a, 'no pdata entry')
