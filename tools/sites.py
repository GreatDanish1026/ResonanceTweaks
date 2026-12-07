"""Show the few instructions before each RVA (a data breakpoint reports the next instruction).
usage: sites.py exe rva_hex...
"""
import sys, pefile, capstone, subprocess
exe = sys.argv[1]
pe = pefile.PE(exe, fast_load=True)
data = open(exe, 'rb').read()
text = next(s for s in pe.sections if s.Name.startswith(b'.text'))
def r2o(rva): return rva - text.VirtualAddress + text.PointerToRawData
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
# function starts from .pdata
pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY['IMAGE_DIRECTORY_ENTRY_EXCEPTION']])
funcs = sorted((e.struct.BeginAddress, e.struct.EndAddress) for e in pe.DIRECTORY_ENTRY_EXCEPTION)
import bisect
starts = [f[0] for f in funcs]
for a in sys.argv[2:]:
    rva = int(a, 16)
    k = bisect.bisect_right(starts, rva) - 1
    fs, fe = funcs[k]
    # decode from function start to find instruction boundaries
    lst = list(md.disasm(data[r2o(fs):r2o(rva) + 16], fs))
    idx = next((i for i, x in enumerate(lst) if x.address == rva), None)
    print('== %s  (func %08x-%08x)' % (a, fs, fe))
    if idx is None:
        print('   (boundary not found)'); continue
    for x in lst[max(0, idx - 4):idx + 2]:
        print('   %s%08x  %s %s' % ('>' if x.address == lst[idx - 1].address else ' ', x.address, x.mnemonic, x.op_str))
