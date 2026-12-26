# Direct call sites (E8 rel32) of functions: callers.py <exe> <addr> [addr...]
import sys, struct
sys.path.insert(0, __import__('os').path.join(__import__('os').path.dirname(__import__('os').path.abspath(__file__)), '..', '..', 'work', 'pylib'))
import pefile
pe = pefile.PE(sys.argv[1], fast_load=True); b = pe.OPTIONAL_HEADER.ImageBase
t = next(s for s in pe.sections if s.Name.startswith(b'.text')); c = t.get_data(); cva = b + t.VirtualAddress
for a in sys.argv[2:]:
    tgt = int(a, 16)
    r = [hex(cva + i) for i in range(len(c) - 5) if c[i] == 0xE8 and (cva + i + 5 + struct.unpack_from('<i', c, i + 1)[0]) & 0xFFFFFFFF == tgt]
    print(a, r)
