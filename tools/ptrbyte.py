"""Read (and optionally write) a byte at [module+ptr_rva] + off in the running game.
usage: ptrbyte.py ptr_rva_hex off_hex [value]
"""
import ctypes, ctypes.wintypes as wt, struct, subprocess, sys
k32 = ctypes.WinDLL('kernel32'); psapi = ctypes.WinDLL('psapi')
out = subprocess.check_output(['tasklist', '/fi', 'imagename eq Resonance.exe', '/fo', 'csv', '/nh'], text=True)
h = k32.OpenProcess(0x0438, False, int(out.split('","')[1]))
mods = (wt.HMODULE * 1)(); need = wt.DWORD()
psapi.EnumProcessModulesEx(h, mods, ctypes.sizeof(mods), ctypes.byref(need), 3)
b = ctypes.create_string_buffer(8)
k32.ReadProcessMemory(h, ctypes.c_void_p(mods[0] + int(sys.argv[1], 16)), b, 8, None)
obj = struct.unpack('<Q', b.raw)[0]
addr = obj + int(sys.argv[2], 16)
k32.ReadProcessMemory(h, ctypes.c_void_p(addr), b, 1, None)
print('obj %016x  byte at %x = %d' % (obj, addr, b.raw[0]))
if len(sys.argv) > 3:
    v = bytes([int(sys.argv[3])])
    k32.WriteProcessMemory(h, ctypes.c_void_p(addr), v, 1, None)
    k32.ReadProcessMemory(h, ctypes.c_void_p(addr), b, 1, None)
    print('now %d' % b.raw[0])
