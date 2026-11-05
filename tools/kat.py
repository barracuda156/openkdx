import gdb
gdb.execute("set pagination off"); gdb.execute("set confirm off")
gdb.execute("break *0x8091a5c")   # main
gdb.execute("run")
# allocate scratch in the inferior
buf = int(gdb.parse_and_eval('(void*)malloc(0x4000)'))
ctx = buf; key = buf+0x2000; inb = buf+0x2100; outb = buf+0x2200
inf = gdb.selected_inferior()
def wr(a,b): inf.write_memory(a,b)
def rd(a,n): return bytes(inf.read_memory(a,n))
import struct
# Standard Twofish ECB KAT, 256-bit all-zero key, all-zero plaintext
wr(key, b"\x00"*32); wr(inb, b"\x00"*16); wr(outb, b"\x00"*16)
gdb.execute(f"call (void)((void(*)(void*,void*)) 0x8062840)({ctx}, {key})")
gdb.execute(f"call (void)((void(*)(void*,void*,void*)) 0x806565c)({ctx}, {inb}, {outb})")
print("KAT 256-zero/zero  binary =", rd(outb,16).hex())
print("standard Twofish   expect = 57ff739d4dc92c1bd7fc01700cc8216f")
# second KAT: 128-bit all-zero key
wr(key, b"\x00"*16)
gdb.execute(f"call (void)((void(*)(void*,void*)) 0x8062840)({ctx}, {key})")
# NOTE: setkey reads key length? it may be fixed 32. skip.
gdb.execute("kill")
gdb.execute("quit")
