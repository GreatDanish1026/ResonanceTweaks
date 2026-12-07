"""Find code that reads given fields of the settings struct, directly after lea reg,[rip+S]
or inside functions called with rcx=&S.
usage: fieldreads.py exe xref_file S_rva_hex[,S2...] field_hex[,field...]
"""
import sys, pefile, capstone, re
from capstone import x86

exe, xf = sys.argv[1], sys.argv[2]
Ss = {int(x, 16) for x in sys.argv[3].split(',')}
fields = {int(x, 16) for x in sys.argv[4].split(',')}
pe = pefile.PE(exe, fast_load=True)
data = open(exe, 'rb').read()
text = next(s for s in pe.sections if s.Name.startswith(b'.text'))
def r2o(rva): return rva - text.VirtualAddress + text.PointerToRawData
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
md.detail = True

def insns(rva, n):
    out = []
    for i in md.disasm(data[r2o(rva):r2o(rva) + n * 8], rva):
        out.append(i)
        if len(out) >= n: break
    return out

def reads(i, regs):
    hits = []
    for op in i.operands:
        if op.type == x86.X86_OP_MEM and op.mem.base in regs and op.mem.index == 0 and op.mem.disp in fields:
            hits.append(op.mem.disp)
    return hits

seen_funcs = set()
def scan_func(fn, depth):
    if fn in seen_funcs or depth > 1: return
    seen_funcs.add(fn)
    regs = {x86.X86_REG_RCX}
    for i in insns(fn, 400):
        h = reads(i, regs)
        if h:
            print('    func %08x: %08x  %s %s' % (fn, i.address, i.mnemonic, i.op_str))
        # track simple moves of rcx into other regs
        if i.mnemonic == 'mov' and len(i.operands) == 2 and i.operands[0].type == x86.X86_OP_REG and i.operands[1].type == x86.X86_OP_REG and i.operands[1].reg in regs:
            regs.add(i.operands[0].reg)
        if i.mnemonic in ('ret', 'int3'): break

for line in open(xf):
    m = re.match(r'([0-9a-f]{8})\s+lea\s+(\w+), \[rip', line)
    if not m: continue
    at = int(m.group(1), 16)
    lst = insns(at, 40)
    if not lst: continue
    reg = lst[0].operands[0].reg
    regs = {reg}
    for i in lst[1:]:
        h = reads(i, regs)
        if h:
            print('%08x: %08x  %s %s' % (at, i.address, i.mnemonic, i.op_str))
        if i.mnemonic == 'call' and i.operands[0].type == x86.X86_OP_IMM and reg == x86.X86_REG_RCX:
            scan_func(i.operands[0].imm, 0)
            break
        if i.mnemonic == 'mov' and i.operands[0].type == x86.X86_OP_REG and i.operands[0].reg in regs and i.operands[0].reg != reg:
            pass
        if i.mnemonic in ('ret', 'jmp'): break
