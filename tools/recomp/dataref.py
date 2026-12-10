"""Code that refers to data addresses: lis/addi (or ori, or a load/store offset) pairs and r13/r2
small-data accesses, per function.

Usage: python -I dataref.py <addr>[+<bytes>] [...]   (a hit anywhere in [addr, addr+bytes), default 1)
"""
import bisect
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dol import Dol
from ppc import decode

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
R13, R2 = 0x802E2DC0, 0x802E5420
MEM_OPS = {'lwz', 'lwzu', 'lhz', 'lha', 'lbz', 'stw', 'stwu', 'sth', 'stb', 'lfs', 'lfd', 'stfs', 'stfd',
           'lhzu', 'lbzu', 'sthu', 'stbu', 'lfsu', 'lfdu', 'stfsu', 'stfdu', 'psq_l', 'psq_st'}


def main():
    dol = Dol(os.path.join(ROOT, 'orig/main.dol'))
    funcs = json.load(open(os.path.join(ROOT, 'build/analysis/functions.json')))['functions']
    ranges = []
    for arg in sys.argv[1:]:
        a, _, n = arg.partition('+')
        ranges.append((int(a, 16), int(n, 0) if n else 1))
    for f in funcs:
        hi = {}  # register -> value from lis
        for a in range(f['addr'], f['addr'] + f['size'], 4):
            i = decode(dol.read32(a), a)
            target = None
            if i.op == 'addis' and i.ra == 0:
                hi[i.rd] = (i.imm << 16) & 0xFFFFFFFF
                continue
            if i.op in ('addi', 'ori') or i.op in MEM_OPS:
                base = None
                if i.ra == 13:
                    base = R13
                elif i.ra == 2:
                    base = R2
                elif i.ra in hi:
                    base = hi[i.ra]
                if base is not None:
                    off = (i.imm & 0xFFFF) if i.op == 'ori' else i.imm
                    target = (base + off) & 0xFFFFFFFF
                if i.op in ('addi', 'ori') and i.rd in hi and i.rd != i.ra:
                    hi.pop(i.rd, None)
            if target is not None:
                for lo, n in ranges:
                    if lo <= target < lo + n:
                        print(f'{a:08X} in {f["addr"]:08X}: {i.op} -> {target:08X}')
            if i.op == 'b' and not i.lk:
                hi.clear()


main()
