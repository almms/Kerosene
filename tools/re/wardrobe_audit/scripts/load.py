import json
from text import T
d=json.load(open('/home/claude/re/catalog_all.json'))
W=[x for x in d if x['cls'] in('C2286F01','B9B40A57')]
M,F='BA83522E','207EC4AF'
def g(x):
  t=[a.split(':')[0] for a in x['tags']]
  return 'm' if M in t else 'f' if F in t else 'u'
def res(s):
  if s and s.startswith('0x'):
    h=int(s,16); return T[h][0][0] if h in T else None
  return s
def raw_nm(x):
  L=x['labels']; n=(L.get('00DCA6E6') or L.get('1E32A1BB') or [None])[0]
  if n and n.startswith('0x'): n=None
  return n
def nm(x):
  L=x['labels']
  for k in ('00DCA6E6','1E32A1BB'):
    for s in L.get(k,[]):
      r=res(s)
      if r: return r
  return None
def nm2(x):  # 1E32A1BB resolved
  for s in x['labels'].get('1E32A1BB',[]):
    r=res(s)
    if r: return r
def var(x):
  v=(x['labels'].get('73186832') or [None])[0]
  return res(v)
def raw_var(x):
  v=(x['labels'].get('73186832') or [None])[0]
  if v and v.startswith('0x'): v=None
  return v
def tags(x): return [t for t in x['tags'] if not t.startswith(M) and not t.startswith(F)]
def show(x): return '%s %s %-1s %-40s | %-28s | %s'%(x['id'],x['type'],g(x),nm(x),var(x),' '.join(tags(x)))
