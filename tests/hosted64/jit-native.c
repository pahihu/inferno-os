/* Execute encoder output on hosted ARM64 independently of the Dis scheduler. */
#include <stdio.h>
#include <sys/mman.h>
#ifdef __APPLE__
#include <pthread.h>
#include <libkern/OSCacheControl.h>
#endif
#include <math.h>
#include "lib9.h"
#include "isa.h"
#include "interp.h"
#include "jit-arm64-emit.h"

static uint *code;
static size_t codesize;
static uintptr frame[32], data[32];
static int fails;

static void
check(int ok, char *what)
{
	if(!ok){
		fprintf(stderr, "JIT native: %s\n", what);
		fails++;
	}
}

static uintptr
run(Inst *i)
{
	JitEmit e;
	uintptr (*fn)(uchar*, uchar*);
	if(!jitemit(i, &e)){
		check(0, "missing native lowering");
		return 0;
	}
#ifdef __APPLE__
	pthread_jit_write_protect_np(0);
#else
	if(mprotect(code, codesize, PROT_READ|PROT_WRITE) < 0){
		check(0, "mprotect RW");
		return 0;
	}
#endif
	code[0] = 0xd503245fU;
	memmove(code+1, e.w, e.n*sizeof(uint));
	code[e.n+1] = 0xd65f03c0U;
#ifdef __APPLE__
	pthread_jit_write_protect_np(1);
	sys_icache_invalidate(code, (e.n+2)*sizeof(uint));
#else
	if(mprotect(code, codesize, PROT_READ|PROT_EXEC) < 0){
		check(0, "mprotect RX");
		return 0;
	}
	__builtin___clear_cache((char*)code, (char*)(code+e.n+2));
#endif
	fn = (uintptr(*)(uchar*, uchar*))code;
	return fn((uchar*)frame, (uchar*)data);
}

static uintptr
bits(double d)
{
	uintptr u;
	memmove(&u, &d, sizeof u);
	return u;
}

int
main(void)
{
	Inst i;
	uintptr got;
	uint branches[] = { IBEQF, IBNEF, IBLTF, IBLEF, IBGTF, IBGEF };
	int expected[] = { 0, 1, 0, 0, 0, 0 };
	int k;
#ifdef __APPLE__
	codesize = 16384;
	if(!pthread_jit_write_protect_supported_np()){
		fprintf(stderr, "JIT native: MAP_JIT unsupported\n");
		return 1;
	}
	code = mmap(nil, codesize, PROT_READ|PROT_WRITE|PROT_EXEC,
		MAP_PRIVATE|MAP_ANON|MAP_JIT, -1, 0);
#else
	long pagesize = sysconf(_SC_PAGESIZE);
	if(pagesize <= 0)
		return 1;
	codesize = pagesize;
	code = mmap(nil, codesize, PROT_NONE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
#endif
	if(code == MAP_FAILED){
		perror("JIT mmap");
		return 1;
	}
	memset(&i, 0, sizeof i);
	i.add = SRC(AMP)|DST(AFP)|AXINF;
	i.s.ind = 16;
	i.d.ind = 64;
	i.reg = 72;
	frame[9] = 29;
	data[2] = 3;
	i.op = ISHLW;
	check(run(&i) == 1 && frame[8] == 232, "left shift");
	data[2] = 64;
	check(run(&i) == 0 && frame[8] == 232, "oversize shift does not write");
	data[2] = 3;
	frame[9] = (uintptr)-29;
	i.op = ISHRW;
	check(run(&i) == 1 && frame[8] == (uintptr)-4, "signed shift");
	i.op = ILSRW;
	check(run(&i) == 1 && frame[8] == ((uintptr)-29 >> 3), "logical shift");
	i.op = ISHLB;
	((uchar*)frame)[72] = 200;
	check(run(&i) == 1 && ((uchar*)frame)[64] == 64, "byte shift");
	data[2] = 256;
	check(run(&i) == 0 && ((uchar*)frame)[64] == 64, "byte count is full word");

	frame[9] = (uintptr)-29;
	data[2] = 7;
	i.op = IDIVW;
	check(run(&i) == 1 && frame[8] == (uintptr)-4, "signed divide");
	i.op = IMODW;
	check(run(&i) == 1 && frame[8] == (uintptr)-1, "signed remainder");
	data[2] = 0;
	check(run(&i) == 0 && frame[8] == (uintptr)-1, "zero divisor has no side effects");
	data[2] = (uintptr)-1;
	check(run(&i) == 0 && frame[8] == (uintptr)-1, "signed -1 uses Dis");
	i.op = IMODB;
	((uchar*)data)[16] = 7;
	((uchar*)frame)[72] = 200;
	check(run(&i) == 1 && ((uchar*)frame)[64] == 4, "unsigned byte remainder");

	i.op = ICVTSW;
	data[2] = 0xff80;
	check((run(&i), frame[8]) == (uintptr)-128, "signed short conversion");
	i.op = ICVTWS;
	data[2] = 0x12345678;
	run(&i);
	check(((ushort*)frame)[32] == 0x5678, "truncate to short");

	i.op = IADDF;
	data[2] = bits(2.0);
	frame[9] = bits(3.0);
	run(&i);
	check(frame[8] == bits(5.0), "real addition");
	i.op = ISUBF;
	run(&i);
	check(frame[8] == bits(1.0), "real subtraction order");
	i.op = ICVTWF;
	data[2] = (uintptr)-29;
	run(&i);
	check(frame[8] == bits(-29.0), "signed conversion to real");

	i.add = SRC(AMP)|DST(AIMM)|AXINF;
	i.op = IBLTW;
	data[2] = (uintptr)-1;
	frame[9] = 1;
	check(run(&i) == 1, "signed branch taken");
	data[2] = 2;
	check(run(&i) == 0, "signed branch not taken");
	i.op = IBGTB;
	((uchar*)data)[16] = 200;
	((uchar*)frame)[72] = 127;
	check(run(&i) == 1, "unsigned branch");
	i.op = IJMP;
	check(run(&i) == 1, "unconditional branch");
	data[2] = bits(NAN);
	frame[9] = bits(2.0);
	for(k = 0; k < nelem(branches); k++){
		i.op = branches[k];
		got = run(&i);
		check(got == expected[k], "unordered real comparison");
	}
	data[2] = bits(1.0);
	i.op = IBLTF;
	check(run(&i) == 1, "ordered real comparison");
	munmap(code, codesize);
	if(fails)
		return 1;
	printf("HOSTED64-ARM64-NATIVE-ENCODER PASS\n");
	return 0;
}
