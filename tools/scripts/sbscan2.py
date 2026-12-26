import sys
sys.path.insert(0, __import__('os').path.join(__import__('os').path.dirname(__import__('os').path.abspath(__file__)), '..', '..', 'work', 'pylib'))
import pefile, capstone
pe = pefile.PE(sys.argv[1], fast_load=True)
base = pe.OPTIONAL_HEADER.ImageBase
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
md.skipdata = True
want = sys.argv[2:]
for sec in pe.sections:
    if not sec.Characteristics & 0x20000000: continue
    data = sec.get_data(); va = base + sec.VirtualAddress
    for ins in md.disasm(data, va):
        s = f'{ins.mnemonic} {ins.op_str}'
        if any(w in s for w in want):
            print(f'{ins.address:08x} {s}')
