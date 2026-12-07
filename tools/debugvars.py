"""List debug-menu variables (static initialisers that copy a "Renderer Config/..." name inline).
For each name matching the regex: the variable object RVA and the dword/float initialisers
written to it after registration.
usage: debugvars.py exe name_regex
"""
import sys, re, pefile, capstone
exe, pat = sys.argv[1], re.compile(sys.argv[2])
pe = pefile.PE(exe, fast_load=True)
data = open(exe, 'rb').read()
text = next(s for s in pe.sections if s.Name.startswith(b'.text'))
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64); md.detail = False

def cstr(rva):
    b = pe.get_data(rva, 200)
    return b.split(b'\0')[0].decode('latin1')

# names
names = {}
for m in re.finditer(rb'Renderer Config/[\x20-\x7e]+?\x00', data):
    s = m.group()[:-1].decode()
    if pat.search(s):
        off = m.start()
        for sec in pe.sections:
            if sec.PointerToRawData <= off < sec.PointerToRawData + sec.SizeOfRawData:
                names[off - sec.PointerToRawData + sec.VirtualAddress] = s

seen = {}
code = data[text.PointerToRawData:text.PointerToRawData + text.SizeOfRawData]
base = text.VirtualAddress
# movups xmm, [rip+disp] = 0F 10 /r with modrm mod=00 rm=101 (possibly REX)
for i in range(len(code) - 8):
    if code[i] == 0x0F and code[i + 1] == 0x10 and (code[i + 2] & 0xC7) == 0x05:
        disp = int.from_bytes(code[i + 3:i + 7], 'little', signed=True)
        tgt = base + i + 7 + disp
        if tgt in names:
            start = base + i
            # walk forward ~0x140 bytes
            buf = code[i:i + 0x160]
            obj = None; inits = []
            for ins in md.disasm(buf, start):
                s = ins.op_str
                m2 = re.match(r'rcx, \[rip \+ (0x[0-9a-f]+)\]', s)
                if m2 and ins.mnemonic == 'lea':
                    t = ins.address + ins.size + int(m2.group(1), 16)
                    if t > 0x3000000: obj = obj or t
                m3 = re.match(r'(dword|byte) ptr \[rip \+ (0x[0-9a-f]+)\], (0x[0-9a-f]+|\d+)$', s)
                if ins.mnemonic == 'mov' and m3 and obj:
                    t = ins.address + ins.size + int(m3.group(2), 16)
                    if 0 <= t - obj < 0x400: inits.append('+%x=%s' % (t - obj, m3.group(3)))
                if ins.mnemonic in ('ret', 'jmp') and obj: break
            key = (names[tgt], obj or 0, ' '.join(inits))
            seen[key] = seen.get(key, 0) + 1
for (n, o, ini), c in sorted(seen.items()):
    print('%-58s obj %08x x%-3d %s' % (n, o, c, ini))
