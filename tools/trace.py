# gdb python tracer for KDX binaries: logs Twofish/SHA-1 calls and socket I/O with plaintext.
import gdb, os, struct, time
LOG = open(os.environ.get("KDX_TRACE_LOG", "trace.log"), "a", buffering=1)
A = {k: int(v, 16) for k, v in (kv.split("=") for kv in os.environ["KDX_ADDRS"].split(","))}
T0 = time.time()
def log(s): LOG.write(f"{time.time()-T0:8.3f} {s}\n")
def u32(addr): return struct.unpack("<I", bytes(gdb.selected_inferior().read_memory(addr, 4)))[0]
def mem(addr, n): return bytes(gdb.selected_inferior().read_memory(addr, n))
def esp(): return int(gdb.parse_and_eval("$esp"))
def args(n): return [u32(esp() + 4 * i) for i in range(n + 1)]  # [retaddr, a1, a2, ...]
def hx(b): return b.hex()
def dump(b, pre="      "):
    out=[]
    for i in range(0, len(b), 16):
        c=b[i:i+16]; out.append(f"{pre}{i:04x}  {c.hex(' '):48s}  {''.join(chr(x) if 32<=x<127 else '.' for x in c)}")
    return "\n".join(out)

class Fin(gdb.FinishBreakpoint):
    def __init__(self, fn, frame): super().__init__(frame, internal=True); self.fn = fn
    def stop(self):
        try: self.fn(int(self.return_value) if self.return_value is not None else None)
        except Exception as e: log(f"finish err {e}")
        return False
    def out_of_scope(self): pass

class Hook(gdb.Breakpoint):
    def __init__(self, name, addr, fn): super().__init__(f"*{addr:#x}", internal=True); self.name=name; self.fn=fn
    def stop(self):
        try: self.fn(self)
        except Exception as e: log(f"{self.name} err {e}")
        return False

def on_setkey(bp):
    r, ctx, key = args(2)
    log(f"TWOFISH_SETKEY ctx={ctx:#x} from={r:#x} key={hx(mem(key,32))}")
def on_encrypt(bp):
    r, ctx, i, o = args(3); inp = mem(i, 16)
    def fin(rv): log(f"TWOFISH_ENC ctx={ctx:#x} from={r:#x} in={hx(inp)} out={hx(mem(o,16))}")
    Fin(fin, gdb.newest_frame())
def on_decrypt(bp):
    r, ctx, i, o = args(3); inp = mem(i, 16)
    def fin(rv): log(f"TWOFISH_DEC ctx={ctx:#x} from={r:#x} in={hx(inp)} out={hx(mem(o,16))}")
    Fin(fin, gdb.newest_frame())
def on_sha1(bp):
    r, d, n, o = args(3); data = mem(d, n)
    def fin(rv): log(f"SHA1 from={r:#x} len={n} out={hx(mem(o,20))}\n{dump(data)}")
    Fin(fin, gdb.newest_frame())
def on_send(bp):
    r, fd, buf, n, fl = args(4); data = mem(buf, n)
    log(f"SEND fd={fd} len={n} from={r:#x}\n{dump(data)}")
def on_recv(bp):
    r, fd, buf, n, fl = args(4)
    def fin(rv):
        if rv is not None and rv > 0: log(f"RECV fd={fd} len={rv} from={r:#x}\n{dump(mem(buf, rv))}")
    Fin(fin, gdb.newest_frame())
def on_generic(name):
    def f(bp):
        a = args(4); log(f"{name} from={a[0]:#x} args={[hex(x) for x in a[1:]]}")
    return f

gdb.execute("set pagination off"); gdb.execute("set confirm off")
gdb.execute("handle SIGPIPE nostop noprint pass"); gdb.execute("handle SIGUSR1 nostop noprint pass")
for name, fn in [("setkey", on_setkey), ("encrypt", on_encrypt), ("decrypt", on_decrypt), ("sha1", on_sha1), ("send", on_send), ("recv", on_recv)]:
    if name in A: Hook(name, A[name], fn)
for k in A:
    if k.startswith("g_"): Hook(k, A[k], on_generic(k))
log("tracer armed: " + ", ".join(f"{k}={v:#x}" for k, v in A.items()))
gdb.execute("run")
log("inferior exited")
