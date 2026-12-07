"""Find direct call/jmp rel32 sites to target RVAs, plus pointers to them in data (vtables).
usage: callers.py exe target_hex [...]
"""
import sys, pefile, struct, re
exe = sys.argv[1]
pe = pefile.PE(exe, fast_load=True)
data = open(exe, 'rb').read()
base = pe.OPTIONAL_HEADER.ImageBase
text = next(s for s in pe.sections if s.Name.startswith(b'.text'))
tb = data[text.PointerToRawData:text.PointerToRawData + text.SizeOfRawData]
va0 = text.VirtualAddress
tg = {int(a, 16) for a in sys.argv[2:]}
for m in re.finditer(b'[\xe8\xe9]', tb):
    i = m.start()
    if i + 5 > len(tb):
        break
    t = va0 + i + 5 + struct.unpack_from('<i', tb, i + 1)[0]
    if t in tg:
        print('%08x %s -> %08x' % (va0 + i, 'call' if tb[i] == 0xe8 else 'jmp ', t))
for t in tg:
    pat = struct.pack('<Q', base + t)
    for m in re.finditer(re.escape(pat), data):
        o = m.start()
        for s in pe.sections:
            if s.PointerToRawData <= o < s.PointerToRawData + s.SizeOfRawData:
                print('ptr to %08x at rva %08x (%s)' % (t, o - s.PointerToRawData + s.VirtualAddress, s.Name.rstrip(b'\0').decode()))
