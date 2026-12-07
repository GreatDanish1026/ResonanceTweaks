"""Read (or set) the value byte (+0x33c) of debug variables in the running game.
usage: dvlive.py obj_rva_hex[=0|1] ...
"""
import ctypes, ctypes.wintypes as wt, subprocess, sys
k32 = ctypes.WinDLL('kernel32'); psapi = ctypes.WinDLL('psapi')
out = subprocess.check_output(['tasklist', '/fi', 'imagename eq Resonance.exe', '/fo', 'csv', '/nh'], text=True)
h = k32.OpenProcess(0x0438, False, int(out.split('","')[1]))
mods = (wt.HMODULE * 1)(); need = wt.DWORD()
psapi.EnumProcessModulesEx(h, mods, ctypes.sizeof(mods), ctypes.byref(need), 3)
for a in sys.argv[1:]:
    rva, _, v = a.partition('=')
    addr = mods[0] + int(rva, 16) + 0x33c
    if v:
        k32.WriteProcessMemory(h, ctypes.c_void_p(addr), bytes([int(v)]), 1, None)
    b = ctypes.create_string_buffer(4)
    k32.ReadProcessMemory(h, ctypes.c_void_p(addr), b, 4, None)
    print('%s  %s' % (rva, b.raw.hex(' ')))
