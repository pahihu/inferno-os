/* Execute the Win64 encoder with the Microsoft ABI, even on Linux AMD64.
 * On Windows also exercise the production executable-memory implementation. */
#include <stdio.h>
#ifndef _WIN64
#include <sys/mman.h>
#endif
#include "lib9.h"
#include "isa.h"
#include "interp.h"
#include "jit-amd64-emit.h"

#ifdef _WIN64
#include "jit-winmem.h"
#endif

typedef uintptr (__attribute__((ms_abi)) *Fn)(uchar*, uchar*);
static uintptr frame[32], data[32];
static uchar *code;
static usize pagesize;
static int fails;

static void
check(int ok, char *message)
{
	if(!ok){
		fprintf(stderr, "Win64 JIT: %s\n", message);
		fails++;
	}
}

static uintptr
run(Inst *inst, int n)
{
	JitEmit e;
	uchar buf[512] = {0xf3, 0x0f, 0x1e, 0xfa}, *p = buf+4;
	int k;

	for(k = 0; k < n; k++){
		if(!jitemit(inst+k, &e)){
			check(0, "missing native lowering");
			return 0;
		}
		memmove(p, e.w, e.n);
		p += e.n;
	}
	*p++ = 0xc3;
#ifdef _WIN64
	if(!winjitpublish(code, pagesize, buf, p-buf)){
		check(0, "publish RX");
		return 0;
	}
#else
	if(mprotect(code, pagesize, PROT_READ|PROT_WRITE) != 0){
		check(0, "publish RW");
		return 0;
	}
	memmove(code, buf, p-buf);
	if(mprotect(code, pagesize, PROT_READ|PROT_EXEC) != 0){
		check(0, "publish RX");
		return 0;
	}
#endif
	{
		uintptr r = ((Fn)code)((uchar*)frame, (uchar*)data);
#ifdef _WIN64
		check(winjitdecommit(code, pagesize), "decommit");
#endif
		return r;
	}
}

int
main(void)
{
	Inst i[2];
	JitEmit e;
	uintptr v = 0x123456789abcdef0ULL;
#ifdef _WIN64
	pagesize = winjitpagesize();
	code = winjitreserve(pagesize);
	if(code == nil) return 1;
#else
	pagesize = sysconf(_SC_PAGESIZE);
	code = mmap(nil, pagesize, PROT_NONE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
	if(code == MAP_FAILED) return 1;
#endif
	memset(i, 0, sizeof i);
	i[0].op = IMOVW;
	i[0].add = SRC(AIMM)|DST(AFP);
	i[0].s.imm = v;
	i[0].d.ind = 64;
	i[1].op = IADDW;
	i[1].add = SRC(AMP)|DST(AFP)|AXINF;
	i[1].s.ind = 16;
	i[1].d.ind = 72;
	i[1].reg = 64;
	data[2] = 9;
	run(i, 2);
	check(frame[8] == v && frame[9] == v+9, "full-width immediate and live frame/module registers");

	i[0] = i[1];
	i[0].d.ind = 64;
	i[0].reg = 72;
	frame[9] = (uintptr)-29;
	data[2] = 3;
	i[0].op = ISHRW;
	check(run(i, 1) == 1 && frame[8] == (uintptr)-4, "signed shift");
	i[0].op = ILSRW;
	check(run(i, 1) == 1 && frame[8] == ((uintptr)-29 >> 3), "unsigned shift");
	i[0].op = ISHLB;
	((uchar*)frame)[72] = 200;
	check(run(i, 1) == 1 && ((uchar*)frame)[64] == 64, "byte shift");
	data[2] = 256;
	check(run(i, 1) == 0 && ((uchar*)frame)[64] == 64, "wide count fallback");
	frame[9] = (uintptr)-29;
	data[2] = 7;
	i[0].op = IDIVW;
	check(run(i, 1) == 1 && frame[8] == (uintptr)-4, "signed division");
	i[0].op = IMODW;
	check(run(i, 1) == 1 && frame[8] == (uintptr)-1, "signed remainder");
	i[0].add = SRC(AMP)|DST(AMP)|AXINF;
	i[0].d.ind = 32;
	check(run(i, 1) == 1 && data[4] == (uintptr)-1, "module base restored after division");
	i[0].add = SRC(AMP)|DST(AFP)|AXINF;
	i[0].d.ind = 64;
	data[2] = 0;
	check(run(i, 1) == 0 && frame[8] == (uintptr)-1, "zero divisor fallback");
	data[2] = (uintptr)-1;
	check(run(i, 1) == 0 && frame[8] == (uintptr)-1, "signed -1 fallback");
	i[0].op = IMODB;
	((uchar*)data)[16] = 7;
	((uchar*)frame)[72] = 200;
	check(run(i, 1) == 1 && ((uchar*)frame)[64] == 4, "unsigned byte remainder");

	i[0].op = IMULW;
	frame[9] = 1ULL<<40;
	data[2] = 7;
	run(i, 1);
	check(frame[8] == (7ULL<<40), "64-bit multiply");
	i[0].op = ICVTSW;
	data[2] = 0xff80;
	run(i, 1);
	check(frame[8] == (uintptr)-128, "signed short conversion");
	i[0].op = ICVTWS;
	data[2] = 0x12345678;
	run(i, 1);
	check(((ushort*)frame)[32] == 0x5678, "truncate to short");

	i[0].op = IBLTW;
	i[0].add = SRC(AMP)|DST(AIMM)|AXINF;
	data[2] = (uintptr)-1;
	frame[9] = 1;
	check(run(i, 1) == 1, "signed branch taken");
	data[2] = 2;
	check(run(i, 1) == 0, "signed branch not taken");
	i[0].op = IBGTB;
	((uchar*)data)[16] = 200;
	((uchar*)frame)[72] = 127;
	check(run(i, 1) == 1, "unsigned branch");
	i[0].op = IJMP;
	check(run(i, 1) == 1, "unconditional branch");
	i[0].op = IADDF;
	check(!jitemit(i, &e), "floating-point boundary");
	i[0].op = IFRAME;
	check(!jitemit(i, &e), "frame allocation boundary");
	i[0].op = IMOVW;
	i[0].add = SRC(AIMM)|DST(AFP);
	i[0].d.ind = 0;
	check(!jitemit(i, &e), "frame header store rejected");
	if(fails) return 1;
	puts("HOSTED64-WIN-AMD64-NATIVE-ABI PASS");
	return 0;
}
