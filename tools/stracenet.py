#!/usr/bin/env python3
"""Extract TCP socket payloads from an strace -xx log (one process) as a direction-tagged hex dump.
usage: stracenet.py LOG [fd]   -- prints every send/recv/read/write on INET socket fds."""
import re, sys
log=open(sys.argv[1]).read().splitlines()
want=set(sys.argv[2:])
inet=set()
pat=re.compile(r'^(\d+)\s+(\w+)\((\d+),\s*"((?:\\x[0-9a-f]{2})*)"(?:\.\.\.)?,\s*(\d+)(?:,.*)?\)\s*=\s*(-?\d+)')
sock=re.compile(r'^(\d+)\s+socket\(AF_INET,\s*SOCK_STREAM.*=\s*(\d+)')
acc=re.compile(r'^(\d+)\s+accept\((\d+),.*=\s*(\d+)')
conn=re.compile(r'^(\d+)\s+connect\((\d+),.*sin_port=htons\((\d+)\).*inet_addr\("([^"]*)"\)')
close=re.compile(r'^(\d+)\s+close\((\d+)\)')
def unx(s): return bytes(int(h,16) for h in re.findall(r'\\x([0-9a-f]{2})',s))
for l in log:
    m=sock.match(l)
    if m: inet.add(m.group(2)); continue
    m=acc.match(l)
    if m: inet.add(m.group(3)); print(f"--- accept on fd {m.group(2)} -> fd {m.group(3)}"); continue
    m=conn.match(l)
    if m: print(f"--- connect fd {m.group(2)} -> {unx(m.group(4)).decode('latin1')}:{m.group(3)}"); continue
    m=pat.match(l)
    if not m: continue
    pid,call,fd,hexs,ln,ret=m.groups()
    if fd not in inet: continue
    if want and fd not in want: continue
    if int(ret)<=0: continue
    data=unx(hexs)[:int(ret)]
    d="<<RECV" if call in ("recv","read","recvfrom") else ">>SEND"
    print(f"{d} fd={fd} len={ret}")
    for i in range(0,len(data),16):
        chunk=data[i:i+16]
        print(f"   {i:04x}  {chunk.hex(' '):48s}  {''.join(chr(b) if 32<=b<127 else '.' for b in chunk)}")
