import json,collections as C,re
from load import W,res,tags
from shop2 import SHOP
import dups
d=json.load(open('dec.json')); X={x['id']:x for x in W}
OUT='/home/claude/re/out/categorize/'
def secs(i): return sorted(set(s for _,_,s,_ in SHOP.get(i,[]) if not s.startswith('#')))
# Nails long/short as variant
for i,v in d.items():
    if v['category']=='Nails':
        s=secs(i)
        if 'Long Nails' in s: v['new_var']='Long'
        elif 'Short Nails' in s: v['new_var']='Short'
        elif 'Special Nails' in s: v['new_var']='Special'
# duplicate disambiguation (after view, both genders)
dups.d=d
dis={}
for view in 'mf':
    for k,l in dups.groups(view,False).items():
        l=sorted(l,key=lambda i:(0 if secs(i) else 1,i))
        for n,i in enumerate(l[1:],2):
            if i in dis: continue
            base=d[i]['new_var']
            dis[i]=(base+' ' if base else '')+'#%d'%n
for i,s in dis.items(): d[i]['new_var']=s; d[i]['dup']=True
# leftover check
dups.d=d
left={v:len(dups.groups(v,False)) for v in 'mf'}
print('dup groups left',left,'disambiguated',len(dis))
ov={}; rn={}
for i,v in d.items():
    x=X[i]; untagged_cl = x['cls']=='C2286F01' and v['old_gender']=='u'
    e={}
    if v['gender']!=v['old_gender'] or v['category']!=v['old_cat'] or untagged_cl:
        e['gender']=v['gender']; e['category']=v['category']
        why=[]
        if v['gender']!=v['old_gender'] or untagged_cl: why.append('gender: '+v['gwhy'])
        if v['category']!=v['old_cat']:
            why.append('category: '+v['cwhy']); 
            if x['cls']=='C2286F01': e['parts']=v['old_cat']
    if not v['old_name'] and v['new_name']:
        e.setdefault('gender',v['gender']); e.setdefault('category',v['category'])
        e['name']=v['new_name']
        if v['new_var']: e['variant']=v['new_var']
        src='text_en_all.json (story-pack text) label' if not X[i]['labels'] or True else ''
        how='item id is itself a text key in text_en_all.json' if v['old_cat']=='Outfits & Uniforms' and not res((X[i]['labels'].get('1E32A1BB') or [None])[0]) else ("label 1E32A1BB (design) + 00DCA6E6 (stage) resolved in text_en_all.json" if v['tattoo_swap'] else 'its label hash resolves in text_en_all.json (story-pack text)')
        why_n='name: '+how
        e.setdefault('_why',[]) 
    if e:
        w=[]
        if v['gender']!=v['old_gender'] or untagged_cl: w.append('gender: '+v['gwhy'])
        if v['category']!=v['old_cat']: w.append('category: '+v['cwhy']+(' [display move only: keep this piece\'s kPlaces/kParts from "%s"]'%v['old_cat'] if x['cls']=='C2286F01' else ''))
        if 'name' in e: w.append(why_n)
        e.pop('_why',None)
        e['why']='; '.join(w)
        ov[i]=e
    # renames for named items
    if v['old_name']:
        nn,nv=v['new_name'],v['new_var']
        if (nn,nv or None)!=(v['old_name'],v['old_var'] or None):
            r=[]
            if v['tattoo_swap']: r.append("tattoo: design name is label 1E32A1BB, 00DCA6E6 holds only the stage (Outline/Shaded/Colored) - show design first, stage as variant")
            if nn!=v['old_name'] and '~case' in (v['old_name'] or ''): r.append('strip ~case_lower~..~case_end~ markup')
            if v['category']=='Nails' and nv and nv.split(' #')[0] in ('Long','Short','Special') : r.append("nail length from the game's salon section (Long Nails / Short Nails)")
            if v.get('dup'): r.append('identical name+colour as another piece in the same list; numbered (the shop-sold one keeps the plain label)')
            if not v['old_var'] and nv and not r: r.append('colour/variant label resolves in text_en_all.json')
            if not r: r.append('label text resolves differently in text_en_all.json')
            rn[i]={'name':nn,'variant':nv,'was':[v['old_name'],v['old_var']],'why':'; '.join(r)}
json.dump(dict(sorted(ov.items())),open(OUT+'overrides.json','w'),indent=1,ensure_ascii=False)
json.dump(dict(sorted(rn.items())),open(OUT+'renames.json','w'),indent=1,ensure_ascii=False)
json.dump(d,open('dec_final.json','w'))
print('overrides',len(ov),'renames',len(rn))
print(C.Counter(tuple(sorted(k for k in e if k in('name','parts'))) for e in ov.values()))
print(C.Counter(r['why'].split(';')[0][:40] for r in rn.values()))
