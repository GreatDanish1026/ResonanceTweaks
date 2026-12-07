"""Find instructions with rip-relative operands that land in [lo, hi) RVAs.
usage: xrefrange.py exe lo_hex hi_hex [lo hi ...]
Scans for ModRM bytes with mod=00 rm=101 (rip+disp32), then confirms with capstone.
"""
import sys, pefile, capstone, re, struct

exe = sys.argv[1]
ranges = [(int(sys.argv[i], 16), int(sys.argv[i + 1], 16)) for i in range(2, len(sys.argv), 2)]
lo_all = min(r[0] for r in ranges) - 16
hi_all = max(r[1] for r in ranges) + 16
pe = pefile.PE(exe, fast_load=True)
data = open(exe, 'rb').read()
text = next(s for s in pe.sections if s.Name.startswith(b'.text'))
tb = data[text.PointerToRawData:text.PointerToRawData + text.SizeOfRawData]
va0 = text.VirtualAddress
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
modrm = re.compile(b'[\x05\x0d\x15\x1d\x25\x2d\x35\x3d]')
seen = set()
unpack = struct.unpack_from
for m in modrm.finditer(tb):
    i = m.start() + 1  # disp32 start
    if i + 4 > len(tb):
        break
    d = unpack('<i', tb, i)[0]
    approx = va0 + i + 4 + d
    if not (lo_all <= approx < hi_all + 8):
        continue
    for back in range(1, 6):  # opcode bytes before modrm (prefix/rex/0f/opcode)
        start = m.start() - back
        if start < 0:
            continue
        if start > 0 and 0x40 <= tb[start - 1] <= 0x4f and back < 5:
            continue  # REX byte before: the instruction starts earlier
        ins = next(md.disasm(tb[start:start + 16], va0 + start), None)
        if not ins or ins.address in seen:
            continue
        mm = re.search(r'\[rip ([+-]) 0x([0-9a-f]+)\]', ins.op_str)
        if not mm or ins.size < back + 5:
            continue
        t = ins.address + ins.size + int(mm.group(2), 16) * (1 if mm.group(1) == '+' else -1)
        for lo, hi in ranges:
            if lo <= t < hi:
                seen.add(ins.address)
                print('%08x  %-6s %-50s ; %08x (+0x%x)' % (ins.address, ins.mnemonic, ins.op_str, t, t - lo))
        break
