# Linear sweep over a range: function starts (after int3/ret padding) with the this-offsets they write.
import sys, re
sys.path.insert(0, __import__('os').path.join(__import__('os').path.dirname(__import__('os').path.abspath(__file__)), '..', '..', 'work', 'pylib'))
import pefile, capstone
pe = pefile.PE(sys.argv[1], fast_load=True); b = pe.OPTIONAL_HEADER.ImageBase
lo, hi = int(sys.argv[2], 16), int(sys.argv[3], 16)
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32); md.skipdata = True
cur = None; writes = set(); calls = []; prev = 'int3'
def flush():
    if cur: print(f'{cur:08x} writes {sorted(writes)[:60]} calls {calls[:6]}')
for ins in md.disasm(pe.get_data(lo - b, hi - lo), lo):
    if prev in ('int3', 'ret') and ins.mnemonic not in ('int3', 'nop'):
        if prev == 'int3' or ins.address % 16 == 0:
            flush(); cur = ins.address; writes = set(); calls = []
    m = re.match(r'(?:dword ptr|byte ptr|word ptr) \[(e[a-z]{2}) \+ (0x[0-9a-f]+)\], ', ins.op_str)
    if m and ins.mnemonic in ('mov', 'fstp'): writes.add(m.group(1) + '+' + m.group(2))
    if ins.mnemonic == 'fstp' and (mm := re.match(r'dword ptr \[(e[a-z]{2}) \+ (0x[0-9a-f]+)\]', ins.op_str)): writes.add(mm.group(1) + '+' + mm.group(2))
    if ins.mnemonic == 'call': calls.append(ins.op_str)
    prev = ins.mnemonic
flush()
