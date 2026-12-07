"""Dump (or write) 32-bit values at module+rva in the running game, as float and int.
usage: memf.py rva_hex count            (dump count dwords)
       memf.py rva_hex f|i value        (write one float or int)
"""
import ctypes, ctypes.wintypes as wt, struct, subprocess, sys
k32 = ctypes.WinDLL('kernel32'); psapi = ctypes.WinDLL('psapi')
out = subprocess.check_output(['tasklist', '/fi', 'imagename eq Resonance.exe', '/fo', 'csv', '/nh'], text=True)
h = k32.OpenProcess(0x0438, False, int(out.split('","')[1]))
mods = (wt.HMODULE * 1)(); need = wt.DWORD()
psapi.EnumProcessModulesEx(h, mods, ctypes.sizeof(mods), ctypes.byref(need), 3)
addr = mods[0] + int(sys.argv[1], 16)
if len(sys.argv) > 3:
    v = struct.pack('<f', float(sys.argv[3])) if sys.argv[2] == 'f' else struct.pack('<i', int(sys.argv[3]))
    k32.WriteProcessMemory(h, ctypes.c_void_p(addr), v, 4, None)
n = int(sys.argv[2]) if len(sys.argv) == 3 else 1
b = ctypes.create_string_buffer(4 * n)
k32.ReadProcessMemory(h, ctypes.c_void_p(addr), b, 4 * n, None)
for i in range(n):
    f, = struct.unpack_from('<f', b.raw, 4 * i); d, = struct.unpack_from('<i', b.raw, 4 * i)
    print('+%04x  %-12g %d' % (int(sys.argv[1], 16) + 4 * i - 0x39b08f0, f, d))
