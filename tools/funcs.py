#!/usr/bin/env python3
"""Function boundary + call graph helper over an objdump -d file.
usage: funcs.py DIS  func ADDR...      -> function containing ADDR, its callers
       funcs.py DIS  callers ADDR      -> callers of function starting at ADDR
       funcs.py DIS  calls ADDR        -> calls made by function at ADDR
       funcs.py DIS  show ADDR         -> disassembly of function containing ADDR"""
import re, sys, bisect
dis=open(sys.argv[1]).read().splitlines()
lines=[]
for l in dis:
    m=re.match(r'\s*([0-9a-f]+):\t(.*)',l)
    if m: lines.append((int(m.group(1),16),m.group(2)))
addrs=[a for a,_ in lines]
starts=[]
for i in range(len(lines)-1):
    a,l=lines[i]
    if l.startswith("push   ebp") and lines[i+1][1].startswith("mov    ebp,esp"):
        starts.append(a)
# also treat targets of calls as starts
calls={}
for a,l in lines:
    m=re.search(r'call\s+([0-9a-f]+) <',l)
    if m: calls.setdefault(int(m.group(1),16),[]).append(a)
starts=sorted(set(starts)|set(calls))
def func_of(addr):
    i=bisect.bisect_right(starts,addr)-1
    return starts[i] if i>=0 else None
def func_end(start):
    i=bisect.bisect_right(starts,start)
    return starts[i] if i<len(starts) else 0xffffffff
cmd=sys.argv[2]
if cmd=="func":
    for x in sys.argv[3:]:
        a=int(x,16); f=func_of(a)
        print(f"{x}: in function {f:#x} (callers: {[hex(c) for c in calls.get(f,[])]})")
elif cmd=="callers":
    f=int(sys.argv[3],16)
    for c in calls.get(f,[]): print(f"{c:#x} in {func_of(c):#x}")
elif cmd=="calls":
    f=int(sys.argv[3],16); e=func_end(f)
    for a,l in lines:
        if f<=a<e:
            m=re.search(r'call\s+([0-9a-f]+) <([^>]*)>',l)
            if m: print(f"{a:#x}: call {int(m.group(1),16):#x} {m.group(2) if '@plt' in m.group(2) else ''}")
elif cmd=="show":
    a=int(sys.argv[3],16); f=func_of(a); e=func_end(f)
    for a2,l in lines:
        if f<=a2<e: print(f"{a2:x}:\t{l}")
