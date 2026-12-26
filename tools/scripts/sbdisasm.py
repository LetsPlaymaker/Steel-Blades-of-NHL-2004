import sys
sys.path.insert(0, __import__('os').path.join(__import__('os').path.dirname(__import__('os').path.abspath(__file__)), '..', '..', 'work', 'pylib'))
import pefile, capstone
pe = pefile.PE(sys.argv[1], fast_load=True)
base = pe.OPTIONAL_HEADER.ImageBase
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
def read(va, n):
    return pe.get_data(va - base, n)
for spec in sys.argv[2:]:
    a, before, after = [int(x, 16) if i == 0 else int(x, 0) for i, x in enumerate(spec.split(':'))]
    start = a - before
    print(f'--- {a:#x}')
    for ins in md.disasm(read(start, before + after), start):
        mark = '>>' if ins.address == a else '  '
        print(f'{mark} {ins.address:08x} {ins.mnemonic} {ins.op_str}')
