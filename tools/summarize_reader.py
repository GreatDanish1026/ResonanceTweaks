"""Condense the ENGINESETTINGS reader disassembly: sections, gate bytes, keys, clamps, stores.
usage: summarize_reader.py dis.txt
"""
import sys, re
for line in open(sys.argv[1], encoding='utf-8'):
    line = line.rstrip()
    if '"' in line and ('lea' in line):
        s = re.search(r'"(.*)"', line).group(1)
        if s.startswith('{') or re.match(r'^[A-Z][A-Za-z0-9]+$', s):
            print(line[:8], 'STR', s)
            continue
    if re.search(r'cmp\s+byte ptr \[rip', line):
        print(line[:8], 'GATE', line.split(';')[-1].strip())
    elif re.search(r'\bcmp\s+eax, (0x[0-9a-f]+|\d+)$', line) or re.search(r'comiss|minss|maxss', line):
        print(line[:8], 'CLAMP', line[10:])
    elif re.search(r'mov(ss)?\s+(byte |dword )?(ptr )?\[r12 \+ 0x[0-9a-f]+\], ', line) and 'r12 + 0x' in line:
        print(line[:8], 'STORE', line[10:])
    elif re.search(r'movss\s+xmm\d, dword ptr \[rip', line):
        print(line[:8], 'FCONST', line[10:])
