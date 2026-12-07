"""Hex bytes at RVAs. usage: bytes.py exe rva_hex:len_hex ..."""
import sys, pefile
pe = pefile.PE(sys.argv[1], fast_load=True)
data = open(sys.argv[1], 'rb').read()
for a in sys.argv[2:]:
    rva, n = (int(x, 16) for x in a.split(':'))
    off = pe.get_offset_from_rva(rva)
    print('%08x  %s' % (rva, data[off:off + n].hex(' ')))
