"""Linear Thumb-2 disassembly of a dumped segment + call graph helpers."""
import capstone, collections
from capstone import arm

class Dis:
    def __init__(self, data, base, stubs=None):
        self.d, self.base = data, base
        self.stubs = stubs or {}          # offset -> name
        md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_THUMB); md.detail = True
        self.ins = {}                     # offset -> insn
        off = 0
        while off < len(data) - 2:
            got = False
            for i in md.disasm(data[off:off + 0x4000], base + off):
                self.ins[i.address - base] = i
                off = i.address - base + i.size
                got = True
            if not got or off < len(data) - 2 and (off not in self.ins):
                off += 2
        self.calls = collections.defaultdict(list)   # target off -> [caller insn off]
        for o, i in self.ins.items():
            if i.mnemonic in ("bl", "blx") and i.operands and i.operands[0].type == arm.ARM_OP_IMM:
                self.calls[i.operands[0].imm - base].append(o)
    def func_start(self, off):
        """walk back to the nearest push {...lr}"""
        o = off
        while o > 0:
            i = self.ins.get(o)
            if i and i.mnemonic in ("push", "push.w", "stmdb") and "lr" in i.op_str:
                return o
            o -= 2
        return 0
    def name(self, off):
        return self.stubs.get(off, f"sub_{off:x}")
    def listing(self, start, end):
        out = []
        o = start
        while o < end:
            i = self.ins.get(o)
            if not i:
                o += 2; continue
            s = f"{o:6x}: {i.mnemonic:8} {i.op_str}"
            if i.mnemonic in ("bl", "blx") and i.operands and i.operands[0].type == arm.ARM_OP_IMM:
                s += f"    ; {self.name(i.operands[0].imm - self.base)}"
            out.append(s); o += i.size
        return "\n".join(out)
