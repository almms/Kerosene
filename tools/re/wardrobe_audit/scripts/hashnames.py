"""Reverse joaat dictionary built from tools/bin/names.txt.gz (paths + basenames + stems + path parts + split words),
metaped_categories.txt and a list of extra words. Cached as hashnames.pkl next to this script."""
import gzip, os, pickle, re
HERE = os.path.dirname(os.path.abspath(__file__))
RE = '/home/claude/re'
def joaat(s):
    h = 0
    for c in s.lower().encode():
        h = (h + c) & 0xFFFFFFFF; h = (h + (h << 10)) & 0xFFFFFFFF; h ^= h >> 6
    h = (h + (h << 3)) & 0xFFFFFFFF; h ^= h >> 11
    return (h + (h << 15)) & 0xFFFFFFFF
EXTRA = """clothing cosmetic vehiclemod weapon_mod document collectible consumable vehicle weapon property ammo
phone phonecase phone_case phonecases case bag bags backpack backpacks wallet gear equipment outfit outfits body bodies
male female men women unisex hat hats tops pants shoes jewelry jewellery accessory accessories tattoo tattoos makeup hair
hairstyle hairstyles nails grill grills piercing piercings facial_hair beard eyebrows camo camos livery liveries skin skins
weapon_camo weaponcamo tint tints wardrobe inventory character characters food drink drinks loot cash money xp award awards
unlock unlocks shop shops price prices rank ranks reward rewards locked hidden cut dlc story online gift gifts""".split()
def build():
    cand = set(EXTRA)
    with gzip.open(os.path.join(RE, 'tools/bin/names.txt.gz'), 'rt', errors='ignore') as f:
        for line in f:
            if line.startswith('#'): continue
            p = line.split('\t')[0].strip()
            if not p: continue
            cand.add(p)
            b = p.replace('\\', '/').split('/')
            for part in b:
                cand.add(part)
                stem = part.split('.')[0]
                cand.add(stem)
                for w in re.split(r'[^a-zA-Z0-9]+', stem):
                    if w: cand.add(w)
                ws = stem.split('_')
                for i in range(len(ws)):
                    for j in range(i + 1, min(len(ws), i + 4) + 1):
                        cand.add('_'.join(ws[i:j]))
    try:
        for line in open('/home/claude/work/research/wardrobe/metaped_categories.txt'):
            m = re.match(r'\s*\d+\s+([0-9A-F]{8})\s+(\S+)', line)
            if m and m.group(2) != '?': cand.add(m.group(2))
    except OSError: pass
    d = {}
    for c in cand:
        h = joaat(c)
        if h not in d or len(c) < len(d[h]): d[h] = c
    return d
def load():
    pk = os.path.join(HERE, 'hashnames.pkl')
    if os.path.exists(pk): return pickle.load(open(pk, 'rb'))
    d = build(); pickle.dump(d, open(pk, 'wb')); return d
if __name__ == '__main__':
    import sys
    d = load(); print(len(d))
    for a in sys.argv[1:]: print(a, d.get(int(a, 16)))
