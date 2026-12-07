"""Read floats from Resonance.exe at RVAs.
usage: rdf.py exe rva_hex...
"""
import sys, struct, pefile
pe = pefile.PE(sys.argv[1], fast_load=True)
for a in sys.argv[2:]:
    rva = int(a, 16)
    print('%08x  %g' % (rva, struct.unpack('<f', pe.get_data(rva, 4))[0]))
