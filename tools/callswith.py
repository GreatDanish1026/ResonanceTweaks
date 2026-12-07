"""For each instruction that loads &S (lea reg,[rip+S]), show the next call and its target.
usage: callswith.py exe xref_file S_rva_hex
"""
import sys, pefile, capstone, re
exe, xf, S = sys.argv[1], sys.argv[2], int(sys.argv[3], 16)
pe = pefile.PE(exe, fast_load=True)
data = open(exe, 'rb').read()
text = next(s for s in pe.sections if s.Name.startswith(b'.text'))
def r2o(rva): return rva - text.VirtualAddress + text.PointerToRawData
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
targets = {}
for line in open(xf):
    if 'lea' not in line or ('%08x' % S) not in line:
        continue
    a = int(line.split()[0], 16)
    reg = re.search(r'lea\s+(\w+),', line).group(1)
    o = r2o(a)
    for ins in md.disasm(data[o:o + 120], a):
        if ins.mnemonic == 'call':
            t = ins.op_str
            targets.setdefault(t, []).append((a, reg))
            print('%08x %-4s -> call %s' % (a, reg, t))
            break
        if ins.mnemonic in ('ret', 'jmp'):
            print('%08x %-4s -> %s %s' % (a, reg, ins.mnemonic, ins.op_str))
            break
print()
for t, l in sorted(targets.items(), key=lambda x: -len(x[1])):
    print(t, len(l), ' '.join('%08x' % a for a, _ in l))
