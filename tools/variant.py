"""Write ENGINESETTINGS = original + one set of key changes.
usage: variant.py orig out Section.Key=value [...]
"""
import sys
orig, out, *changes = sys.argv[1:]
want = {}
for c in changes:
    k, v = c.split('=')
    sec, key = k.split('.')
    want[(sec, key)] = v
lines = open(orig, encoding='utf-8', newline='').read().split('\n')
sec = None
done = set()
for i, l in enumerate(lines):
    s = l.strip()
    if s.startswith('{'):
        sec = s[1:]
    parts = s.split(' ', 1)
    if (sec, parts[0]) in want and len(parts) == 2:
        ind = l[:len(l) - len(l.lstrip())]
        lines[i] = '%s%s %s' % (ind, parts[0], want[(sec, parts[0])])
        done.add((sec, parts[0]))
missing = set(want) - done
if missing:
    sys.exit('not found: %s' % missing)
open(out, 'w', encoding='utf-8', newline='').write('\n'.join(lines))
print('wrote', out, sorted(done))
