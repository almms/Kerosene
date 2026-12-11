import json,re,collections as C
from load import W,g,nm,raw_nm,var,raw_var,tags,res,T
from shop2 import SHOP,who
OUT='/home/claude/re/out/categorize/'
def secs(x): return sorted(set(s for _,_,s,_ in SHOP.get(x['id'],[]) if not s.startswith('#')))
def clean(s):
    if s is None: return None
    return re.sub(r'~case_lower~(.*?)~case_end~',lambda m:m.group(1).lower(),s)
def gen_name(x):  # what gen_wardrobe.py shows today
    n=raw_nm(x); v=raw_var(x)
    if v==n: v=None
    return n,v
FEM_UNSHOPPED_HAIR={'0ED3B80B','140A2F46','1A13788B','8F9032D6','F95F2035'}
dec={}  # id -> dict(gender, category, why, ...)
for x in W:
    i=x['id']; cat=x['kerosene_category']; tg=g(x); w=who(i); cls=x['cls']
    G=tg; gw=None
    if tg!='u':
        gw='catalog gender tag'
    elif cls=='C2286F01':
        if i=='6ACD0B77': G='f'; gw="untagged; game type 918A2899 (bodysuit/swimsuit) is women's for all 53 tagged pieces, same component set (1B69504D+2D09B655) as Lucia's bodysuits, sold in no shop; a fishnet sleeveless top - user report confirms women's"
        elif i=='F31883A7': G='f'; gw="the game's base 'Female' body item (label 'Female', bits=1)"
        elif i=='28B9713F': G='m'; gw="the game's base 'Male' body item (label 'Male', bits=1)"
        elif cat=='Bags': G='u'; gw='Parachute Bag: mission/parachute gear both characters use; no shop, no tag; one item for both'
        elif cat=='Outfits & Uniforms': G='u'; gw="outfit preset (saved-outfit slot / Nightwear / Underwear / Swimwear / Bathrobe / Workout Wear): listed in BOTH Jason's and Lucia's wardrobe ('Saved Outfits'/'Outfits')"
        elif cat=='Other': G='u'; gw='unknown placeholder (no label, unique type 08FF18F5, no shop); no evidence for a gender'
        else: gw='?'
    else:  # cosmetics
        if cat=='Hair Color': G='u'; gw="hair tint: 36 of 79 tints are sold to BOTH characters as the same item, so tints are not body-specific (shop lists differ only in the offer)"
        elif cat=='Facial Hair & Brow Color': G='m'; gw="beard/brow tint: only Jason's barber sells this type ('Facial Hair Color'); facial hair & beard colour are Jason-only in the game"+('' if w=='m' else ' (this one is in no shop: duplicate tint, low confidence)')
        elif cat in ('Makeup','Nails'): G='f'; gw=("sold only in Lucia's salon" if w=='f' else "in no shop, but the whole type is Lucia-only (salon)")+'; makeup and nails are Lucia-only in the game'
        elif cat=='Chest Hair': G='m'; gw="only Jason's barber has it (chest hair = male body)"
        elif cat in ('Hairstyles','Tattoos','Piercings & Earrings'):
            if w=='m': G='m'; gw="sold only in Jason's "+{'Hairstyles':'barber','Tattoos':'tattoo parlour','Piercings & Earrings':'tattoo/piercing parlour'}[cat]+' (per-body item; the other body has its own copy)'
            elif w=='f': G='f'; gw="sold only in Lucia's "+{'Hairstyles':'salon','Tattoos':'tattoo parlour','Piercings & Earrings':'tattoo/piercing parlour'}[cat]+' (per-body item; the other body has its own copy)'
            elif w=='b': G='u'; gw='sold to both'
            else:
                if i in FEM_UNSHOPPED_HAIR: G='f'; gw='in no shop; a women\'s style (buns/ponytail/lob with framing) of which Lucia\'s salon sells the other variants'
                else: G='u'; gw='in no shop and no tag: no evidence, left for both'
        elif cat=='Eyebrows': G='u'; gw='brow gel; in no shop, no tag; no evidence, left for both'
        elif cat=='Other': G='u'; gw='unknown overlay (tattoo slot component), no label, no shop'
        else: gw='?'
    # category
    NC=cat; cw=None; n=nm(x) or ''
    if i in ('AE080664','7641DBFB'):
        NC='T-Shirts & Tops'; cw="men's graphic T-shirt/top in the game's bra-layer type; the game shop sells it with tops ("+(', '.join(secs(x)) or 'no section')+")"
    elif cat in ('Bikini Bottoms & Leggings','Pants') and re.search(r'Leggings|Tights',n):
        NC='Leggings'; cw='leggings/tights; the game shop files them under '+(', '.join(secs(x)) or 'Leggings')+'; Kerosene splits leggings across "'+cat+'" and "Leggings"'
    elif n=='Sleeveless Turtleneck Bodysuit':
        NC='Bodysuits & Swimsuits'; cw="a bodysuit; the game shop files it under 'Bodysuits'"
    elif n=='Polo Sweatshirt':
        NC='Sweatshirts'; cw="the game shop files it under 'Sweatshirts' (x6)"
    elif i in ('A5CB7A04','EAE86823'):
        NC='Tattoos'; cw='cosmetic in the tattoo component slot (1E13E02C, like all 826 tattoos); own type, no label'
    dec[i]=dict(gender=G,gwhy=gw,category=NC,cwhy=cw,old_gender=tg,old_cat=cat)
    # names
    on,ov=gen_name(x)
    rn=clean(nm(x)); rv=clean(var(x))
    idt=T.get(int(i,16),[[None]])[0][0] if cat=='Outfits & Uniforms' else None
    if not rn and idt: rn=idt
    if rv==rn: rv=None
    dec[i].update(old_name=on,old_var=ov,new_name=rn,new_var=rv)
json.dump(dec,open('dec.json','w'),indent=0)
print(C.Counter((v['old_gender'],v['gender']) for v in dec.values()))
print(C.Counter((v['old_cat'],v['category']) for v in dec.values() if v['old_cat']!=v['category']))
print([k for k,v in dec.items() if v['gwhy']=='?'])
