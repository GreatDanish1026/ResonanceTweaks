"""Scan the running game's module image for qwords pointing into [base+lo, base+hi).
usage: ptrscan.py lo_rva_hex hi_rva_hex
"""
import ctypes, ctypes.wintypes as wt, struct, subprocess, sys
k32 = ctypes.WinDLL('kernel32', use_last_error=True)
psapi = ctypes.WinDLL('psapi')
out = subprocess.check_output(['tasklist', '/fi', 'imagename eq Resonance.exe', '/fo', 'csv', '/nh'], text=True)
pid = int(out.split('","')[1])
h = k32.OpenProcess(0x0410, False, pid)
mods = (wt.HMODULE * 1)()
need = wt.DWORD()
psapi.EnumProcessModulesEx(h, mods, ctypes.sizeof(mods), ctypes.byref(need), 3)
base = mods[0]
lo, hi = base + int(sys.argv[1], 16), base + int(sys.argv[2], 16)
start, size = 0x2a00000, 0x1400000  # .rdata/.data region of the image
step = 0x100000
for a in range(base + start, base + start + size, step):
    b = ctypes.create_string_buffer(step)
    got = ctypes.c_size_t()
    if not k32.ReadProcessMemory(h, ctypes.c_void_p(a), b, step, ctypes.byref(got)):
        continue
    raw = b.raw[:got.value]
    for i in range(0, len(raw) - 8, 8):
        v = struct.unpack_from('<Q', raw, i)[0]
        if lo <= v < hi:
            print('rva %08x -> +0x%x' % (a - base + i, v - lo))
