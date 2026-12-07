"""One-off: shift option page numbers in src/main.cpp by +1 (a new page 0 goes first).
usage: shiftpages.py main.cpp
"""
import re, sys
p = sys.argv[1]
s = open(p, encoding='utf-8').read()
n0 = len(re.findall(r'(AddToggle|AddQuality)\((\d),|Option o\{(\d),', s))
s = re.sub(r'(AddToggle|AddQuality)\((\d),', lambda m: '%s(%d,' % (m.group(1), int(m.group(2)) + 1), s)
s = re.sub(r'Option o\{(\d),', lambda m: 'Option o{%d,' % (int(m.group(1)) + 1), s)
open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('shifted', n0)
