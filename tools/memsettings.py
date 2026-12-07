"""Find/patch the Graphics settings struct in the running game.
usage: memsettings.py find
       memsettings.py set <addr_hex> <off_hex> <f|i|b> <value> [...more off type value]
Struct layout (from the ENGINESETTINGS reader, base = r12):
 +0x0c DD Lod f, +0x10 MI Lod f, +0x14 ? , ... +0x20 Terrain LoD f, +0x24 POMMaxDist f, +0x28 POMSub f,
 +0x38 MaxSliceCount i, +0x3c Shadow Size i, +0x40..0x4c DLight cull f, +0x50 Omni cull f,
 +0x78 VolFog en b, +0x7c VolFog q i, +0x98 SSAO en b, +0x99 SSAO fullres b, +0xa4 SSSSS en b, +0xa8 SSSSS q i
"""
import ctypes, ctypes.wintypes as wt, struct, subprocess, sys

k32 = ctypes.WinDLL('kernel32', use_last_error=True)

class MBI(ctypes.Structure):
    _fields_ = [('BaseAddress', ctypes.c_void_p), ('AllocationBase', ctypes.c_void_p), ('AllocationProtect', wt.DWORD),
                ('PartitionId', wt.WORD), ('RegionSize', ctypes.c_size_t), ('State', wt.DWORD), ('Protect', wt.DWORD), ('Type', wt.DWORD)]

out = subprocess.check_output(['tasklist', '/fi', 'imagename eq Resonance.exe', '/fo', 'csv', '/nh'], text=True)
pid = int(out.split('","')[1])
h = k32.OpenProcess(0x0438, False, pid)  # VM_READ|VM_WRITE|VM_OPERATION|QUERY_INFO

def read(addr, n):
    buf = ctypes.create_string_buffer(n)
    got = ctypes.c_size_t()
    if not k32.ReadProcessMemory(h, ctypes.c_void_p(addr), buf, n, ctypes.byref(got)):
        return None
    return buf.raw[:got.value]

def dump(addr):
    d = read(addr, 0x120)
    f = lambda o: struct.unpack_from('<f', d, o)[0]
    i = lambda o: struct.unpack_from('<i', d, o)[0]
    print('%x: DD %.3f %.3f %.3f | Terr %.3f POM %.1f/%.1f | slices %d size %d cull %.3f %.3f omni %.3f | fog %d q%d | ssao %d full %d | sss %d q%d'
          % (addr, f(0xc), f(0x10), f(0x14), f(0x20), f(0x24), f(0x28), i(0x38), i(0x3c), f(0x40), f(0x4c), f(0x50),
             d[0x78], i(0x7c), d[0x98], d[0x99], d[0xa4], i(0xa8)))

if sys.argv[1] == 'find':
    pat = struct.pack('<fff', 30.0, 7.5, 0.0)  # POMMaxDist, POMSub, then +0x2c
    pat2 = struct.pack('<ii', 4, 2048)
    addr = 0
    mbi = MBI()
    hits = []
    while k32.VirtualQueryEx(h, ctypes.c_void_p(addr), ctypes.byref(mbi), ctypes.sizeof(mbi)):
        base = mbi.BaseAddress or 0
        if mbi.State == 0x1000 and mbi.Protect in (0x04, 0x40) and mbi.RegionSize < 1 << 31:
            d = read(base, mbi.RegionSize)
            if d:
                p = d.find(struct.pack('<ff', 30.0, 7.5))
                while p != -1:
                    s = p - 0x24
                    if s >= 0 and d[s + 0x38:s + 0x40] == pat2:
                        hits.append(base + s)
                    p = d.find(struct.pack('<ff', 30.0, 7.5), p + 1)
        addr = base + mbi.RegionSize
    for a in hits:
        dump(a)
else:
    a = int(sys.argv[2], 16)
    args = sys.argv[3:]
    for j in range(0, len(args), 3):
        off, t, v = int(args[j], 16), args[j + 1], args[j + 2]
        b = struct.pack('<f', float(v)) if t == 'f' else struct.pack('<i', int(v)) if t == 'i' else bytes([int(v)])
        k32.WriteProcessMemory(h, ctypes.c_void_p(a + off), b, len(b), None)
    dump(a)
