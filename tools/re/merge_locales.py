"""Writes the wardrobe's item and category names into data/locales/en-US.ini and zh-CN.ini (0.11.0): every
name.wardrobe_item line is replaced by the generator's (zh-CN: the game's own Simplified Chinese), and the per-gender
category names are added. usage: python3 merge_locales.py LOCALE.json display_names.json LOCALE_DIR"""
import json, sys, os, re
loc = json.load(open(sys.argv[1], encoding='utf-8')); dn = json.load(open(sys.argv[2])); ldir = sys.argv[3]
ZH_CAT = {
 'Bags': '包', 'Base Layer Leggings': '打底紧身裤', 'Base Layer Tops': '打底上衣', 'Bikini Bottoms': '比基尼泳裤',
 'Body Armor': '防弹衣', 'Bodysuits & Swimsuits': '连体衣与泳衣', 'Bracelets': '手链', 'Bras, Bikini Tops & Sports Bras': '文胸、比基尼上衣与运动文胸',
 'Brow Gel': '眉胶', 'Chains & Pendants': '项链与吊坠', 'Chest Hair': '胸毛', 'Coveralls & Hazmat Suits': '工装连体服与防护服',
 'Dresses & Jumpsuits': '连衣裙与连体裤', 'Dresses, Rompers & Jumpsuits': '连衣裙、连体短裤与连体裤', 'Earrings & Piercings': '耳环与穿孔',
 'Eyewear': '眼镜', 'Facial Hair': '胡须', 'Facial Hair Color': '胡须颜色', 'Footwear': '鞋类', 'Gilets': '马甲', 'Gloves': '手套',
 'Grillz': '牙套', 'Hair Color': '发色', 'Hairstyles': '发型', 'Headphones & Earbuds': '头戴式与入耳式耳机', 'Headwear': '头饰',
 'Helmets': '头盔', 'Hoodies': '连帽衫', 'Jackets & Blazers': '夹克与西装外套', 'Jackets, Blazers & Shrugs': '夹克、西装外套与短开衫',
 'Leggings & Tights': '紧身裤与连裤袜', 'Makeup': '妆容', 'Masks & Bandanas': '面罩与头巾', 'Nails': '美甲',
 'Necklaces & Chokers': '项链与颈链', 'Other': '其他', 'Outfits': '套装', 'Pants': '长裤', 'Piercings & Earrings': '穿孔与耳环',
 'Rings': '戒指', 'Shirts': '衬衫', 'Shirts & Blouses': '衬衫与女式衬衫', 'Shorts': '短裤', 'Shorts & Swim Shorts': '短裤与泳裤',
 'Skirts': '裙子', 'Skirts & Sarongs': '裙子与沙龙裙', 'Socks': '袜子', 'Sweatshirts': '卫衣', 'Sweatshirts & Sweaters': '卫衣与毛衣',
 'Swim Briefs': '三角泳裤', 'Swimsuits & Bodysuits': '泳衣与连体衣', 'T-Shirts, Tanks & Crop Tops': 'T 恤、背心与短上衣',
 'T-Shirts, Tanks & Long Sleeve Tops': 'T 恤、背心与长袖上衣', 'Tattoos': '纹身', 'Unitards & Coveralls': '紧身连体衣与工装连体服',
 'Watches & Wristwear': '手表与腕饰'}
cats = sorted({v for x in dn.values() for v in x.values()})
for lang, items in (('en-US', loc['en']), ('zh-CN', loc['zh'])):
    p = os.path.join(ldir, lang + '.ini')
    lines = open(p, encoding='utf-8').read().split('\n')
    have_cat = {l.split('=', 1)[0] for l in lines if l.startswith('name.category.')}
    first = next((i for i, l in enumerate(lines) if l.startswith('name.wardrobe_item.')), len(lines))
    kept = [l for l in lines if not l.startswith('name.wardrobe_item.')]
    first = min(first, len(kept))
    new = ['name.wardrobe_item.0X%s=%s' % (k, v.replace('\n', ' ')) for k, v in sorted(items.items())]
    kept[first:first] = new
    add = []
    for c in cats:
        key = 'name.category.' + c
        if key in have_cat: continue
        val = c if lang == 'en-US' else ZH_CAT.get(c)
        if val: add.append('%s=%s' % (key, val))
    if add:
        kept += ['', '# Wardrobe category names for men and for women (0.11.0)'] + add
    open(p, 'w', encoding='utf-8').write('\n'.join(kept))
    print(lang, len(new), 'items,', len(add), 'categories added')
