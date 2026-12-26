# Instructions that use a memory address: memrefs.py <exe> <hexaddr> [<hexaddr>...]
import sys, re
sys.path.insert(0, __import__('os').path.join(__import__('os').path.dirname(__import__('os').path.abspath(__file__)), '..', '..', 'work', 'pylib'))
import pefile, capstone
pe = pefile.PE(sys.argv[1], fast_load=True); b = pe.OPTIONAL_HEADER.ImageBase
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32); md.skipdata = True
t = pe.sections[0]
want = [a.lower().replace('0x', '').lstrip('0') for a in sys.argv[2:]]
pat = re.compile(r'\[0x(' + '|'.join(want) + r')\]')
for ins in md.disasm(t.get_data(), b + t.VirtualAddress):
    if pat.search(ins.op_str): print(f'{ins.address:08x} {ins.mnemonic} {ins.op_str}')
