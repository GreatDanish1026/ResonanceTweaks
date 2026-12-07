"""Write a qword at a module RVA in the running game. usage: wq.py rva_hex value_hex"""
import ctypes, ctypes.wintypes as wt, struct, subprocess, sys
k32 = ctypes.WinDLL('kernel32'); psapi = ctypes.WinDLL('psapi')
out = subprocess.check_output(['tasklist', '/fi', 'imagename eq Resonance.exe', '/fo', 'csv', '/nh'], text=True)
h = k32.OpenProcess(0x0438, False, int(out.split('","')[1]))
mods = (wt.HMODULE * 1)(); need = wt.DWORD()
psapi.EnumProcessModulesEx(h, mods, ctypes.sizeof(mods), ctypes.byref(need), 3)
a = mods[0] + int(sys.argv[1], 16)
k32.WriteProcessMemory(h, ctypes.c_void_p(a), struct.pack('<Q', int(sys.argv[2], 16)), 8, None)
b = ctypes.create_string_buffer(8)
k32.ReadProcessMemory(h, ctypes.c_void_p(a), b, 8, None)
print(sys.argv[1], '%016x' % struct.unpack('<Q', b.raw)[0])
