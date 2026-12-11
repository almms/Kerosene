"""Customization items outside the Wardrobe's 6,311, with how a plugin could apply them.

Writes /home/claude/re/out/completeness/extra_items.json:
  phone_cases        catalog class 89AAD2B0 (joaat "phone_mod"), type 169EFEFE: 44 named, gender-tagged cases
  phone_mod_other    the 19 unnamed phone_mod items of the other three types (no model, mostly never unlocked)
  wearable_bags      catalog class A9BB2DF5 ("container") type 5E6761A0: 15 bags whose model is a MetaPed item
                     (kit_settings item table), plus the named carry bags of type 6960DBE2 (model not in the table)
  story_only_pieces  99 MetaPed item ids that dress Jason / Lucia in the story outfit sets (kit_settings 3709d052)
                     but are not catalog items
  kit_metaped_items  1,232 MetaPed (item, pack) keys from the kit_settings item table that are not catalog items
"""
import collections
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from names import item_labels, name_of, variant_of  # noqa: E402
import hashnames  # noqa: E402

RE = '/home/claude/re'
OUT = RE + '/out/completeness'
H = hashnames.load()
cat = json.load(open(RE + '/catalog_all.json'))
ids = {int(x['id'], 16): x for x in cat}
L = item_labels()
flags = json.load(open(OUT + '/flags.json'))
kit = json.load(open('/tmp/dec/kitset.json'))
rows = kit['6620474a']['b3378752']
by_item = collections.defaultdict(list)
for r in rows:
    by_item[r['65121749']].append(r)
MALE, FEMALE = 'BA83522E', '207EC4AF'
BASE = 0x44E21C90


def gender_of(x):
    t = {s.split(':')[0] for s in x['tags']}
    if MALE in t and FEMALE in t:
        return 'both'
    return 'male' if MALE in t else 'female' if FEMALE in t else None


def pack_name(p):
    return H.get(p) or '%08X' % p


def keys_for(item):
    """MetaPed keys from the kit table: item u32, pack u32 (0 = default "Base" 0x44E21C90)."""
    out = []
    for r in by_item.get(item, []):
        out.append({'item': '%08X' % item, 'pack': '%08X' % (r['3eaddcd7'] or BASE),
                    'pack_name': pack_name(r['3eaddcd7'] or BASE),
                    'male_body': bool(r['30df834e']), 'group': '%08X' % r['fd072ccf'],
                    'kit_item': '%08X' % r['bfafa398']})
    return out


res = {'_doc': __doc__, 'phone_cases': [], 'phone_mod_other': [], 'wearable_bags': [], 'story_only_pieces': [],
       'kit_metaped_items': []}

for x in cat:
    i = int(x['id'], 16)
    f = flags.get(x['id'], {})
    if x['cls'] == '89AAD2B0':
        e = {'id': x['id'], 'class': '89AAD2B0 phone_mod', 'type': x['type'], 'name': name_of(L.get(i, {})),
             'variant': variant_of(L.get(i, {})), 'gender': gender_of(x), 'comp_slot': [c[1] for c in x['comp']],
             'model': x['h40'], 'shop': f.get('shop'), 'price': f.get('price'), 'unlock': f.get('unlock'),
             'award': f.get('award')}
        if x['type'] == '169EFEFE':
            e['apply'] = ('inventory: give + equip like a wardrobe piece; its slot is 851847C4 (the phone case slot, '
                          'not the wardrobe slot 1B69504D), so it goes on the character\'s phone, not the body. The kit '
                          'table also has it as a MetaPed item (key item=id, pack Base), which may let the phone prop '
                          'be skinned on any ped: untested.')
            e['metaped_keys'] = keys_for(i)
            res['phone_cases'].append(e)
        else:
            e['apply'] = 'unknown: no name, no model (h40 0) for most; not worth listing'
            res['phone_mod_other'].append(e)
    elif x['cls'] == 'A9BB2DF5' and x['type'] in ('5E6761A0', '6960DBE2'):
        m = int(x['h40'], 16)
        e = {'id': x['id'], 'class': 'A9BB2DF5 container', 'type': x['type'], 'name': name_of(L.get(i, {})),
             'gender': gender_of(x), 'model': x['h40'], 'comp_slot': [c[1] for c in x['comp']]}
        ks = keys_for(m) if m else []
        if ks:
            e['metaped_keys'] = ks
            e['apply'] = ('MetaPed on any ped: key built from the model (h40) and the pack in the kit table, as '
                          'wearOnPed does for clothing (bags / backpacks categories); the item itself is a stash '
                          'container, so giving it through the inventory adds storage, not a look')
        else:
            e['apply'] = ('carried prop / container (model %s is not a MetaPed item in the kit table): not a '
                          'wardrobe piece; skip unless a probe shows the model loads as a MetaPed key' % x['h40'])
        res['wearable_bags'].append(e)

