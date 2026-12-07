"""Read static values at RVAs in Resonance.exe.
usage: peek.py exe f:rva ... | b:rva:count
"""
import sys, struct, pefile
exe = sys.argv[1]
pe = pefile.PE(exe, fast_load=True)
data = open(exe, 'rb').read()
for a in sys.argv[2:]:
    kind, rest = a.split(':', 1)
    parts = rest.split(':')
    rva = int(parts[0], 16)
    sec = next(s for s in pe.sections if s.VirtualAddress <= rva < s.VirtualAddress + max(s.Misc_VirtualSize, s.SizeOfRawData))
    off = rva - sec.VirtualAddress + sec.PointerToRawData
    inraw = rva - sec.VirtualAddress < sec.SizeOfRawData
    name = sec.Name.rstrip(b'\0').decode()
    if not inraw:
        print('%08x %s (uninitialised, set at runtime)' % (rva, name)); continue
    if kind == 'f':
        print('%08x %s f=%g' % (rva, name, struct.unpack_from('<f', data, off)[0]))
    else:
        n = int(parts[1], 16) if len(parts) > 1 else 1
        print('%08x %s %s' % (rva, name, data[off:off + n].hex(' ')))
