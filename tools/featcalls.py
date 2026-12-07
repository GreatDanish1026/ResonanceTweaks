"""Count calls to IsFeatureEnabled (RVA 0x1ac7f10) per feature bit, with call sites.
usage: featcalls.py exe
Looks for a 64-bit immediate load (mov r64, imm64) of the bit within 0x40 bytes before
a call rel32 to the function.
"""
import sys, struct, pefile, collections
exe = sys.argv[1]
FN = 0x1ac7f10
pe = pefile.PE(exe, fast_load=True)
data = open(exe, 'rb').read()
text = next(s for s in pe.sections if s.Name.startswith(b'.text'))
base, raw = text.VirtualAddress, text.PointerToRawData
code = data[raw:raw + text.SizeOfRawData]
bits = {0x10000000000: 'rt shadows', 0x20000000000: 'rt reflections',
        0x40000000000: 'photon rtgi', 0x80000000000: '+0x124'}
hits = collections.defaultdict(list)
calls = 0
i = code.find(b'\xe8')
while i != -1 and i + 5 <= len(code):
    rel = struct.unpack_from('<i', code, i + 1)[0]
    if base + i + 5 + rel == FN:
        calls += 1
        win = code[max(0, i - 0x40):i]
        for b, name in bits.items():
            if struct.pack('<Q', b) in win:
                hits[name].append(base + i)
    i = code.find(b'\xe8', i + 1)
print('calls to IsFeatureEnabled:', calls)
for name in bits.values():
    print('%-15s %d  %s' % (name, len(hits[name]), ' '.join('%x' % r for r in hits[name][:12])))
