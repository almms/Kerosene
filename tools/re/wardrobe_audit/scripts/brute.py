import json,gzip,re,itertools
from jo import joaat
from load import *
d=json.load(open('/home/claude/re/catalog_all.json'))
targets={}
for x in d:
    for t in x['tags']:
        a,b=t.split(':'); targets.setdefault(int(a,16),'tag'); targets.setdefault(int(b,16),'tagval')
    targets.setdefault(int(x['type'],16),'type')
for x in W:
    for c in x['comp']: targets.setdefault(int(c[1],16),'comp')
known=set(int(k,16) for k in json.load(open('resolved.json')))
tok=set()
for line in gzip.open('/home/claude/re/tools/bin/names.txt.gz','rt',errors='ignore'):
    p=line.split('\t')[0].strip().lower()
    for t in re.split(r'[^a-z0-9]+',p):
        if 1<len(t)<20: tok.add(t)
for x in W:
    for v in x['labels'].values():
        for s in v:
            for t in re.split(r'[^a-z0-9]+',s.lower()):
                if t: tok.add(t)
extra='male female men women mens womens man woman gender unisex both jason lucia player swim swimwear dive diving wetsuit bra bikini top bottom tops bottoms legging leggings tights underwear lingerie outfit outfits uniform costume bag bags backpack parachute towel hair haircolor hairstyle beard facialhair eyebrow eyebrows makeup nails tattoo tattoos piercing piercings grill grills chesthair hat hats cap caps helmet helmets mask masks glasses eyewear headphones necklace watch bracelet ring rings gloves armor armour bodyarmor vest vests gilet shoes socks pants shorts skirt skirts dress dresses jumpsuit coverall coveralls unitard bodysuit swimsuit tshirt t_shirt shirt shirts sweatshirt hoodie hoodies jacket jackets coat coats other misc default none hidden nude naked accessory accessories jewelry jewellery torso legs feet head face body hands eyes teeth ears neck wrist lowr uppr feet hand hair_color brow_color'.split()
tok|=set(extra)
print(len(tok))
pre=['','item_','itemtype_','item_type_','type_','tag_','itemtag_','item_tag_','clothing_','cosmetic_','clothes_','cat_','category_','ct_','it_','wardrobe_','shop_','gender_','ped_','apparel_','outfit_','metaped_','garment_','kit_','style_','cosmetics_','clothing_type_','cosmetic_type_','itemtype_clothing_','itemtype_cosmetic_','inv_','inventory_','sp_','tags_','filter_','flag_','is_','has_','slot_','attach_','body_','mp_','char_','character_']
suf=['','s','_tag','_type','_item','_items','_slot','_male','_female','_m','_f']
res={}
for p in pre:
    for t in tok:
        for s in suf:
            w=p+t+s; h=joaat(w)
            if h in targets and h not in known: res.setdefault(h,set()).add(w)
print(len(res))
for h,v in sorted(res.items(),key=lambda a:targets[a[0]]): print('%08X'%h,targets[h],sorted(v)[:4])
