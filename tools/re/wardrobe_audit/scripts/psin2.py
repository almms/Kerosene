"""PSIN (PSO v122) decoder: extends tools/re/psin.py / dec.py with pointers (type 7, followed to the struct of the
block they point into), 4-byte enums/bitsets (type 101), and automatic root detection (the unreferenced struct
that has its own block of exactly its size). Member names are left as 8-digit hex hashes.

Usage: python3 psin2.py FILE.zmt OUT.json [ROOT_HASH]
"""
import json
import struct
import sys
import os

sys.path.insert(0, '/home/claude/re/tools/re')
from psin import load  # noqa: E402

SZ = {1: 1, 16: 1, 17: 1, 96: 1, 18: 2, 19: 2, 32: 2, 97: 2, 20: 4, 21: 4, 33: 4, 74: 4, 75: 4, 77: 4, 98: 4,
      101: 4, 22: 8, 23: 8, 48: 8, 50: 8, 7: 8, 12: 8, 79: 8, 49: 16, 51: 16, 52: 16, 82: 16, 92: 16, 117: 16,
      113: 24, 53: 48, 54: 64}


class Doc:
    def __init__(self, path):
        self.d, self.S, self.B, self.secs = load(path)
        self.seen = set()

    def at(self, ref):
        if not ref:
            return None, None
        bi = (ref & 0xFFF) - 1
        if bi < 0 or bi >= len(self.B):
            return None, None
        t, o, n = self.B[bi]
        return t, o + (ref >> 20)

    def struct(self, h, o, depth=0):
        if h not in self.S or depth > 40:
            return {'_unknown_struct': '%08x' % h}
        sz, mems = self.S[h]
        out = {}
        for m in mems:
            if m[0] == 0x100:
                continue
            out['%08x' % m[0]] = self.val(m, o + m[1], mems, depth)
        return out

    def elemsize(self, e):
        if e[2] == 5:
            return self.S[e[5]][0]
        return SZ.get(e[2], 4)

    def ptr(self, o, depth):
        ref = struct.unpack_from('<Q', self.d, o)[0]
        t, p = self.at(ref)
        if p is None:
            return None
        if t in self.S:
            return self.struct(t, p, depth + 1)
        return {'_ptr_block_type': '%x' % t, '_off': p}

    def val(self, m, o, mems, depth):
        nm, off, ty, sub, refi, extra = m
        d = self.d
        if ty == 5:
            return self.struct(extra, o, depth + 1)
        if ty == 7:
            return self.ptr(o, depth)
        if ty in (82, 92, 80):
            e = mems[refi]
            if ty == 82:
                ref = struct.unpack_from('<Q', d, o)[0]
                cnt = struct.unpack_from('<H', d, o + 8)[0]
                _, p = self.at(ref)
            elif ty == 92:
                cnt = struct.unpack_from('<I', d, o)[0]
                ref = struct.unpack_from('<Q', d, o + 8)[0]
                _, p = self.at(ref)
            else:
                cnt = extra
                p = o
            if p is None:
                return []
            es = self.elemsize(e)
            return [self.val(e, p + k * es, mems, depth + 1) for k in range(cnt)]
        if ty == 113:
            ref = struct.unpack_from('<Q', d, o + 8)[0]
            cnt = struct.unpack_from('<H', d, o + 16)[0]
            t, p = self.at(ref)
            if p is None:
                return []
            nsz = self.S[t][0]
            return [self.struct(t, p + k * nsz, depth + 1) for k in range(cnt)]
        if ty in (115, 117):
            # hash maps: u32 capacity (117: groups of 16; 115: slots), u32 count, u32 block number.
            cap, cnt, bno = struct.unpack_from('<III', d, o)
            if not cnt or not bno:
                return []
            t, bo, bn = self.B[bno - 1]
            gsz, gm = self.S[t]
            res = []
            if ty == 117:
                nstruct = [x for x in gm if x[2] == 5][0][5]
                nsz = self.S[nstruct][0]
                for bt, bo2, bn2 in self.B:
                    if bt != t:
                        continue
                    for g in range(bn2 // gsz):
                        go = bo2 + g * gsz
                        for i in range(16):
                            if d[go + i] < 0x80:
                                res.append(self.struct(nstruct, go + 16 + i * nsz, depth + 1))
            else:
                for bt, bo2, bn2 in self.B:
                    if bt != t:
                        continue
                    for k in range(bn2 // gsz):
                        no = bo2 + k * gsz
                        if any(d[no:no + 8]) or True:
                            r = self.struct(t, no, depth + 1)
                            res.append(r)
                # drop empty slots: those whose key is 0 and value is empty/zero
                res = [r for r in res if r.get('6098a50e')]
            return res
        if ty in (74, 75, 77, 21, 98, 101):
            return struct.unpack_from('<I', d, o)[0]
        if ty == 20:
            return struct.unpack_from('<i', d, o)[0]
        if ty == 33:
            return round(struct.unpack_from('<f', d, o)[0], 5)
        if ty in (1, 17, 96):
            return d[o]
        if ty == 16:
            return struct.unpack_from('<b', d, o)[0]
        if ty == 18:
            return struct.unpack_from('<h', d, o)[0]
        if ty in (19, 97):
            return struct.unpack_from('<H', d, o)[0]
        if ty in (22, 23, 12, 79):
            return struct.unpack_from('<Q', d, o)[0]
        n = SZ.get(ty, 4)
        return 'x' + d[o:o + n].hex()

    def find_root(self):
        refd = set()
        for k, (sz, mm) in self.S.items():
            for m in mm:
                if m[2] == 5:
                    refd.add(m[5])
        cands = []
        for t, o, n in self.B:
            if t in self.S and t not in refd and self.S[t][0] == n:
                cands.append(t)
        # prefer the biggest struct (most members)
        cands.sort(key=lambda t: -len(self.S[t][1]))
        return cands[0] if cands else self.B[0][0]

    def root(self, h=None):
        if h is None:
            h = self.find_root()
        for (t, o, n) in self.B:
            if t == h:
                return h, self.struct(h, o)
        return h, None


if __name__ == '__main__':
    D = Doc(sys.argv[1])
    h = int(sys.argv[3], 16) if len(sys.argv) > 3 else None
    h, r = D.root(h)
    print('root %08x' % h, file=sys.stderr)
    json.dump(r, open(sys.argv[2], 'w'))
