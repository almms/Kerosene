"""Per-item availability flags for the wardrobe catalog (6,311 clothing + cosmetic items) and the extra classes worth
adding (phone cases, wearable bags). Inputs are the decoded catalogs in /tmp/dec (psin2.py) and the repo data.

Writes /home/claude/re/out/completeness/flags.json and prints the counts used in report.md.
Run after:  psin2.py on catalog_shop_sp, catalog_price_sp, catalog_awards_sp, catalog_unlocks_sp,
            catalog_rank_definitions_sp, kit_settings (see run_all.sh).
"""
import collections
import json
import sys
import os

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from names import item_labels, name_of, variant_of, text  # noqa: E402

RE = '/home/claude/re'
OUT = RE + '/out/completeness'
DEC = '/tmp/dec'

cat = json.load(open(RE + '/catalog_all.json'))
ids = {int(x['id'], 16): x for x in cat}
L = item_labels()
T = text()
shop = json.load(open(DEC + '/catalog_shop_sp.json'))
price = json.load(open(DEC + '/catalog_price_sp.json'))
awards = json.load(open(DEC + '/catalog_awards_sp.json'))['94f14fc3']
ranks = json.load(open(DEC + '/catalog_rank_definitions_sp.json'))
kitset = json.load(open(DEC + '/kitset.json'))
swatch = json.load(open(DEC + '/swatch.json'))
csp = json.load(open(RE + '/cat_sp.json'))

WARDROBE_CLASSES = {'C2286F01', 'B9B40A57'}
EXTRA = {'89AAD2B0'}  # phone_mod: phone cases
EXTRA_BAG_TYPES = {('A9BB2DF5', '5E6761A0')}  # container bags with a MetaPed model (kit table)
targets = {}
for x in cat:
    if x['cls'] in WARDROBE_CLASSES or x['cls'] in EXTRA or (x['cls'], x['type']) in EXTRA_BAG_TYPES:
        targets[int(x['id'], 16)] = x

# ---- shops ---------------------------------------------------------------------------------------------------------
# Chain names: four are joaat("st_...") (st_ammunation, st_mod_shop, st_kiosk, st_vending_machine, st_pawn_shop,
# st_convenience_store); the others are described by what they stock (gender tags, categories).
CHAIN = {
    0x584369CB: 'clothing_men', 0xD1F7F979: 'clothing_women',
    0x39C5D33F: 'clothing_stores_men', 0x9D28EA9C: 'clothing_stores_women',
    0x18A93C8A: 'clothing_small_men', 0x78A16518: 'clothing_small_women',
    0x50D3744E: 'barber_men', 0x1546FB62: 'barber_women', 0xE993EC0D: 'barber_men_extra', 0xF5244559: 'barber_extra',
    0x5552F91C: 'tattoo_men', 0x3C360116: 'tattoo_women', 0x817A7937: 'nail_salon',
    0xE4E0F6F0: 'electronics_men', 0xDBA0DF4B: 'electronics_women',
    0x15812A9B: 'st_ammunation', 0x95AB1786: 'gun_shop_2', 0x3A7DC748: 'st_vending_machine',
    0x497F3BBE: 'st_mod_shop', 0x2F2D35E0: 'st_kiosk', 0xC30AD964: 'st_pawn_shop', 0x926C187C: 'st_convenience_store',
}
item_chains = collections.defaultdict(set)
item_stores = collections.defaultdict(set)
for sh in shop['e85aa04f']:
    for e in sh['a8a86a60']:
        item_chains[e['d3b360c4']].add(sh['e9806307'])
for m in shop['1c51e604']:
    for e in m['a8a86a60']:
        item_chains[e['d3b360c4']].add(m['3165b05d'])
        item_stores[e['d3b360c4']].add(m['e9806307'])


def chain_name(h):
    return CHAIN.get(h, 'shop_%08X' % h)


# ---- prices --------------------------------------------------------------------------------------------------------
CASH = 0x7C407083       # catalog item "Cash" (class BE9763A8)
BUY = 0xC96FEC6B        # price kind used by 6,104 wardrobe items, always in Cash
prices = {e['6098a50e']: e['063fa3f2']['68db4c30'] for e in price['11f28028']}
bundles = {e['6098a50e']: e['063fa3f2'] for e in price['77378909']}


def price_of(i):
    out = {}
    for q in prices.get(i, []):
        for c in q['c53812ff']:
            k = 'cash' if (q['e9806307'] == BUY and c['d3b360c4'] == CASH) else '%08X/%08X' % (q['e9806307'], c['d3b360c4'])
            out[k] = c['9ea8b8f4']
        if not q['c53812ff']:
            out['%08X/free' % q['e9806307']] = 0
    return out


# ---- awards and unlocks ----------------------------------------------------------------------------------------------
START = ranks['cfa0b4a8'][0]['2fd9ec14'][0]['c2a9a607'][0]['c90b25e5']  # rank 1 reward: award E3A29974
assert START == 0xE3A29974
aws = {x['6098a50e']: x['063fa3f2'] for x in awards['43b7248b']}
alab = {}
for src in (csp['36c1d278'], price['e1070ac4']):
    for e in src:
        for l in e['063fa3f2']['c9b8217d']:
            for v in l['33429e55']:
                if v in T:
                    alab.setdefault(e['6098a50e'], T[v])


def award_name(a):
    return '%08X' % a + (' "%s"' % alab[a] if a in alab else '')


unlocked_by = collections.defaultdict(set)
locked_by = collections.defaultdict(set)
rewarded_by = collections.defaultdict(set)


