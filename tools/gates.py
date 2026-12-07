"""Read Resonance.exe's ENGINESETTINGS section gate bytes from the running game.
usage: gates.py
"""
import ctypes, ctypes.wintypes as wt, subprocess, sys

RVA_A = 0x3878298  # Texture .. Seatbelts
RVA_B = 0x3c6b460  # Deformable, ReflectionProbe, Displacement, MotionBlur, Procedural, Road/Sea, Glass
NAMES_A = ['Texture', 'DrawDistance', 'MassInstancing', 'Terrain', 'OffscreenTerrainPreCaching', 'ObjectsLoD',
           'Shadows', 'HeightFieldShadows', 'ContactShadows', 'Water', 'VolumetricClouds', 'VolumetricLights',
           'VolumetricFog', 'RaytracedShadows', 'LightShafts', 'SSR', 'SSAO', 'SSSSS', 'ParallaxMapping', 'Bloom',
           'DOF', 'PostProcess', 'Particles', 'WindShield', 'Buildings', 'Seatbelts']
NAMES_B = {0: 'Deformable', 3: 'ReflectionProbe', 4: 'DisplacementMapping', 5: 'MotionBlur', 6: 'Procedural',
           7: 'Traffic Road/Sea', 8: 'GlassCockpitsRefreshRate'}

k32 = ctypes.WinDLL('kernel32', use_last_error=True)
psapi = ctypes.WinDLL('psapi')
out = subprocess.check_output(['tasklist', '/fi', 'imagename eq Resonance.exe', '/fo', 'csv', '/nh'], text=True)
if 'Resonance.exe' not in out:
    sys.exit('game not running')
pid = int(out.split('","')[1])
h = k32.OpenProcess(0x0410, False, pid)
mods = (wt.HMODULE * 1024)()
need = wt.DWORD()
psapi.EnumProcessModulesEx(h, mods, ctypes.sizeof(mods), ctypes.byref(need), 3)
base = mods[0]

def read(rva, n):
    buf = (ctypes.c_ubyte * n)()
    got = ctypes.c_size_t()
    k32.ReadProcessMemory(h, ctypes.c_void_p(base + rva), buf, n, ctypes.byref(got))
    return bytes(buf)

a = read(RVA_A, 26)
b = read(RVA_B, 9)
print('base %x' % base)
for i, n in enumerate(NAMES_A):
    print('A %-28s %d' % (n, a[i]))
for i, n in NAMES_B.items():
    print('B %-28s %d' % (n, b[i]))
