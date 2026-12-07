"""Find instructions with a memory operand [reg + disp] for given displacements.
usage: dispscan.py exe disp_hex[,disp...]
"""
import sys, pefile, capstone, struct, re
from capstone import x86
exe = sys.argv[1]
disps = {int(x, 16) for x in sys.argv[2].split(',')}
pe = pefile.PE(exe, fast_load=True)
data = open(exe, 'rb').read()
text = next(s for s in pe.sections if s.Name.startswith(b'.text'))
tb = data[text.PointerToRawData:text.PointerToRawData + text.SizeOfRawData]
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
md.detail = True
seen = set()
for d in disps:
    pat = re.escape(struct.pack('<i', d))
    for m in re.finditer(pat, tb):
        # try instruction starts up to 9 bytes before the displacement
        # prefer a start with a REX prefix (else "lea ecx" hides "lea rcx, [r15+...]")
        order = sorted(range(2, 10), key=lambda b: (0 if m.start() - b >= 0 and 0x40 <= tb[m.start() - b] <= 0x4f else 1, b))
        for back in order:
            st = m.start() - back
            if st < 0 or st in seen: continue
            ins = next(md.disasm(tb[st:st + 16], text.VirtualAddress + st), None)
            if not ins or ins.size < back + 4: continue
            ok = any(op.type == x86.X86_OP_MEM and op.mem.disp == d and op.mem.base not in (0, x86.X86_REG_RIP)
                     for op in ins.operands)
            if ok and st + ins.size >= m.start() + 4:
                seen.add(st)
                print('%08x  %s %s' % (ins.address, ins.mnemonic, ins.op_str))
                break
