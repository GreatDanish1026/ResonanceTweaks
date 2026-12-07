"""Writes THIRD_PARTY_NOTICES.txt from the licence files under third_party/.
usage: notices.py project_root
"""
import sys, os
root = sys.argv[1]
def read(p):
    with open(os.path.join(root, p), encoding='utf-8-sig', errors='replace') as f:
        return f.read().strip().replace('\r\n', '\n')
bar = '-' * 76
parts = [
    ('MinHook (compiled into ResonanceTweaks.asi)', 'https://github.com/TsudaKageyu/minhook',
     'third_party/minhook/LICENSE.txt'),
    ('NVIDIA Streamline: sl.dlss_d.dll 2.11.1 (redistributed unmodified)',
     'https://github.com/NVIDIA-RTX/Streamline', 'third_party/nvidia/streamline.license.txt'),
    ('NVIDIA DLSS: nvngx_dlssd.dll 310.9.16 (redistributed unmodified)',
     'https://github.com/NVIDIA/DLSS', 'third_party/nvidia/nvngx_dlss.license.txt'),
]
out = ['Third-party notices', '===================', '',
       'ResonanceTweaks contains or is distributed with the following third-party software.', '']
for title, url, lic in parts:
    out += [bar, title, url, bar, read(lic), '', '']
with open(os.path.join(root, 'THIRD_PARTY_NOTICES.txt'), 'w', encoding='utf-8', newline='\r\n') as f:
    f.write('\n'.join(out))
print('wrote THIRD_PARTY_NOTICES.txt')
