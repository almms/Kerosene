"""Item names from catalog_sp's label map (cat_sp.json 50b297c8) resolved with text_en_all.json (base + story text)."""
import json
RE='/home/claude/re'
_T=None
def text():
    global _T
    if _T is None:
        t=json.load(open(RE+'/text_en_all.json'))
        _T={}
        for k,v in t.items():
            try: _T[int(k,16)]=v
            except ValueError: pass
    return _T
def item_labels():
    T=text(); c=json.load(open(RE+'/cat_sp.json'))
    out={}
    for e in c['50b297c8']:
        lab={}
        for l in e['063fa3f2']['c9b8217d']:
            lab['%08X'%l['3165b05d']]=[T.get(v,'0x%08X'%v) for v in l['33429e55']]
        out[e['6098a50e']]=lab
    return out
def name_of(lab):
    for k in ('00DCA6E6','1E32A1BB'):
        v=lab.get(k)
        if v and not v[0].startswith('0x'): return v[0]
    return None
def variant_of(lab):
    v=lab.get('73186832')
    if v and not v[0].startswith('0x'): return v[0]
    return None
