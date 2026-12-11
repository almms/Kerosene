import json,gzip,re,sys
from jo import joaat
d=json.load(open('/home/claude/re/catalog_all.json'))
w=[x for x in d if x['cls'] in('C2286F01','B9B40A57')]
targets=set()
for x in d:
    for t in x['tags']:
        a,b=t.split(':'); targets.add(int(a,16)); targets.add(int(b,16))
    targets.add(int(x['type'],16)); targets.add(int(x['cls'],16))
    for k in x['labels']: targets.add(int(k,16))
words=set()
for line in gzip.open('/home/claude/re/tools/bin/names.txt.gz','rt',errors='ignore'):
    p=line.split('\t')[0].strip()
    if not p or p.startswith('#'): continue
    words.add(p)
    b=p.rsplit('/',1)[-1]; words.add(b); words.add(b.rsplit('.',1)[0])
    for tok in re.split(r'[/\\.\s]',p): words.add(tok)
    toks=re.split(r'[^a-zA-Z0-9]',p)
    for i in range(len(toks)):
        for j in range(i+1,min(len(toks),i+4)+1):
            words.add('_'.join(toks[i:j]))
# English text
import glob
for f in glob.glob('/home/claude/re/en/*.json'):
    try: t=json.load(open(f))
    except: continue
    vals=t.values() if isinstance(t,dict) else []
    for v in vals:
        if isinstance(v,str) and len(v)<60:
            words.add(v); words.add(v.replace(' ','_')); words.add(v.replace(' ',''))
print('words',len(words),file=sys.stderr)
res={}
for wd in words:
    h=joaat(wd)
    if h in targets: res.setdefault('%08X'%h,set()).add(wd.lower())
json.dump({k:sorted(v) for k,v in res.items()},open('resolved.json','w'),indent=0)
print(len(res),'of',len(targets))
