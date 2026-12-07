"""Print ASCII/UTF-16 strings in a PE that match a regex, with RVAs.
usage: findstr.py exe regex
"""
import sys, re, pefile
exe, pat = sys.argv[1], re.compile(sys.argv[2], re.I)
pe = pefile.PE(exe, fast_load=True)
data = open(exe, 'rb').read()
def rva(off):
    for s in pe.sections:
        if s.PointerToRawData <= off < s.PointerToRawData + s.SizeOfRawData:
            return off - s.PointerToRawData + s.VirtualAddress
    return None
for m in re.finditer(rb'[\x20-\x7e]{5,}', data):
    s = m.group().decode()
    if pat.search(s):
        print('%08x  a  %s' % (rva(m.start()) or 0, s[:160]))
for m in re.finditer(rb'(?:[\x20-\x7e]\x00){5,}', data):
    s = m.group().decode('utf-16le')
    if pat.search(s):
        print('%08x  w  %s' % (rva(m.start()) or 0, s[:160]))
