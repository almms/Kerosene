"""Decode metaped_models.zmt / metaped_textures.zmt (x/): SwissTable-style hash maps (PSO type 117) whose groups are
blocks of type 0x101 (16 control bytes + 16 slots). Prints/returns the occupied slots."""
import struct, sys, json
sys.path.insert(0, '/home/claude/re/tools/re')
from psin2 import Doc
def slots(path):
    D = Doc(path); out = []
    S = D.S
    gsz, gm = S[0x101]
    node = [m for m in gm if m[0] == 0x93c495af][0]
    # node struct is the 0x100 member before it (type 5, extra = node struct)
    nstruct = [m for m in gm if m[2] == 5][0][5]
    nsz = S[nstruct][0]
    for t, o, n in D.B:
        if t != 0x101: continue
        for g in range(n // gsz):
            go = o + g * gsz
            ctrl = D.d[go:go + 16]
            for i in range(16):
                if ctrl[i] < 0x80:
                    out.append(D.struct(nstruct, go + 16 + i * nsz))
    return D, out
if __name__ == '__main__':
    D, out = slots(sys.argv[1])
    print(len(out))
    json.dump(out, open(sys.argv[2], 'w'))
    for x in out[:5]: print(json.dumps(x)[:600])
