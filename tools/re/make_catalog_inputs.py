"""Inputs for gen_wardrobe2.py (0.11.0), from files extracted with vicerpf:
  cat/catalog_sp.zmt                      -> items.json (cat.py) and cat_sp.json (dec.py, root 756e62e7)
  data.rpf/8410e9bb60b98d7e.rpf           English text, base game     (vicerpf convert -> JSON folder)
  story000.rpf/4c1f373f979f756c.rpf       English text, story pack    (253,786 more strings: 120 wardrobe names)
  data.rpf/41ae4b784153eee6.rpf, story000.rpf/0405099303746447.rpf   Simplified Chinese, base and story
usage: python3 make_catalog_inputs.py items.json cat_sp.json EN_DIR[,EN_DIR] ZH_DIR[,ZH_DIR] OUT_DIR
writes OUT_DIR/catalog_all.json, labels_raw.json, text_en_all.json, text_zh_all.json"""
import glob, json, os, sys
items, catsp, en_dirs, zh_dirs, out = sys.argv[1:6]
def texts(dirs):
    T = {}
    for d in dirs.split(','):
        for f in glob.glob(os.path.join(d, '**', '*.json'), recursive=True):
            try:
                for k, v in json.load(open(f, encoding='utf-8')).items():
                    if k.lower().startswith('0x'): T['0x' + k[2:].upper()] = v
            except Exception: pass
    return T
EN, ZH = texts(en_dirs), texts(zh_dirs)
raw = {}
for e in json.load(open(catsp))['50b297c8']:
    raw['%08X' % e['6098a50e']] = {'%08X' % f['3165b05d']: ['0x%08X' % h for h in f['33429e55']] for f in e['063fa3f2']['c9b8217d']}
H = lambda x: '%08X' % x
cat = []
for it in json.load(open(items)):
    L = {k: [EN.get(h, h) for h in v] for k, v in raw.get(H(it['id']), {}).items()}
    cat.append(dict(id=H(it['id']), cls=H(it['h16']), type=H(it['h12']), tags=['%s:%s' % (H(a), H(b)) for a, b in it['tags']],
                    comp=[['%X' % a, H(b)] for a, b in it['comp']], h40=H(it['h40']), labels=L))
os.makedirs(out, exist_ok=True)
json.dump(cat, open(os.path.join(out, 'catalog_all.json'), 'w'))
json.dump(raw, open(os.path.join(out, 'labels_raw.json'), 'w'))
json.dump(EN, open(os.path.join(out, 'text_en_all.json'), 'w'), ensure_ascii=False)
json.dump(ZH, open(os.path.join(out, 'text_zh_all.json'), 'w'), ensure_ascii=False)
print(len(cat), 'items,', len(EN), 'English and', len(ZH), 'Chinese strings')
