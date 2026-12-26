/* Makes an i386 program listen on 127.0.0.1 only: a bind() to any IPv4
   address goes to the loopback address instead. Build and use:

     gcc -m32 -shared -fPIC -nostdlib -O1 -o bindlo.so research/bindlo.c
     LD_PRELOAD=$PWD/bindlo.so research/run32.sh ./KDXServer.lexe

   It needs no 32-bit C library to build. */

struct in4 {
	unsigned short family;
	unsigned short port;
	unsigned char addr[4];
	char zero[8];
};

extern int *__errno_location(void);

int bind(int fd, const void *addr, unsigned len)
{
	struct in4 local;
	unsigned long args[3];
	int ret;

	if (len >= sizeof local && ((const struct in4 *)addr)->family == 2) {
		local = *(const struct in4 *)addr;
		local.addr[0] = 127;
		local.addr[1] = 0;
		local.addr[2] = 0;
		local.addr[3] = 1;
		addr = &local;
	}
	args[0] = (unsigned long)fd;
	args[1] = (unsigned long)addr;
	args[2] = len;
	/* socketcall(SYS_BIND, args) */
	__asm__ volatile("int $0x80" : "=a"(ret) : "a"(102), "b"(2), "c"(args) : "memory");
	if (ret < 0) {
		*__errno_location() = -ret;
		return -1;
	}
	return ret;
}