def walk_rewards(lst, aid):
    for d in lst:
        rewarded_by[d['e9806307']].add(aid)
        walk_rewards(d.get('c53812ff', []), aid)


for aid, e in aws.items():
    f = e['f64f10f4']
    for d in f['d7010b19']:
        on = any(fl['1e720953'] for fl in d['67d26872'])
        (unlocked_by if on else locked_by)[d['e9806307']].add(aid)
    walk_rewards(f['c53812ff'], aid)

# ---- story outfits (kit_settings 3709d052: game mode > state > character > outfit set > items) ------------------------
CHARS = {0x072B3FF4: 'Jason', 0xD058819F: 'Lucia'}
story_sets = collections.defaultdict(set)     # item -> {"Jason:SETHASH"}
set_items = collections.defaultdict(set)      # (char, set hash) -> items
for gm in kitset['3709d052']['91c87e10']:
    for st in gm['063fa3f2']['711bcb47']:
        for ch in st['063fa3f2']['a67a8362']:
            cn = CHARS.get(ch['6098a50e'], '%08X' % ch['6098a50e'])
            for os_ in ch['063fa3f2']['1ea9b2a0']:
                for it in os_['063fa3f2']['593bc9c3']:
                    story_sets[it['6098a50e']].add('%s:%08X' % (cn, os_['6098a50e']))
                    set_items[(cn, os_['6098a50e'])].add(it['6098a50e'])
outfit_items = {int(x['h40'], 16): x for x in cat if x['type'] == '857A36BB'}

has_swatch = {e['6098a50e'] for e in swatch['76d87206']}

# ---- assemble -----------------------------------------------------------------------------------------------------------
flags = {}
cnt = collections.Counter()
for i, x in sorted(targets.items()):
    f = {'class': x['cls'], 'category': x['kerosene_category'], 'name': name_of(L.get(i, {})),
         'variant': variant_of(L.get(i, {}))}
    ch = sorted(chain_name(c) for c in item_chains.get(i, ()))
    f['shop'] = ch
    if item_stores.get(i):
        f['store_menus'] = len(item_stores[i])
    p = price_of(i)
    if 'cash' in p:
        f['price'] = p.pop('cash')
    if p:
        f['price_other'] = p
    f['sold'] = bool(ch)
    ub = unlocked_by.get(i, set())
    lb = locked_by.get(i, set())
    if START in ub:
        f['unlock'] = 'start'
    elif ub:
        f['unlock'] = 'award'
        f['unlock_awards'] = sorted(award_name(a) for a in ub)
    else:
        f['unlock'] = 'none'
    if lb:
        f['locked_by'] = sorted(award_name(a) for a in lb)
        f['unlocked_later_by'] = sorted(award_name(a) for a in ub if a != START)
    rb = rewarded_by.get(i, set())
    if rb:
        f['award'] = sorted(award_name(a) for a in rb)
    if i in story_sets:
        f['story_outfit'] = sorted(story_sets[i])
    if x['type'] == '857A36BB':
        mem = set()
        for (cn, sh), its in set_items.items():
            if sh == int(x['h40'], 16):
                mem |= {'%s:%08X' % (cn, m) for m in its}
        if mem:
            f['outfit_set'] = '%s' % x['h40']
            f['outfit_pieces'] = sorted(mem)
    f['shop_swatch'] = i in has_swatch
    # menu labels
    lab = []
    if lb:
        lab.append('Locked')
    if f['unlock'] == 'award':
        lab.append('Locked')
    if rb and not f['sold']:
        lab.append('Award')
    elif rb:
        lab.append('Award')
    if i in story_sets or x['type'] == '857A36BB':
        lab.append('Story')
    if not f['sold']:
        lab.append('Not sold')
    if f['unlock'] == 'none' and not rb:
        lab.append('Never unlocked')
    f['labels'] = sorted(set(lab))
    flags['%08X' % i] = f

json.dump(flags, open(OUT + '/flags.json', 'w'), indent=1, sort_keys=True)

# ---- counts -------------------------------------------------------------------------------------------------------------
W = {k: v for k, v in flags.items() if v['class'] in WARDROBE_CLASSES}
print('wardrobe items', len(W))
c = collections.Counter()
for k, v in W.items():
    c['sold' if v['sold'] else 'not sold'] += 1
    c['has cash price' if 'price' in v else 'no cash price'] += 1
    c['unlock=' + v['unlock']] += 1
    if 'locked_by' in v:
        c['locked by an award'] += 1
    if 'award' in v:
        c['given by an award'] += 1
    if 'award' in v and not v['sold']:
        c['award-only (not sold)'] += 1
    if 'story_outfit' in v:
        c['in a story outfit set'] += 1
    if not v['sold'] and 'award' not in v and 'story_outfit' not in v:
        c['not sold, no award, no story outfit'] += 1
    if not v['sold'] and v['unlock'] == 'none' and 'award' not in v:
        c['never unlocked, sold or given'] += 1
    for l in v['labels']:
        c['label ' + l] += 1
for k in sorted(c):
    print('  %-45s %d' % (k, c[k]))
shopc = collections.Counter(s for v in W.values() for s in v['shop'])
print('per shop', shopc.most_common())
notsold = collections.Counter(v['category'] for v in W.values() if not v['sold'])
print('not sold by category', notsold.most_common())
print('price range', min(v['price'] for v in W.values() if 'price' in v), max(v['price'] for v in W.values() if 'price' in v))
E = {k: v for k, v in flags.items() if v['class'] not in WARDROBE_CLASSES}
print('extra items', len(E), collections.Counter((v['class'], v['sold'], v['unlock']) for v in E.values()))
