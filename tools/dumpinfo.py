"""Summarise a minidump: exception, faulting module+offset, and the crashing thread's stack
return addresses that fall inside loaded modules.
usage: dumpinfo.py file.dmp
"""
import sys, struct
from minidump.minidumpfile import MinidumpFile
mf = MinidumpFile.parse(sys.argv[1])
mods = [(m.baseaddress, m.baseaddress + m.size, m.name.split('\\')[-1]) for m in mf.modules.modules]
def where(a):
    for lo, hi, n in mods:
        if lo <= a < hi: return '%s+%x' % (n, a - lo)
    return None
exc = mf.exception.exception_records[0]
rec = exc.ExceptionRecord
print('exception %08x at %x (%s) params %s' % (int(getattr(rec.ExceptionCode, "value", rec.ExceptionCode)), rec.ExceptionAddress, where(rec.ExceptionAddress),
      [hex(p) for p in rec.ExceptionInformation[:rec.NumberParameters]]))
tid = exc.ThreadId
reader = mf.get_reader()
th = next(t for t in mf.threads.threads if t.ThreadId == tid)
ctx = th.ContextObject
rsp = ctx.Rsp
print('thread %d rip %x (%s) rsp %x' % (tid, ctx.Rip, where(ctx.Rip), rsp))
for r in ('Rax', 'Rbx', 'Rcx', 'Rdx', 'Rsi', 'Rdi', 'R8', 'R9'):
    print('  %s %x' % (r, getattr(ctx, r)))
try:
    data = reader.read(rsp, 0x800)
    for i in range(0, len(data) - 7, 8):
        q, = struct.unpack_from('<Q', data, i)
        w = where(q)
        if w: print('  [rsp+%03x] %s' % (i, w))
except Exception as e:
    print('stack read failed', e)
