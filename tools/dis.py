"""Disassemble Resonance.exe at an RVA, annotating rip-relative string refs.
usage: dis.py exe start_rva_hex count_bytes_hex
"""
import sys, pefile, capstone, re

exe = sys.argv[1]
start = int(sys.argv[2], 16)
size = int(sys.argv[3], 16)
pe = pefile.PE(exe, fast_load=True)
data = open(exe, 'rb').read()
base = pe.OPTIONAL_HEADER.ImageBase

def rva2off(rva):
    for s in pe.sections:
        if s.VirtualAddress <= rva < s.VirtualAddress + max(s.Misc_VirtualSize, s.SizeOfRawData):
            return rva - s.VirtualAddress + s.PointerToRawData
    return None

def cstr(rva):
    o = rva2off(rva)
    if o is None or o >= len(data):
        return None
    m = re.match(rb'[\x20-\x7e\t\n]{2,80}', data[o:o + 80])
    if m and data[o + len(m.group())] == 0:
        return m.group().decode()
    return None

md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
md.detail = False
o = rva2off(start)
for ins in md.disasm(data[o:o + size], start):
    note = ''
    m = re.search(r'\[rip ([+-]) 0x([0-9a-f]+)\]', ins.op_str)
    if m:
        d = int(m.group(2), 16) * (1 if m.group(1) == '+' else -1)
        tgt = ins.address + ins.size + d
        s = cstr(tgt)
        note = '  ; %08x' % tgt + ('  "%s"' % s if s else '')
    elif ins.mnemonic in ('call', 'jmp') and ins.op_str.startswith('0x'):
        note = ''
    print('%08x  %-7s %s%s' % (ins.address, ins.mnemonic, ins.op_str, note))
