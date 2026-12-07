"""Poll the game's settings during startup: entry index, live and entry shadow size / AO quality /
volumetric fog, every 0.25 s, printing only changes. Start it before launching the game.
usage: startpoll.py seconds
"""
import ctypes, ctypes.wintypes as wt, struct, subprocess, sys, time
k32 = ctypes.WinDLL('kernel32'); psapi = ctypes.WinDLL('psapi')
end = time.time() + float(sys.argv[1])
h = None
while time.time() < end and not h:
    out = subprocess.check_output(['tasklist', '/fi', 'imagename eq Resonance.exe', '/fo', 'csv', '/nh'], text=True)
    if '","' in out:
        h = k32.OpenProcess(0x0410, False, int(out.split('","')[1]))
    else:
        time.sleep(0.2)
t0 = time.time()
mods = (wt.HMODULE * 1)(); need = wt.DWORD()
while not psapi.EnumProcessModulesEx(h, mods, ctypes.sizeof(mods), ctypes.byref(need), 3) or not mods[0]:
    time.sleep(0.1)
base = mods[0]
def rd(addr, n):
    b = ctypes.create_string_buffer(n)
    return b.raw if k32.ReadProcessMemory(h, ctypes.c_void_p(addr), b, n, None) else None
last = None
while time.time() < end:
    m = rd(base + 0x39b08f0 + 0x4a0, 4)
    S = rd(base + 0x3beed90, 0x14c)
    if m and S:
        idx, = struct.unpack('<I', m)
        E = rd(base + 0x39b08f0 + 0x4a4 + idx * 0x14c, 0x14c) if idx < 27 else None
        def f(B):
            if not B: return '-'
            return 'dd %.2f size %d aoq %d fog %d' % (struct.unpack_from('<f', B, 8)[0], struct.unpack_from('<i', B, 0x3c)[0],
                                                     struct.unpack_from('<i', B, 0x9c)[0], B[0x78])
        cur = 'idx %d | live %s | entry %s' % (idx, f(S), f(E))
        if cur != last:
            print('%6.2f  %s' % (time.time() - t0, cur), flush=True)
            last = cur
    time.sleep(0.25)
