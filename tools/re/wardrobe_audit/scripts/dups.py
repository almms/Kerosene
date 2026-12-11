import json,collections as C
from load import W,res
d=json.load(open('dec.json'))
X={x['id']:x for x in W}
STAGES={'Outline','Shaded','Colored'}
for i,v in d.items():
    L=X[i]['labels']
    a=res((L.get('00DCA6E6') or [None])[0]); b=res((L.get('1E32A1BB') or [None])[0])
    v['tattoo_swap']=False
    if v['category']=='Tattoos' and a in STAGES and b and b!=a:
        v['new_name']=b; v['new_var']=a; v['tattoo_swap']=True
json.dump(d,open('dec.json','w'),indent=0)
def groups(view,before):
    G=C.defaultdict(list)
    for i,v in d.items():
        gen=v['old_gender'] if before else v['gender']
        if gen not in (view,'u'): continue
        cat=v['old_cat'] if before else v['category']
        n=v['old_name'] if before else v['new_name']; va=v['old_var'] if before else v['new_var']
        if not n: continue
        G[(cat,n,va or '')].append(i)
    return {k:l for k,l in G.items() if len(l)>1}
if __name__=='__main__':
    for before in (True,False):
        for view in 'mf':
            g=groups(view,before)
            print('before' if before else 'after',view,'dup groups',len(g),'items',sum(len(l) for l in g.values()), C.Counter(k[0] for k in g).most_common(12))
