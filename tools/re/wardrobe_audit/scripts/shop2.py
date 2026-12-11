import json,collections as C
from text import T
from load import *
ids={int(x['id'],16):x for x in W}
d=json.load(open('/home/claude/re/out/categorize/scratch/catalog_shop_sp.json'))
def tn(h): return T[h][0][0] if h in T else '#%08X'%h
SHOP=C.defaultdict(list)  # item -> list of (top, sub, section)
for s in d['e85aa04f']:
  for e in s['a8a86a60']: SHOP['%08X'%e['d3b360c4']].append(('%08X'%s['e9806307'],None,tn(e['c4fe8af4']),'a'))
for s in d['1c51e604']:
  for k in ('a8a86a60','f7ca4011'):
    for e in s[k]: SHOP['%08X'%e['d3b360c4']].append(('%08X'%s['3165b05d'],'%08X'%s['e9806307'],tn(e['c4fe8af4']),k[0]))
JS={'39C5D33F','584369CB','50D3744E','5552F91C','18A93C8A','E4E0F6F0','E993EC0D'}
LS={'9D28EA9C','D1F7F979','1546FB62','3C360116','78A16518','DBA0DF4B','F5244559','817A7937'}
def who(i):
  s=set(t for t,_,_,_ in SHOP.get(i,[]))
  j=bool(s&JS); l=bool(s&LS)
  return 'b' if j and l else 'm' if j else 'f' if l else '-'
