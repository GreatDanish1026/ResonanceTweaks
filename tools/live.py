"""Read/write fields of the live settings struct (module RVA 0x3beed90) in the running game.
usage: live.py [off type value ...]    type: b=byte i=int32 f=float
"""
import ctypes, ctypes.wintypes as wt, struct, subprocess, sys

import os
S_RVA = int(os.environ.get("S_RVA", "3beed90"), 16)
k32 = ctypes.WinDLL('kernel32', use_last_error=True)
psapi = ctypes.WinDLL('psapi')
out = subprocess.check_output(['tasklist', '/fi', 'imagename eq Resonance.exe', '/fo', 'csv', '/nh'], text=True)
pid = int(out.split('","')[1])
h = k32.OpenProcess(0x0438, False, pid)
mods = (wt.HMODULE * 1)()
need = wt.DWORD()
psapi.EnumProcessModulesEx(h, mods, ctypes.sizeof(mods), ctypes.byref(need), 3)
S = mods[0] + S_RVA

def rd(off, n):
    b = ctypes.create_string_buffer(n)
    k32.ReadProcessMemory(h, ctypes.c_void_p(S + off), b, n, None)
    return b.raw

args = sys.argv[1:]
for j in range(0, len(args), 3):
    off, t, v = int(args[j], 16), args[j + 1], args[j + 2]
    b = struct.pack('<f', float(v)) if t == 'f' else struct.pack('<i', int(v)) if t == 'i' else bytes([int(v)])
    k32.WriteProcessMemory(h, ctypes.c_void_p(S + off), b, len(b), None)
d = rd(0, 0x14c)
print("rt shadows %d reflections %d rtgi %d +124 %d" % (d[0x80], d[0x81], d[0x82], d[0x124]))
f = lambda o: struct.unpack_from('<f', d, o)[0]
i = lambda o: struct.unpack_from('<i', d, o)[0]
print('S=%x DD %.2f %.2f %.2f %.2f | terr %.2f | slices %d size %d cull %.3f omni %.3f | contact %d q%d | fog %d q%d | ssr %d q%d | ssao %d full %d q%d | sss %d q%d | dof %d'
      % (S, f(0x8), f(0xc), f(0x10), f(0x14), f(0x20), i(0x38), i(0x3c), f(0x40), f(0x50), d[0x5c], i(0x60), d[0x78], i(0x7c),
         d[0x90], i(0x94), d[0x98], d[0x99], i(0x9c), d[0xa4], i(0xa8), d[0xb0]))
