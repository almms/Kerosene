import json,collections as C
from load import W
d=json.load(open('dec_final.json')); X={x['id']:x for x in W}
order=[]
import re
src=open('/home/claude/re/tools/re/gen_wardrobe.py').read()
for k in re.findall(r"0x[0-9a-f]+,'([^']+)',\d",src):
    if k not in order: order.append(k)
B=C.defaultdict(C.Counter); A=C.defaultdict(C.Counter)
for i,v in d.items():
    B[v['old_cat']][v['old_gender']]+=1; A[v['category']][v['gender']]+=1
def vis(c,g): return c[g]+c['u']
lines=['| Category key | before m | before f | before u | after m | after f | after u | Jason sees before→after | Lucia sees before→after |','|---|---:|---:|---:|---:|---:|---:|---|---|']
for k in order:
    b,a=B[k],A[k]
    lines.append('| %s | %d | %d | %d | %d | %d | %d | %d → %d | %d → %d |'%(k,b['m'],b['f'],b['u'],a['m'],a['f'],a['u'],vis(b,'m'),vis(a,'m'),vis(b,'f'),vis(a,'f')))
tb=C.Counter(); ta=C.Counter()
for k in order: tb+=B[k]; ta+=A[k]
lines.append('| **Total** | %d | %d | %d | %d | %d | %d | %d → %d | %d → %d |'%(tb['m'],tb['f'],tb['u'],ta['m'],ta['f'],ta['u'],vis(tb,'m'),vis(ta,'m'),vis(tb,'f'),vis(ta,'f')))
open('table.md','w').write('\n'.join(lines)+'\n')
print('\n'.join(lines))
# gender change summary by category
gc=C.Counter((v['old_cat'],v['old_gender'],v['gender']) for v in d.values() if v['old_gender']!=v['gender'])
for k,n in sorted(gc.items()): print(k,n)
