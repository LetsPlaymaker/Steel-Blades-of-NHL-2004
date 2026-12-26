# Code references to the strings matching a pattern: xref.py <exe> <regex>
import sys, re, struct
sys.path.insert(0, __import__('os').path.join(__import__('os').path.dirname(__import__('os').path.abspath(__file__)), '..', '..', 'work', 'pylib'))
import pefile
pe = pefile.PE(sys.argv[1], fast_load=True); b = pe.OPTIONAL_HEADER.ImageBase
d = open(sys.argv[1], 'rb').read()
text = next(s for s in pe.sections if s.Name.startswith(b'.text'))
code = text.get_data(); cva = b + text.VirtualAddress
for m in re.finditer(sys.argv[2].encode(), d):
    s = d.rfind(b'\0', 0, m.start()) + 1
    va = pe.get_rva_from_offset(s) + b
    refs = [cva + i - 1 for i in [k.start() for k in re.finditer(re.escape(struct.pack('<I', va)), code)]]
    print(f'{va:#x} {d[s:d.find(b"\0", s)][:60]!r} refs {[hex(r) for r in refs[:12]]}')