# story outfit sets
CHARS = {0x072B3FF4: 'Jason', 0xD058819F: 'Lucia'}
outfit_items = {int(x['h40'], 16): x['id'] for x in cat if x['type'] == '857A36BB'}
story = collections.defaultdict(lambda: {'characters': set(), 'sets': set(), 'states': set()})
for gm in kit['3709d052']['91c87e10']:
    for st in gm['063fa3f2']['711bcb47']:
        for ch in st['063fa3f2']['a67a8362']:
            cn = CHARS.get(ch['6098a50e'], '%08X' % ch['6098a50e'])
            for os_ in ch['063fa3f2']['1ea9b2a0']:
                sh = os_['063fa3f2']
                for it in sh['593bc9c3']:
                    s = story[it['6098a50e']]
                    s['characters'].add(cn)
                    s['sets'].add('%08X' % os_['6098a50e'] + (' (catalog outfit %s)' % outfit_items[os_['6098a50e']]
                                                                if os_['6098a50e'] in outfit_items else ''))
                    s['states'].add('%08X' % st['6098a50e'])
for i, s in sorted(story.items()):
    if i in ids:
        continue
    g = s['characters']
    base_only = all(x.startswith('3DB5F65A') for x in s['sets'])
    res['story_only_pieces'].append({
        'kind': ('base look (set 3DB5F65A holds the hair / hair colour catalog pieces: likely head, body, face or '
                 'hair parts, not clothing)') if base_only else 'clothing set piece (lounge / swim / bath / workout sets)',
        'id': '%08X' % i, 'name': None, 'characters': sorted(g),
        'gender': 'male' if g == {'Jason'} else 'female' if g == {'Lucia'} else 'both',
        'outfit_sets': sorted(s['sets']), 'story_states': sorted(s['states']),
        'metaped_key': {'item': '%08X' % i, 'pack': '44E21C90 (Base, the default: pack 0)',
                        'gender_byte': '(gender << 4) | 1 for the character\'s body'},
        'apply': ('MetaPed on any ped (wearOnPed with this item id, pack 0); on Jason / Lucia as well, but it is not '
                  'a catalog item, so the inventory wardrobe cannot hold it')})

# kit table keys not in the catalog
seen = set()
for r in rows:
    it = r['65121749']
    if it in ids or (it, r['3eaddcd7']) in seen:
        continue
    seen.add((it, r['3eaddcd7']))
    grp = [ids[q['65121749']]['kerosene_category'] for q in rows if q['fd072ccf'] == r['fd072ccf']
           and q['65121749'] in ids] if r['fd072ccf'] else []
    gc = collections.Counter(grp).most_common(1)
    res['kit_metaped_items'].append({
        'item': '%08X' % it, 'pack': '%08X' % (r['3eaddcd7'] or BASE), 'pack_name': pack_name(r['3eaddcd7'] or BASE),
        'gender': 'male' if r['30df834e'] else 'female', 'group': '%08X' % r['fd072ccf'],
        'group_name': H.get(r['fd072ccf']) if r['fd072ccf'] else None,
        'likely_category': gc[0][0] if gc else None,
        'model_of': [x['id'] + ' ' + x['cls'] for x in cat if int(x['h40'], 16) == it] or None,
        'apply': 'MetaPed key (item, pack); unverified: probe with lab wdress-style load before listing'})

json.dump(res, open(OUT + '/extra_items.json', 'w'), indent=1)
for k, v in res.items():
    if k != '_doc':
        print(k, len(v))
print('kit items by likely category', collections.Counter(e['likely_category'] for e in res['kit_metaped_items']))
print('kit items by gender', collections.Counter(e['gender'] for e in res['kit_metaped_items']))
print('distinct kit item ids', len({e['item'] for e in res['kit_metaped_items']}))
print('story-only by gender', collections.Counter(e['gender'] for e in res['story_only_pieces']))
print('bags with metaped keys', sum('metaped_keys' in e for e in res['wearable_bags']))
