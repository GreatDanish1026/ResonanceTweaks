"""Read qwords at module RVAs in the running game. usage: rq.py rva_hex [...]"""
import ctypes, ctypes.wintypes as wt, struct, subprocess, sys
k32 = ctypes.WinDLL('kernel32'); psapi = ctypes.WinDLL('psapi')
out = subprocess.check_output(['tasklist', '/fi', 'imagename eq Resonance.exe', '/fo', 'csv', '/nh'], text=True)
h = k32.OpenProcess(0x0410, False, int(out.split('","')[1]))
mods = (wt.HMODULE * 1)(); need = wt.DWORD()
psapi.EnumProcessModulesEx(h, mods, ctypes.sizeof(mods), ctypes.byref(need), 3)
for a in sys.argv[1:]:
    b = ctypes.create_string_buffer(8)
    k32.ReadProcessMemory(h, ctypes.c_void_p(mods[0] + int(a, 16)), b, 8, None)
    print(a, '%016x' % struct.unpack('<Q', b.raw)[0])
