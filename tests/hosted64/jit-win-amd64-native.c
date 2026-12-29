/* Execute the Win64 encoder with the Microsoft ABI, even on Linux AMD64.
 * On Windows also exercise the production executable-memory implementation. */
#include <stdio.h>
#include <math.h>
#include <xmmintrin.h>
#ifndef _WIN64
#include <sys/mman.h>
#include <signal.h>
#endif
#include "lib9.h"
#include "isa.h"
#ifndef AMD64_HYBRID_TEST
#define AMD64_HYBRID_TEST 1 /* use the production AMD64 dispatch register layout */
#endif
#include "interp.h"
#include "jit-amd64-emit.h"

#ifdef _WIN64
#include "jit-winmem.h"
#endif

typedef uintptr (__attribute__((ms_abi)) *Fn)(uchar*, uchar*, JitHelper, REG*);
static REG regs;
#define faultpc (regs.PC)
static uintptr frame[32], data[32];
static uchar *code;
static usize pagesize;
static int fails;
static int helpercalls, bindmovp, bindmframe, bindmcall, inlinemframe;
static int callbudget, callhandoff, entrybudget = 8;
static int retcalls, retbudget, rethandoff, bindret;
static int framecalls, callcalls;
static int localframecalls, bindframe;
static Module *inlineframemodule;
static int localcallcalls, bindcall, localcallbudget, direct;
static void **localcallsrc;
static Inst **localcalldst;
static WORD *localframesrc;
static void **localframedst;
static WORD localframeindex;
static void **callsrc;
static Modlink **calldst;
static WORD *callmid, callindex;
static Inst *calltarget, *callreturn;
static Modlink **framesrc;
static void **framedst;
static WORD *framemid, frameindex;
static WORD **helpersrc, **helperdst;

static uintptr __attribute__((ms_abi))
testmovp(WORD **src, WORD **dst)
{
	helpercalls++;
	helpersrc = src;
	helperdst = dst;
	*dst = *src;
	return 0;
}

/* Use a fake frame result to test the encoder/ABI independently of
 * the runtime allocator. A nil middle slot carries a signed immediate. */
static uintptr __attribute__((ms_abi))
testmframe(Modlink **src, void **dst, WORD *middle, WORD immediate)
{
	framecalls++;
	framesrc = src;
	framedst = dst;
	framemid = middle;
	frameindex = middle == nil ? immediate : *middle;
	*dst = *src;
	return 0;
}

/* FRAME receives a full-width type-index slot, including immediates. */
static uintptr __attribute__((ms_abi))
testframe(WORD *src, void **dst)
{
	localframecalls++;
	localframesrc = src;
	localframedst = dst;
	localframeindex = *src;
	*dst = data;
	return 0;
}

/* Test the local CALL's slot ABI and caller/callee state. */
static uintptr __attribute__((ms_abi))
testcall(void **src, Inst **dst)
{
	Frame *f = *src;
	localcallcalls++;
	localcallsrc = src;
	localcalldst = dst;
	localcallbudget = regs.IC;
	f->lr = faultpc;
	f->fp = (uchar*)frame;
	regs.FP = (uchar*)f;
	faultpc = *dst;
	return JitTransferred;
}

/* Simulate a transfer through a helper that replaces the public PC. */
static uintptr __attribute__((ms_abi))
testmcall(void **src, Modlink **dst, WORD *middle, WORD immediate)
{
	callcalls++;
	callbudget = regs.IC;
	if(callhandoff)
		regs.IC = 1; /* simulate a builtin/domain switch */
	callreturn = faultpc;
	callsrc = src;
	calldst = dst;
	callmid = middle;
	callindex = middle == nil ? immediate : *middle;
	faultpc = calltarget;
	return JitTransferred;
}

/* Simulate a return that replaces the frame/module PC and can
 * reset the scheduler quantum. No arguments are needed by RET. */
static uintptr __attribute__((ms_abi))
testret(void)
{
	retcalls++;
	retbudget = regs.IC;
	callreturn = faultpc;
	if(rethandoff)
		regs.IC = 1;
	faultpc = calltarget;
	return JitTransferred;
}

static void
check(int ok, char *message)
{
	if(!ok){
		fprintf(stderr, "Win64 JIT: %s\n", message);
		fails++;
	}
}

static uintptr
runfrom(Inst *inst, int n, int start)
{
	JitEmit e, fast;
	JitCache cache, next, reload[JitBlockMax];
	int off[JitBlockMax];
	uchar buf[JitBlockMax*(JitMaxBytes+32)+16] = {0xf3, 0x0f, 0x1e, 0xfa}, *p = buf+4;
	int k, prevstore = 0;

	memset(&cache, 0, sizeof cache);
	for(k = 0; k < n; k++){
		if(!(inlinemframe && jitbindinlinemframe(inst+k, &e, testmframe, bindmframe) ||
		     inlineframemodule && jitinlineframe(inst+k, &e, inlineframemodule, testframe, bindframe) ||
		     (direct ? jitemitdirect(inst+k, &e) : jitemit(inst+k, &e)))){
			check(0, "missing native lowering");
			return 0;
		}
		if(bindmovp && (e.features & JitMovp))
			check(jitbindmovp(&e, testmovp), "bind terminal MOVP helper");
		if((e.features & JitFrame) && !(e.features & JitInlineFrame))
			check(jitbindframe(&e, testframe, bindframe), "bind FRAME helper");
		if((e.features & JitMframe) && !(e.features & JitInlineMframe))
			check(jitbindmframe(&e, testmframe, bindmframe), "bind MFRAME helper");
		if((e.features & JitCall) && !direct)
			check(jitbindcall(&e, testcall, bindcall), "bind CALL helper");
		if(e.features & JitMcall)
			check(jitbindmcall(&e, testmcall, bindmcall), "bind MCALL helper");
		if(e.features & JitReturn)
			check(jitbindret(&e, testret, bindret), "bind RET helper");
		memset(&next, 0, sizeof next);
		memset(&reload[k], 0, sizeof reload[k]);
		if(jitfast(inst+k, &fast, &cache, &next, &reload[k])){
			e = fast;
			if(prevstore && jitcanomit(inst+k, &reload[k], &next))
				p -= prevstore;
		}else
			memset(&reload[k], 0, sizeof reload[k]);
		prevstore = e.storelen;
		cache = next;
		off[k] = p-buf-4;
		if(k){
			off[k] = p-buf;
			memcpy(p, buf, 4);
			p += 4;
		}
		memmove(p, e.w, e.n);
		p += e.n;
	}

	if(e.kind != JitBranch){
		*p++ = 0x31; *p++ = 0xc0; /* production non-branch epilogue */
	}
	*p++ = 0xc3;
	if(reload[start].kind){
		int body = off[start];
		off[start] = p-buf;
		jitcachestub(&e, &reload[start], body-off[start]);
		memmove(p, e.w, e.n);
		p += e.n;
	}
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
		uintptr r;
		regs.IC = entrybudget;
		regs.jitprefix = n-start-1;
		r = ((Fn)(code+off[start]))((uchar*)frame, (uchar*)data, testmovp, &regs);
#ifdef _WIN64
		check(winjitdecommit(code, pagesize), "decommit");
#endif
		return r;
	}
}

static uintptr
run(Inst *inst, int n)
{
	return runfrom(inst, n, 0);
}

static uintptr
bits(double d)
{
	uintptr u;
	memmove(&u, &d, sizeof u);
	return u;
}

static void
realtests(void)
{
	Inst i;
	JitEmit e;
	uint saved = _mm_getcsr();
	uint br[] = { IBEQF, IBNEF, IBLTF, IBLEF, IBGTF, IBGEF };
	int expected[] = {0, 1, 0, 0, 0, 0};
	int k;

	/* Mask traps for the stand-alone ABI test; the VM uses its active MXCSR. */
	_mm_setcsr((saved | 0x1f80) & ~0x603f);
	memset(&i, 0, sizeof i);
	i.add = SRC(AMP)|DST(AFP)|AXINF;
	i.s.ind = 16;
	i.d.ind = 64;
	i.reg = 72;
	data[2] = bits(2.0);
	frame[9] = bits(3.0);
	i.op = IADDF;
	check(jitemit(&i, &e) && e.kind == JitLinear, "direct FP arithmetic can join a block");
	run(&i, 1);
	check(frame[8] == bits(5.0) && faultpc == &i+1, "real addition and precise PC");
	i.op = ISUBF;
	run(&i, 1);
	check(frame[8] == bits(1.0), "real subtraction order");
	i.op = IMULF;
	run(&i, 1);
	check(frame[8] == bits(6.0), "real multiplication");
	i.op = IDIVF;
	run(&i, 1);
	check(frame[8] == bits(1.5), "real division order");
	i.op = INEGF;
	data[2] = bits(0.0);
	run(&i, 1);
	check(frame[8] == bits(-0.0), "negative zero");
	i.op = ICVTWF;
	data[2] = (uintptr)-29;
	run(&i, 1);
	check(frame[8] == bits(-29.0), "signed int to real");
	i.op = ICVTLF;
	data[2] = 1ULL<<40;
	run(&i, 1);
	check(frame[8] == bits(1099511627776.0), "big to real");
	i.op = ICVTRF;
	data[2] = 0x3fc00000U; /* float 1.5 */
	run(&i, 1);
	check(frame[8] == bits(1.5), "float to double");
	i.op = ICVTFR;
	data[2] = bits(1.5);
	frame[8] = 0xabababab00000000ULL;
	run(&i, 1);
	check(frame[8] == 0xabababab3fc00000ULL, "double to float, preserve adjacent bytes");
	i.op = IDIVF;
	data[2] = bits(0.0);
	run(&i, 1);
	check(frame[8] == bits(INFINITY) && (_mm_getcsr() & 4), "masked division status");

	{
		Inst pair[2];
		pair[0] = i;
		pair[0].op = IADDF;
		pair[1] = pair[0];
		pair[1].op = IMULF;
		pair[1].reg = 64;
		data[2] = bits(2.0);
		frame[9] = bits(3.0);
		run(pair, 2);
		check(frame[8] == bits(10.0) && faultpc == pair+2, "FP block checkpoint at second instruction");
	}

	i.add = SRC(AMP)|DST(AIMM)|AXINF;
	data[2] = bits(NAN);
	frame[9] = bits(2.0);
	for(k=0; k<nelem(br); k++){
		i.op = br[k];
		check(run(&i, 1) == expected[k], "unordered real comparison");
	}
	data[2] = bits(1.0);
	i.op = IBLTF;
	check(run(&i, 1) == 1, "ordered real less");
	i.op = IBGTF;
	check(run(&i, 1) == 0, "ordered real greater");
	data[2] = bits(2.0);
	i.op = IBEQF;
	check(run(&i, 1) == 1, "real equality");
	_mm_setcsr(saved);
}

static void
conversiontests(void)
{
	Inst i;
	uint csr = _mm_getcsr();
	double values[] = {0.0, -0.0, 0.49999999999999994, -0.49999999999999994,
		0.5, -0.5, 1.5, -1.5, 2.49, -2.49, 1099511627776.5,
		-1099511627776.5};
	int k, r, op;
	volatile double x, rounded;

	memset(&i, 0, sizeof i);
	i.add = SRC(AMP)|DST(AFP);
	i.s.ind = 16;
	i.d.ind = 64;
	for(r = 0; r < 4; r++){
		_mm_setcsr(((csr | 0x1f80) & ~0x603f) | (r<<13));
		for(op = 0; op < 2; op++){
			i.op = op ? ICVTFL : ICVTFW;
			for(k = 0; k < nelem(values); k++){
				x = values[k];
				rounded = x < 0 ? x-0.5 : x+0.5;
				data[2] = bits(x);
				check(run(&i, 1) == 0 && frame[8] == (uintptr)(intptr)rounded,
				      "real conversion matches Dis under active rounding");
			}
			data[2] = bits(INFINITY);
			frame[8] = 123;
			check(run(&i, 1) == JitGuardFailed && frame[8] == 123 && faultpc == &i+1,
			      "infinite conversion fallback");
			data[2] = bits(NAN);
			check(run(&i, 1) == JitGuardFailed && frame[8] == 123, "NaN conversion fallback");
			data[2] = bits(0x1p62);
			check(run(&i, 1) == JitGuardFailed && frame[8] == 123, "large conversion fallback");
		}
	}
	_mm_setcsr(csr);
}

#ifndef _WIN64
/* Exercise a real hardware exception in the middle of a native block. The
 * Windows VM uses its own exception filter; Linux tests the precise PC and
 * the no-replay property using the same emitted Microsoft-ABI instructions. */
static sigjmp_buf fpjump;
static void
fptrap(int sig)
{
	USED(sig);
	siglongjmp(fpjump, 1);
}

static void
realtraptest(void)
{
	struct sigaction act, old;
	static Inst i[2];
	uint csr = _mm_getcsr();

	memset(&act, 0, sizeof act);
	act.sa_handler = fptrap;
	sigemptyset(&act.sa_mask);
	if(sigaction(SIGFPE, &act, &old) != 0){
		check(0, "install FP trap handler");
		return;
	}
	memset(i, 0, sizeof i);
	i[0].op = IADDF;
	i[0].add = SRC(AMP)|DST(AFP)|AXINF;
	i[0].s.ind = 16;
	i[0].d.ind = 64;
	i[0].reg = 80;
	i[1] = i[0];
	i[1].op = IDIVF;
	i[1].s.ind = 24;
	i[1].d.ind = 72;
	i[1].reg = 64;
	data[2] = bits(2.0);
	data[3] = bits(0.0);
	frame[8] = bits(1.0);
	frame[9] = bits(99.0);
	frame[10] = bits(3.0);
	if(sigsetjmp(fpjump, 1) == 0){
		_mm_setcsr(((csr | 0x1f80) & ~0x3fU) & ~(1U<<9));
		run(i, 2);
		_mm_setcsr(csr);
		check(0, "unmasked SSE divide did not trap");
	}else{
		_mm_setcsr(csr);
		check(faultpc == i+2 && frame[8] == bits(5.0) &&
		      frame[9] == bits(99.0), "precise FP fault PC and no partial store");
	}
	sigaction(SIGFPE, &old, nil);
}

static void
indirectbranchtraptest(void)
{
	struct sigaction act, old;
	static Inst i[2];
	void *page;

	page = mmap(nil, pagesize, PROT_NONE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
	if(page == MAP_FAILED){
		check(0, "allocate inaccessible comparison operand");
		return;
	}
	memset(&act, 0, sizeof act);
	act.sa_handler = fptrap;
	sigemptyset(&act.sa_mask);
	if(sigaction(SIGSEGV, &act, &old) != 0){
		check(0, "install indirect branch fault handler");
		munmap(page, pagesize);
		return;
	}
	memset(i, 0, sizeof i);
	i[0].op = IADDW;
	i[0].add = SRC(AIMM)|DST(AFP)|AXNON;
	i[0].s.imm = 1; i[0].d.ind = 80;
	i[1].op = IBGEW;
	i[1].add = SRC(AMP|AIND)|DST(AIMM)|AXIMM;
	i[1].s.i.f = 16; i[1].s.i.s = 0;
	data[2] = (uintptr)page;
	frame[10] = 10;
	if(sigsetjmp(fpjump, 1) == 0){
		run(i, 2);
		check(0, "inaccessible indirect comparison did not fault");
	}else{
		check(faultpc == i+2 && frame[10] == 11,
		      "precise indirect comparison fault PC and no prefix replay");
	}
	sigaction(SIGSEGV, &old, nil);
	munmap(page, pagesize);
}
#endif

static void
arraytests(void)
{
	Inst i;
	JitEmit e;
	Array a;
	Type t;
	uintptr values[8];

	memset(&i, 0, sizeof i);
	memset(&a, 0, sizeof a);
	memset(&t, 0, sizeof t);
	a.len = 4;
	a.data = (uchar*)values;
	a.t = &t;
	t.size = 2*sizeof(uintptr);
	data[2] = (uintptr)&a;
	i.op = IINDX;
	i.add = SRC(AMP)|DST(AFP)|AXINF;
	i.s.ind = 16;
	i.d.ind = 72; /* index input */
	i.reg = 64;   /* pointer output */
	frame[9] = 2;
	check(run(&i, 1) == 0 && frame[8] == (uintptr)&values[4], "generic element stride");
	i.op = IINDL;
	check(run(&i, 1) == 0 && frame[8] == (uintptr)&values[2], "big array index");
	i.op = IINDW;
	check(run(&i, 1) == 0 && frame[8] == (uintptr)&values[2], "word array index");
	i.op = IINDF;
	check(run(&i, 1) == 0 && frame[8] == (uintptr)&values[2], "real array index");
	i.op = IINDB;
	check(run(&i, 1) == 0 && frame[8] == (uintptr)((uchar*)values+2), "byte array index");
	frame[9] = 4;
	check(run(&i, 1) == JitGuardFailed && frame[8] == (uintptr)((uchar*)values+2), "upper bound guard");
	frame[9] = (uintptr)-1;
	check(run(&i, 1) == JitGuardFailed && frame[8] == (uintptr)((uchar*)values+2), "negative index guard");
	data[2] = (uintptr)H;
	check(run(&i, 1) == JitGuardFailed && frame[8] == (uintptr)((uchar*)values+2), "nil array guard");

	/* The VM uses raw interior pointers for array and ADT field addressing. */
	memset(&i, 0, sizeof i);
	i.op = IADDW;
	i.add = SRC(AIND|AMP)|DST(AIND|AFP)|AXNON;
	i.s.i.f = 16; i.s.i.s = 8;
	i.d.i.f = 64; i.d.i.s = 16;
	data[2] = (uintptr)values;
	frame[8] = (uintptr)values;
	values[1] = 12;
	values[2] = 30;
	check(jitemit(&i, &e) && e.kind == JitGuard, "indirect operations guarded");
	check(run(&i, 1) == 0 && values[2] == 42, "indirect read/modify/write");
	data[2] = (uintptr)H;
	check(run(&i, 1) == JitGuardFailed && values[2] == 42, "nil source guard");
	data[2] = (uintptr)values;
	frame[8] = 0;
	check(run(&i, 1) == JitGuardFailed && values[2] == 42, "null destination guard");
	frame[8] = (uintptr)values;
	i.op = IADDF;
	values[1] = bits(2.0);
	values[2] = bits(3.0);
	check(run(&i, 1) == 0 && values[2] == bits(5.0), "indirect real arithmetic");

}

/* The helper must receive resolved slots, not the pointer values, and
 * the exact post-instruction PC. Guards must never enter the helper. */
static void
movptests(void)
{
	Inst i;
	JitEmit e;
	uintptr slots[3];
	int calls;

	memset(&i, 0, sizeof i);
	i.op = IMOVP;
	i.add = SRC(AMP)|DST(AFP)|AXNON;
	i.s.ind = 16;
	i.d.ind = 64;
	data[2] = (uintptr)slots;
	frame[8] = (uintptr)H;
	check(jitemit(&i, &e) && e.kind == JitSingle, "movp standalone helper");
	check(run(&i, 1) == 0 && frame[8] == data[2] &&
	      helpersrc == (WORD**)&data[2] && helperdst == (WORD**)&frame[8] &&
	      faultpc == &i+1, "movp direct slot ABI and PC");
	i.add = SRC(AIMM)|DST(AFP)|AXNON;
	i.s.imm = (intptr)H;
	check(run(&i, 1) == 0 && frame[8] == (uintptr)H, "movp immediate Dis nil");
	i.s.imm = 42;
	check(!jitemit(&i, &e), "non-nil immediate managed pointer rejected");
	i.add = SRC(AIND|AMP)|DST(AIND|AFP)|AXNON;
	i.s.i.f = 16; i.s.i.s = 8;
	i.d.i.f = 64; i.d.i.s = 16;
	data[2] = frame[8] = (uintptr)slots;
	slots[1] = (uintptr)&i; slots[2] = (uintptr)H;
	check(run(&i, 1) == 0 && slots[2] == slots[1] &&
	      helpersrc == (WORD**)&slots[1] && helperdst == (WORD**)&slots[2],
	      "movp indirect slots");
	calls = helpercalls;
	frame[8] = (uintptr)H;
	check(run(&i, 1) == JitGuardFailed && helpercalls == calls &&
	      slots[2] == slots[1] && faultpc == &i+1, "movp guard before helper");
	frame[8] = (uintptr)slots;
	data[2] = (uintptr)-4;
	check(run(&i, 1) == JitGuardFailed && helpercalls == calls,
	      "movp wrapped slot rejected");
	i.add = SRC(AMP)|DST(AFP)|AXNON;
	i.s.ind = 16;
	i.d.ind = 0;
	check(!jitemit(&i, &e), "movp frame header rejected");
}

/* A prefix may clobber the third ABI argument, R8. The terminal must
 * bind its own helper address and not depend on the entry registers other
 * than the frame/module bases and PC slot. Test independent suffixes and
 * both prefix and terminal guard failures. */
static void
movpfusiontests(void)
{
	Inst i[2];
	uintptr slots[3];
	int calls;

	memset(i, 0, sizeof i);
	i[0].op = IDIVW;
	i[0].add = SRC(AMP)|DST(AFP)|AXINF;
	i[0].s.ind = 16;
	i[0].reg = 72;
	i[0].d.ind = 80;
	i[1].op = IMOVP;
	i[1].add = SRC(AIND|AMP)|DST(AIND|AFP)|AXNON;
	i[1].s.i.f = 24; i[1].s.i.s = 8;
	i[1].d.i.f = 64; i[1].d.i.s = 16;
	data[2] = 3;
	data[3] = frame[8] = (uintptr)slots;
	frame[9] = 30;
	slots[1] = (uintptr)i;
	slots[2] = (uintptr)H;
	bindmovp = 1;
	calls = helpercalls;
	check(run(i, 2) == 0 && frame[10] == 10 && slots[2] == slots[1] &&
	      helpercalls == calls+1 && faultpc == i+2, "fused MOVP after R8 clobber");
	frame[10] = 99;
	slots[2] = (uintptr)H;
	check(runfrom(i, 2, 1) == 0 && frame[10] == 99 &&
	      slots[2] == slots[1] && faultpc == i+2, "fused MOVP suffix entry");
	calls = helpercalls;
	data[2] = 0;
	slots[2] = (uintptr)H;
	check(run(i, 2) == JitGuardFailed && frame[10] == 99 &&
	      helpercalls == calls && slots[2] == (uintptr)H &&
	      faultpc == i+1, "prefix guard skips MOVP");
	data[2] = 5;
	frame[8] = (uintptr)H;
	check(run(i, 2) == JitGuardFailed && frame[10] == 6 &&
	      helpercalls == calls && slots[2] == (uintptr)H &&
	      faultpc == i+2, "MOVP guard preserves completed prefix");
	bindmovp = 0;
}

static void
mframetests(void)
{
	Inst i[2];
	JitEmit e;
	uintptr slots[3];
	int calls;

	memset(i, 0, sizeof i);
	i[0].op = IMFRAME;
	i[0].add = SRC(AMP)|DST(AFP)|AXIMM;
	i[0].s.ind = 16;
	i[0].d.ind = 64;
	i[0].reg = (ushort)-3;
	data[2] = (uintptr)slots;
	frame[8] = (uintptr)H;
	check(jitemit(i, &e) && e.kind == JitSingle, "mframe standalone helper");
	check(run(i, 1) == 0 && frame[8] == data[2] &&
	      framesrc == (Modlink**)&data[2] && framedst == (void**)&frame[8] &&
	      framemid == nil && frameindex == -3 && faultpc == i+1,
	      "mframe signed immediate, four ABI arguments and PC");
	i[0].add = SRC(AMP)|DST(AFP)|AXINF;
	i[0].reg = 72;
	frame[9] = (uintptr)1<<40;
	check(run(i, 1) == 0 && framemid == (WORD*)&frame[9] &&
	      frameindex == (WORD)frame[9], "mframe full-width frame index slot");
	i[0].add = SRC(AMP)|DST(AFP)|AXINM;
	i[0].reg = 24;
	data[3] = 7;
	check(run(i, 1) == 0 && framemid == (WORD*)&data[3] &&
	      frameindex == 7, "mframe module index slot");
	i[0].add = SRC(AMP)|DST(AFP)|AXNON;
	frame[8] = 5;
	check(run(i, 1) == 0 && framemid == (WORD*)&frame[8] &&
	      frameindex == 5 && frame[8] == data[2], "mframe aliased destination index");
	i[1] = i[0];
	i[1].add = SRC(AIND|AMP)|DST(AIND|AFP)|AXIMM;
	i[1].s.i.f = 24; i[1].s.i.s = 0;
	i[1].d.i.f = 64; i[1].d.i.s = 16;
	i[1].reg = 2;
	data[3] = frame[8] = (uintptr)slots;
	slots[0] = (uintptr)i;
	slots[2] = (uintptr)H;
	i[0].op = IDIVW;
	i[0].add = SRC(AMP)|DST(AFP)|AXINF;
	i[0].s.ind = 16; i[0].reg = 72; i[0].d.ind = 80;
	data[2] = 4;
	frame[9] = 32;
	bindmframe = 1;
	calls = framecalls;
	check(run(i, 2) == 0 && frame[10] == 8 && slots[2] == slots[0] &&
	      framecalls == calls+1 && frameindex == 2 && faultpc == i+2,
	      "mframe fused after R8 clobber");
	frame[10] = 99;
	check(runfrom(i, 2, 1) == 0 && frame[10] == 99 &&
	      framecalls == calls+2 && faultpc == i+2, "mframe independent suffix");
	calls = framecalls;
	data[2] = 0;
	check(run(i, 2) == JitGuardFailed && framecalls == calls &&
	      frame[10] == 99 && faultpc == i+1, "prefix guard skips mframe");
	data[2] = 8; frame[8] = (uintptr)H;
	check(run(i, 2) == JitGuardFailed && framecalls == calls &&
	      frame[10] == 4 && faultpc == i+2, "mframe guard preserves prefix");
	frame[8] = (uintptr)slots;
	data[3] = (uintptr)H;
	check(run(i, 2) == JitGuardFailed && framecalls == calls &&
	      slots[2] == slots[0] && faultpc == i+2, "mframe source guard skips allocation");
	i[1].add = SRC(AMP)|DST(AFP)|AXIMM;
	i[1].s.ind = 16; i[1].d.ind = 0;
	check(!jitemit(i+1, &e), "mframe frame header destination rejected");
	bindmframe = 0;
}

static void
inlinemframetests(void)
{
	Inst i[2];
	Modlink ml, ml2;
	Type t, t2;
	uintptr stack[80], original[80], slots[3];
	int calls, k;

	memset(i, 0, sizeof i);
	memset(&ml, 0, sizeof ml);
	memset(&ml2, 0, sizeof ml2);
	memset(&t, 0, sizeof t);
	memset(&t2, 0, sizeof t2);
	ml.nlinks = ml2.nlinks = 1;
	ml.links[0].frame = &t;
	ml2.links[0].frame = &t2;
	t.size = 96; t.np = 2;
	t.map[0] = 9; t.map[1] = 0x20;
	t.map[2] = 0xff; /* bytes outside np must never be used */
	t2.size = 512; t2.np = 8; t2.map[7] = 1;
	for(k = 0; k < nelem(stack); k++)
		original[k] = 0x12345000+k;
	memmove(stack, original, sizeof stack);
	i[0].op = IMOVW;
	i[0].add = SRC(AIMM)|DST(AFP)|AXNON;
	i[0].s.imm = 123; i[0].d.ind = 72;
	i[1].op = IMFRAME;
	i[1].add = SRC(AFP)|DST(AFP)|AXIMM;
	i[1].s.ind = 64; i[1].d.ind = 80; i[1].reg = 0;
	frame[8] = (uintptr)&ml;
	regs.SP = (uchar*)stack; regs.TS = (uchar*)(stack+nelem(stack));
	inlinemframe = bindmframe = 1;
	calls = framecalls;
	check(run(i, 2) == JitFrameAllocated && framecalls == calls &&
	      regs.SP == (uchar*)stack+t.size && frame[10] == (uintptr)stack &&
	      frame[9] == 123 && faultpc == i+2 && regs.IC == entrybudget &&
	      regs.s == &frame[8] && regs.d == &frame[10] &&
	      regs.m == &regs.t && regs.t == 0,
	      "inline mframe fused immediate allocation and decoder state");
	for(k = 0; k < nelem(stack); k++){
		uintptr expected = original[k];
		if(k == 2) expected = 0;
		if(k == 3) expected = (uintptr)&t;
		if(k == 4 || k == 7 || k == 10) expected = (uintptr)H;
		check(stack[k] == expected, "inline mframe exact pointer map/header");
	}
	/* Resolve a different live module and an aliased full-width index.
	 * MFRAME narrows W(m) to signed int, not a signed 64-bit index. */
	memmove(stack, original, sizeof stack);
	regs.SP = (uchar*)stack;
	frame[8] = (uintptr)&ml2; frame[10] = (uintptr)1<<40;
	frame[9] = 77;
	i[1].add = SRC(AFP)|DST(AFP)|AXNON;
	check(runfrom(i, 2, 1) == JitFrameAllocated && framecalls == calls &&
	      frame[10] == (uintptr)stack && regs.m == &frame[10] &&
	      ((Frame*)stack)->t == &t2 && stack[63] == (uintptr)H &&
	      stack[62] == original[62] && frame[9] == 77,
	      "inline mframe live module, aliased index and eighth map byte");
	/* Exact boundary and wrap go to the unchanged shared helper. */
	memmove(stack, original, sizeof stack);
	regs.SP = (uchar*)stack; regs.TS = regs.SP+t.size;
	frame[8] = (uintptr)&ml; frame[10] = 0;
	check(runfrom(i, 2, 1) == 0 && framecalls == calls+1 &&
	      frameindex == 0 && framemid == (WORD*)&frame[10] &&
	      regs.SP == (uchar*)stack && memcmp(stack, original, sizeof stack) == 0,
	      "inline mframe boundary helper and independent suffix");
	regs.SP = (uchar*)(uintptr)-32; regs.TS = (uchar*)(uintptr)-1;
	frame[10] = 0;
	check(runfrom(i, 2, 1) == 0 && framecalls == calls+2,
	      "inline mframe address overflow fallback");
	regs.SP = (uchar*)stack; regs.TS = (uchar*)(stack+nelem(stack));
	i[1].add = SRC(AFP)|DST(AFP)|AXIMM; i[1].reg = (ushort)-1;
	check(runfrom(i, 2, 1) == 0 && framecalls == calls+3 &&
	      frameindex == -1 && framemid == nil, "inline mframe signed export fallback");
	i[1].reg = 1;
	check(runfrom(i, 2, 1) == 0 && framecalls == calls+4 &&
	      frameindex == 1, "inline mframe out of range fallback");
	i[1].reg = 0; frame[8] = (uintptr)H;
	check(runfrom(i, 2, 1) == 0 && framecalls == calls+5,
	      "inline mframe NIL module helper");
	frame[8] = (uintptr)&ml;
	t.np = 9;
	check(runfrom(i, 2, 1) == 0 && framecalls == calls+6,
	      "inline mframe oversized map fallback without reading");
	t.np = 1; t.map[0] = 0x80;
	check(runfrom(i, 2, 1) == 0 && framecalls == calls+7,
	      "inline mframe header map fallback");
	t.map[0] = 1; t.size = 48;
	check(runfrom(i, 2, 1) == 0 && framecalls == calls+8,
	      "inline mframe out-of-frame map fallback");
	t.size = -8;
	check(runfrom(i, 2, 1) == 0 && framecalls == calls+9,
	      "inline mframe negative size fallback");
	check(regs.SP == (uchar*)stack && memcmp(stack, original, sizeof stack) == 0,
	      "all inline mframe slow paths leave stack untouched");
	t.size = 64; t.np = 0;
	i[1].add = SRC(AIND|AMP)|DST(AIND|AFP)|AXINM;
	i[1].s.i.f = 24; i[1].s.i.s = 0;
	i[1].d.i.f = 64; i[1].d.i.s = 16;
	i[1].reg = 32; data[4] = 0;
	data[3] = (uintptr)slots; slots[0] = (uintptr)&ml;
	frame[8] = (uintptr)H;
	check(run(i, 2) == JitGuardFailed && framecalls == calls+9 &&
	      regs.SP == (uchar*)stack && faultpc == i+2,
	      "inline mframe destination guard preserves prefix");
	frame[8] = (uintptr)slots;
	check(runfrom(i, 2, 1) == JitFrameAllocated && slots[2] == (uintptr)stack &&
	      regs.m == &data[4] && stack[4] == original[4],
	      "inline mframe indirect slots and pointer-free descriptor");
	/* A frame-index slot aliases the source/destination only until
	 * allocation; the source module must be consumed before the store. */
	regs.SP = (uchar*)stack;
	i[1].add = SRC(AFP)|DST(AFP)|AXINF;
	i[1].s.ind = i[1].d.ind = 64; i[1].reg = 80;
	frame[8] = (uintptr)&ml; frame[10] = (uintptr)1<<40;
	check(runfrom(i, 2, 1) == JitFrameAllocated && frame[8] == (uintptr)stack &&
	      regs.m == &frame[10] && framecalls == calls+9, "inline mframe source/destination alias");
#ifndef _WIN64
	{
		/* dtype allocates exactly the map length. A single byte at a
		 * page boundary proves the native reader does not load a word. */
		uchar *pages = mmap(nil, pagesize*2, PROT_READ|PROT_WRITE,
			MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
		Type *edge;
		check(pages != MAP_FAILED, "inline mframe map guard allocation");
		if(pages != MAP_FAILED){
			edge = (Type*)(pages+pagesize - offsetof(Type, map)-1);
			t.size = 64; t.np = 1; t.map[0] = 8;
			memmove(edge, &t, offsetof(Type, map)+1);
			if(mprotect(pages+pagesize, pagesize, PROT_NONE) == 0){
				ml.links[0].frame = edge;
				frame[8] = (uintptr)&ml; frame[10] = 0;
				regs.SP = (uchar*)stack;
				check(runfrom(i, 2, 1) == JitFrameAllocated && stack[4] == (uintptr)H,
				      "inline mframe reads only np map bytes");
			}else
				check(0, "inline mframe map guard protection");
			munmap(pages, pagesize*2);
		}
	}
#endif
	inlinemframe = bindmframe = 0;
}

static void
frametests(void)
{
	Inst i[2];
	JitEmit e;
	uintptr slots[3];
	int calls;

	memset(i, 0, sizeof i);
	i[0].op = IFRAME;
	i[0].add = SRC(AIMM)|DST(AFP)|AXNON;
	i[0].s.imm = 5;
	i[0].d.ind = 64;
	check(jitemit(i, &e) && e.kind == JitSingle, "frame standalone helper");
	check(run(i, 1) == 0 && frame[8] == (uintptr)data &&
	      localframesrc == &i[0].s.imm && localframedst == (void**)&frame[8] &&
	      localframeindex == 5 && faultpc == i+1, "frame immediate and precise PC");
	i[0].add = SRC(AFP)|DST(AFP)|AXNON;
	i[0].s.ind = i[0].d.ind = 64;
	frame[8] = (uintptr)1<<40;
	check(run(i, 1) == 0 && localframeindex == ((WORD)1<<40) &&
	      localframesrc == (WORD*)&frame[8] && frame[8] == (uintptr)data,
	      "frame full-width aliased source");
	i[0].add = SRC(AMP)|DST(AMP)|AXNON;
	i[0].s.ind = 16; i[0].d.ind = 24;
	data[2] = 9;
	check(run(i, 1) == 0 && data[3] == (uintptr)data &&
	      localframeindex == 9, "frame module slots");
	i[1].op = IFRAME;
	i[1].add = SRC(AIND|AMP)|DST(AIND|AFP)|AXNON;
	i[1].s.i.f = 24; i[1].s.i.s = 0;
	i[1].d.i.f = 64; i[1].d.i.s = 16;
	data[3] = frame[8] = (uintptr)slots;
	slots[0] = 7; slots[2] = (uintptr)H;
	i[0].op = IDIVW;
	i[0].add = SRC(AMP)|DST(AFP)|AXINF;
	i[0].s.ind = 16; i[0].reg = 72; i[0].d.ind = 80;
	data[2] = 4; frame[9] = 32;
	bindframe = 1;
	calls = localframecalls;
	check(run(i, 2) == 0 && frame[10] == 8 && slots[2] == (uintptr)data &&
	      localframecalls == calls+1 && localframeindex == 7 && faultpc == i+2 &&
	      regs.IC == entrybudget,
	      "frame fused after R8 clobber");
	frame[10] = 99;
	check(runfrom(i, 2, 1) == 0 && frame[10] == 99 &&
	      localframecalls == calls+2 && faultpc == i+2 && regs.IC == entrybudget,
	      "frame independent suffix");
	calls = localframecalls;
	data[2] = 0;
	check(run(i, 2) == JitGuardFailed && localframecalls == calls &&
	      frame[10] == 99 && faultpc == i+1, "prefix guard skips frame");
	data[2] = 8; frame[8] = (uintptr)H;
	check(run(i, 2) == JitGuardFailed && localframecalls == calls &&
	      frame[10] == 4 && faultpc == i+2, "frame destination guard preserves prefix");
	frame[8] = (uintptr)slots; data[3] = (uintptr)H;
	check(run(i, 2) == JitGuardFailed && localframecalls == calls &&
	      slots[2] == (uintptr)data && faultpc == i+2, "frame source guard skips allocation");
	i[1].add = SRC(AIMM)|DST(AFP)|AXNON;
	i[1].s.imm = 1; i[1].d.ind = 0;
	check(!jitemit(i+1, &e), "frame header destination rejected");
	i[1].d.ind = 64; i[1].add |= AXIMM;
	check(!jitemit(i+1, &e), "noncanonical frame middle rejected");
	bindframe = 0;
}

static void
inlineframetests(void)
{
	Inst i[2];
	Module m;
	Type t, *types[] = {&t};
	JitEmit e;
	uintptr stack[32], original[32], slots[2];
	int calls, k;

	memset(i, 0, sizeof i);
	memset(&m, 0, sizeof m);
	memset(&t, 0, sizeof t);
	m.type = types; m.ntype = 1;
	t.size = 96; t.np = 2;
	t.map[0] = 0x09; /* roots at words 4 and 7 */
	t.map[1] = 0x20; /* root at word 10 */
	i[0].op = IMOVW;
	i[0].add = SRC(AIMM)|DST(AFP)|AXNON;
	i[0].s.imm = 123; i[0].d.ind = 72;
	i[1].op = IFRAME;
	i[1].add = SRC(AIMM)|DST(AFP)|AXNON;
	i[1].d.ind = 64;
	inlineframemodule = &m;
	bindframe = 1;
	for(k = 0; k < nelem(stack); k++)
		original[k] = 0x12345678+k;
	memmove(stack, original, sizeof stack);
	regs.SP = (uchar*)stack; regs.TS = (uchar*)(stack+nelem(stack));
	calls = localframecalls;
	check(run(i, 2) == JitFrameAllocated && localframecalls == calls &&
	      regs.SP == (uchar*)stack+t.size && frame[8] == (uintptr)stack &&
	      frame[9] == 123 && faultpc == i+2 && regs.IC == entrybudget &&
	      regs.s == &i[1].s.imm && regs.d == &frame[8] && regs.m == regs.d,
	      "inline frame fused allocation and decoder checkpoint");
	for(k = 0; k < nelem(stack); k++){
		uintptr expected = original[k];
		if(k == 2) expected = 0;
		if(k == 3) expected = (uintptr)&t;
		if(k == 4 || k == 7 || k == 10) expected = (uintptr)H;
		check(stack[k] == expected, "inline exact pointer map/header, scalar untouched");
	}
	/* Stack extension boundary, and unsigned overflow, before any write. */
	memmove(stack, original, sizeof stack);
	regs.SP = (uchar*)stack; regs.TS = regs.SP+t.size;
	frame[9] = 77;
	check(runfrom(i, 2, 1) == 0 && localframecalls == calls+1 &&
	      localframesrc == &i[1].s.imm && localframedst == (void**)&frame[8] &&
	      regs.SP == (uchar*)stack && frame[9] == 77 &&
	      memcmp(stack, original, sizeof stack) == 0 && faultpc == i+2,
	      "inline exact-boundary fallback, independent suffix");
	regs.SP = (uchar*)(uintptr)-32; regs.TS = (uchar*)(uintptr)-1;
	check(runfrom(i, 2, 1) == 0 && localframecalls == calls+2,
	      "inline stack address overflow fallback");
	regs.SP = (uchar*)stack; regs.TS = (uchar*)(stack+nelem(stack));
	i[1].add = SRC(AIMM)|DST(AIND|AFP)|AXNON;
	i[1].d.i.f = 64; i[1].d.i.s = 8;
	frame[8] = (uintptr)H;
	check(run(i, 2) == JitGuardFailed && localframecalls == calls+2 &&
	      regs.SP == (uchar*)stack && memcmp(stack, original, sizeof stack) == 0,
	      "inline indirect destination guard before allocation");
	frame[8] = (uintptr)slots; slots[1] = 0;
	t.np = 0;
	check(runfrom(i, 2, 1) == JitFrameAllocated && slots[1] == (uintptr)stack &&
	      stack[4] == original[4] && frame[9] == 123, "inline pointer-free suffix");
	i[1].s.imm = 1;
	check(!jitinlineframe(i+1, &e, &m, testframe, 1), "inline invalid index rejected");
	i[1].s.imm = 0; t.np = 1; t.map[0] = 0x80;
	check(!jitinlineframe(i+1, &e, &m, testframe, 1), "inline header pointer map rejected");
	t.size = -8;
	check(!jitinlineframe(i+1, &e, &m, testframe, 1), "inline negative size rejected");
	t.map[0] = 1; t.size = 48;
	check(!jitinlineframe(i+1, &e, &m, testframe, 1), "inline out-of-frame map rejected");
	inlineframemodule = nil;
	bindframe = 0;
}

static void
mcalltests(void)
{
	Inst i[3], target;
	JitEmit e;
	uintptr slots[2];
	int calls;

	memset(i, 0, sizeof i);
	calltarget = &target;
	i[0].op = IMCALL;
	i[0].add = SRC(AFP)|DST(AMP)|AXIMM;
	i[0].s.ind = 64;
	i[0].d.ind = 16;
	i[0].reg = (ushort)-3;
	frame[8] = (uintptr)slots;
	data[2] = (uintptr)&target;
	check(jitemit(i, &e) && e.kind == JitSingle, "mcall standalone terminal");
	check(run(i, 1) == JitTransferred && faultpc == calltarget &&
	      callsrc == (void**)&frame[8] && calldst == (Modlink**)&data[2] &&
	      callmid == nil && callindex == -3 && callreturn == i+1 && callbudget == 8,
	      "mcall signed index, caller checkpoint and transferred PC");
	i[0].add = SRC(AFP)|DST(AMP)|AXINF;
	i[0].reg = 72;
	frame[9] = (uintptr)1<<40;
	check(run(i, 1) == JitTransferred && callmid == (WORD*)&frame[9] &&
	      callindex == (WORD)frame[9], "mcall frame index");
	i[0].add = SRC(AFP)|DST(AMP)|AXINM;
	i[0].reg = 24;
	data[3] = 7;
	check(run(i, 1) == JitTransferred && callmid == (WORD*)&data[3] &&
	      callindex == 7, "mcall module index");
	i[0].add = SRC(AFP)|DST(AMP)|AXNON;
	check(run(i, 1) == JitTransferred && callmid == (WORD*)&data[2],
	      "mcall implicit middle aliases module slot");
	i[0].add = SRC(AIND|AFP)|DST(AIND|AMP)|AXIMM;
	i[0].s.i.f = 64; i[0].s.i.s = 0;
	i[0].d.i.f = 16; i[0].d.i.s = 8;
	i[0].reg = 2;
	data[2] = frame[8] = (uintptr)slots;
	slots[0] = (uintptr)&target; slots[1] = (uintptr)&target;
	check(run(i, 1) == JitTransferred && callsrc == (void**)&slots[0] &&
	      calldst == (Modlink**)&slots[1] && callindex == 2,
	      "mcall indirect operands");
	calls = callcalls;
	frame[8] = (uintptr)H;
	check(run(i, 1) == JitGuardFailed && callcalls == calls && faultpc == i+1,
	      "mcall source guard before transfer");
	frame[8] = (uintptr)slots; data[2] = (uintptr)H;
	check(run(i, 1) == JitGuardFailed && callcalls == calls && faultpc == i+1,
	      "mcall destination guard before transfer");

	/* Fuse a guarded scalar prefix with MCALL; independently entered
	 * suffixes must charge only their own completed instructions. */
	i[1] = i[0];
	i[0].op = IDIVW;
	i[0].add = SRC(AMP)|DST(AFP)|AXINF;
	i[0].s.ind = 24;
	i[0].d.ind = 80;
	i[0].reg = 72;
	frame[8] = data[2] = (uintptr)slots;
	frame[9] = 32;
	data[3] = 4;
	bindmcall = 1;
	calls = callcalls;
	check(run(i, 2) == JitTransferred && frame[10] == 8 &&
	      callcalls == calls+1 && callbudget == 7 && regs.IC == 7 &&
	      callreturn == i+2 && faultpc == calltarget,
	      "mcall fused prefix charged before transfer");
	frame[10] = 99;
	check(runfrom(i, 2, 1) == JitTransferred && frame[10] == 99 &&
	      callcalls == calls+2 && callbudget == 8 && regs.IC == 8,
	      "mcall independent suffix does not charge prefix");
	callhandoff = 1;
	check(run(i, 2) == JitTransferred && callbudget == 7 && regs.IC == 1,
	      "mcall preserves scheduler handoff");
	callhandoff = 0;
	entrybudget = 2;
	check(run(i, 2) == JitTransferred && callbudget == 1 && regs.IC == 1,
	      "mcall fits exact remaining quantum");
	entrybudget = 8;
	calls = callcalls;
	data[3] = 0;
	frame[10] = 99;
	check(run(i, 2) == JitGuardFailed && callcalls == calls &&
	      regs.IC == 8 && frame[10] == 99 && faultpc == i+1,
	      "mcall prefix guard does not precharge");
	data[3] = 8;
	frame[8] = (uintptr)H;
	check(run(i, 2) == JitGuardFailed && callcalls == calls &&
	      regs.IC == 8 && frame[10] == 4 && faultpc == i+2,
	      "mcall terminal guard does not precharge completed prefix");
	frame[8] = (uintptr)slots;
	data[2] = (uintptr)H;
	check(run(i, 2) == JitGuardFailed && callcalls == calls &&
	      regs.IC == 8 && frame[10] == 4 && faultpc == i+2,
	      "mcall destination guard does not precharge");
	/* Enter a cached suffix before a terminal, with an independently
	 * computed prefix count. The first store must not be replayed. */
	data[2] = frame[8] = (uintptr)slots;
	i[2] = i[1];
	i[0].op = IMOVW;
	i[0].add = SRC(AIMM)|DST(AFP)|AXNON;
	i[0].s.imm = 5;
	i[0].d.ind = 80;
	i[1].op = IADDW;
	i[1].add = SRC(AIMM)|DST(AFP)|AXINF;
	i[1].s.imm = 2;
	i[1].reg = 80;
	i[1].d.ind = 88;
	check(run(i, 3) == JitTransferred && frame[10] == 5 &&
	      frame[11] == 7 && callbudget == 6, "mcall cached prefix");
	frame[10] = 19;
	check(runfrom(i, 3, 1) == JitTransferred && frame[10] == 19 &&
	      frame[11] == 21 && callbudget == 7, "mcall cached suffix debit");
	bindmcall = 0;
}

static void
calltests(void)
{
	Inst i[3], target;
	JitEmit e;
	Frame callee;
	uintptr slots[2];
	int calls;

	memset(i, 0, sizeof i);
	memset(&callee, 0, sizeof callee);
	i[0].op = ICALL;
	i[0].add = SRC(AFP)|DST(AIMM)|AXNON;
	i[0].s.ind = 64;
	i[0].d.ins = &target;
	frame[8] = (uintptr)&callee;
	check(jitemit(i, &e) && e.kind == JitSingle && e.fp == 72,
	      "call standalone terminal");
	check(run(i, 1) == JitTransferred && localcallsrc == (void**)&frame[8] &&
	      localcalldst == &i[0].d.ins && faultpc == &target &&
	      callee.lr == i+1 && callee.fp == (uchar*)frame &&
	      regs.FP == (uchar*)&callee && localcallbudget == 8,
	      "call source/target slots and saved caller");
	i[0].add = SRC(AMP)|DST(AIMM)|AXNON;
	i[0].s.ind = 16;
	data[2] = (uintptr)&callee;
	check(run(i, 1) == JitTransferred && localcallsrc == (void**)&data[2],
	      "call module source slot");
	i[0].add = SRC(AIND|AFP)|DST(AIMM)|AXNON;
	i[0].s.i.f = 64; i[0].s.i.s = 8;
	frame[8] = (uintptr)slots;
	slots[1] = (uintptr)&callee;
	check(run(i, 1) == JitTransferred && localcallsrc == (void**)&slots[1],
	      "call indirect source slot");
	i[0].add = SRC(AIND|AMP)|DST(AIMM)|AXNON;
	i[0].s.i.f = 16;
	data[2] = (uintptr)slots;
	check(run(i, 1) == JitTransferred && localcallsrc == (void**)&slots[1],
	      "call indirect module source slot");
	i[1] = i[0];
	i[0].op = IDIVW;
	i[0].add = SRC(AMP)|DST(AFP)|AXINF;
	i[0].s.ind = 24; i[0].reg = 72; i[0].d.ind = 80;
	data[3] = 4; frame[9] = 32;
	bindcall = 1;
	calls = localcallcalls;
	check(run(i, 2) == JitTransferred && frame[10] == 8 &&
	      localcallcalls == calls+1 && localcallbudget == 7 &&
	      callee.lr == i+2 && faultpc == &target,
	      "call fused guarded prefix debit");
	frame[10] = 99;
	check(runfrom(i, 2, 1) == JitTransferred && frame[10] == 99 &&
	      localcallcalls == calls+2 && localcallbudget == 8,
	      "call independent suffix");
	entrybudget = 2;
	check(run(i, 2) == JitTransferred && localcallbudget == 1 && regs.IC == 1,
	      "call exact remaining quantum");
	entrybudget = 8;
	calls = localcallcalls;
	data[3] = 0;
	frame[10] = 99;
	check(run(i, 2) == JitGuardFailed && localcallcalls == calls &&
	      regs.IC == 8 && frame[10] == 99 && faultpc == i+1,
	      "call prefix guard no debit");
	data[3] = 8; data[2] = (uintptr)H;
	check(run(i, 2) == JitGuardFailed && localcallcalls == calls &&
	      regs.IC == 8 && frame[10] == 4 && faultpc == i+2,
	      "call source slot guard no debit");
	data[2] = (uintptr)slots; slots[1] = (uintptr)H;
	check(run(i, 2) == JitGuardFailed && localcallcalls == calls &&
	      regs.IC == 8 && faultpc == i+2, "call nil frame value guard");
	slots[1] = 0;
	check(run(i, 2) == JitGuardFailed && localcallcalls == calls &&
	      regs.IC == 8 && faultpc == i+2, "call null frame value guard");
	i[1].add = SRC(AFP)|DST(AMP)|AXNON;
	check(!jitemit(i+1, &e), "call dynamic target rejected");
	i[1].add = SRC(AIMM)|DST(AIMM)|AXNON;
	check(!jitemit(i+1, &e), "call immediate frame rejected");
	i[1].add = SRC(AFP)|DST(AIMM)|AXIMM;
	check(!jitemit(i+1, &e), "call noncanonical middle rejected");
	bindcall = 0;
}

static void
rettests(void)
{
	Inst i[3], target;
	JitEmit e;
	int calls;

	memset(i, 0, sizeof i);
	calltarget = &target;
	i[0].op = IRET;
	i[0].add = SRC(AXXX)|DST(AXXX)|AXNON;
	((Frame*)frame)->fp = (uchar*)data;
	check(jitemit(i, &e) && e.kind == JitSingle &&
	      e.fp == offsetof(Frame, fp)+sizeof(void*), "ret frame header guard");
	check(run(i, 1) == JitTransferred && faultpc == calltarget &&
	      callreturn == i+1 && retbudget == 8, "ret standalone transfer");
	calls = retcalls;
	((Frame*)frame)->fp = nil;
	check(run(i, 1) == JitGuardFailed && retcalls == calls &&
	      regs.IC == 8 && faultpc == i+1, "root ret stays interpreted");
	i[1] = i[0];
	i[0].op = IDIVW;
	i[0].add = SRC(AMP)|DST(AFP)|AXINF;
	i[0].s.ind = 16;
	i[0].reg = 64;
	i[0].d.ind = 72;
	frame[8] = 32;
	data[2] = 4;
	bindret = 1;
	check(run(i, 2) == JitGuardFailed && retcalls == calls &&
	      regs.IC == 8 && frame[9] == 8 && faultpc == i+2,
	      "root ret guard preserves completed prefix");
	((Frame*)frame)->fp = (uchar*)data;
	check(run(i, 2) == JitTransferred && retcalls == calls+1 &&
	      frame[9] == 8 && retbudget == 7 && regs.IC == 7 &&
	      callreturn == i+2 && faultpc == calltarget, "ret fused prefix debit");
	frame[9] = 99;
	check(runfrom(i, 2, 1) == JitTransferred && frame[9] == 99 &&
	      retbudget == 8, "ret independent suffix");
	entrybudget = 2;
	rethandoff = 1;
	check(run(i, 2) == JitTransferred && retbudget == 1 && regs.IC == 1,
	      "ret exact quantum and scheduler handoff");
	entrybudget = 8;
	rethandoff = 0;
	calls = retcalls;
	data[2] = 0;
	frame[9] = 99;
	check(run(i, 2) == JitGuardFailed && retcalls == calls &&
	      frame[9] == 99 && regs.IC == 8 && faultpc == i+1,
	      "ret prefix guard does not charge or reclaim");
	bindret = 0;
}

/* Direct transfers must never call C on the simple path. */
static void
directtests(void)
{
	Inst i[3], target;
	Frame callee, *f = (Frame*)frame;
	Type t;
	uintptr slots[2];
	int calls, rets;
	memset(i, 0, sizeof i);
	memset(&callee, 0, sizeof callee);
	memset(&t, 0, sizeof t);
	calls = localcallcalls;
	rets = retcalls;
	direct = 1;
	i[0].op = IMOVW;
	i[0].add = SRC(AIMM)|DST(AFP)|AXNON;
	i[0].s.imm = 19;
	i[0].d.ind = 72;
	i[1].op = ICALL;
	i[1].add = SRC(AFP)|DST(AIMM)|AXNON;
	i[1].s.ind = 64;
	i[1].d.ins = &target;
	frame[8] = (uintptr)&callee;
	regs.FP = (uchar*)frame;
	regs.SP = (uchar*)data;
	entrybudget = 2;
	check(run(i, 2) == JitDirectTransferred && regs.IC == 1 &&
	      frame[9] == 19 && regs.FP == (uchar*)&callee &&
	      callee.lr == i+2 && callee.fp == (uchar*)frame &&
	      regs.PC == &target && regs.SP == (uchar*)data &&
	      regs.s == &frame[8] && regs.d == &i[1].d.ins &&
	      regs.m == regs.d && localcallcalls == calls, "direct CALL exact state");
	frame[8] = (uintptr)H;
	check(run(i, 2) == JitGuardFailed && regs.IC == 2 &&
	      regs.PC == i+2 && localcallcalls == calls, "direct CALL guard");
	frame[8] = (uintptr)&callee;
	frame[9] = 99;
	check(runfrom(i, 2, 1) == JitDirectTransferred && regs.IC == 2 &&
	      frame[9] == 99 && localcallcalls == calls, "direct CALL suffix");
	i[1].add = SRC(AMP)|DST(AIMM)|AXNON;
	i[1].s.ind = 16;
	data[2] = (uintptr)&callee;
	check(runfrom(i, 2, 1) == JitDirectTransferred && regs.s == &data[2] &&
	      regs.PC == &target && localcallcalls == calls, "direct CALL module slot");
	i[1].add = SRC(AIND|AFP)|DST(AIMM)|AXNON;
	i[1].s.i.f = 64; i[1].s.i.s = 8;
	frame[8] = (uintptr)slots;
	slots[1] = (uintptr)&callee;
	check(runfrom(i, 2, 1) == JitDirectTransferred && regs.s == &slots[1] &&
	      regs.PC == &target, "direct CALL indirect frame slot");
	i[1].add = SRC(AIND|AMP)|DST(AIMM)|AXNON;
	i[1].s.i.f = 16;
	data[2] = (uintptr)slots;
	check(runfrom(i, 2, 1) == JitDirectTransferred && regs.s == &slots[1] &&
	      regs.PC == &target, "direct CALL indirect module slot");
	data[2] = (uintptr)H;
	check(runfrom(i, 2, 1) == JitGuardFailed && regs.PC == i+2 &&
	      regs.IC == 2 && localcallcalls == calls, "direct CALL indirect nil guard");
	i[1].op = IRET;
	i[1].add = SRC(AXXX)|DST(AXXX)|AXNON;
	f->lr = &target;
	f->fp = (uchar*)data;
	f->mr = nil;
	f->t = &t;
	regs.FP = (uchar*)frame;
	check(run(i, 2) == JitDirectTransferred && regs.IC == 1 &&
	      regs.PC == &target && regs.FP == (uchar*)data &&
	      regs.SP == (uchar*)frame && retcalls == rets, "direct RET exact state");
	frame[9] = 99;
	check(runfrom(i, 2, 1) == JitDirectTransferred && regs.IC == 2 &&
	      frame[9] == 99 && retcalls == rets, "direct RET suffix");
	f->fp = nil;
	check(run(i, 2) == JitGuardFailed && regs.IC == 2 &&
	      regs.PC == i+2 && retcalls == rets, "direct RET root guard");
	f->fp = (uchar*)data;
	f->t = nil;
	calltarget = &target;
	check(run(i, 2) == JitTransferred && retcalls == ++rets &&
	      retbudget == 1, "extended RET uses helper");
	f->t = &t;
	t.np = 1;
	check(run(i, 2) == JitTransferred && retcalls == ++rets &&
	      retbudget == 1, "managed RET uses helper");
	t.np = 0;
	f->mr = (Modlink*)data;
	check(run(i, 2) == JitTransferred && retcalls == ++rets &&
	      retbudget == 1, "module RET uses helper");
	memset(f, 0, sizeof *f);
	direct = 0;
	entrybudget = 8;
}

/* Earlier writes must survive a later failed guard, and a suffix must
 * execute independently. Include a branch and SSE2 after a guarded index. */
static void
fusiontests(void)
{
	Inst i[5];
	Array a;
	uintptr values[4];

	memset(i, 0, sizeof i);
	memset(&a, 0, sizeof a);
	a.len = 4;
	a.data = (uchar*)values;
	data[2] = (uintptr)&a;
	data[3] = bits(2.0);
	frame[8] = 0;
	frame[9] = 2;
	frame[10] = 10;
	values[2] = 40;
	i[0].op = IADDW;
	i[0].add = SRC(AIMM)|DST(AFP)|AXNON;
	i[0].s.imm = 1;
	i[0].d.ind = 80;
	i[1].op = IINDW;
	i[1].add = SRC(AMP)|DST(AFP)|AXINF;
	i[1].s.ind = 16;
	i[1].reg = 64;
	i[1].d.ind = 72;
	i[2].op = IADDW;
	i[2].add = SRC(AIMM)|DST(AFP|AIND)|AXNON;
	i[2].s.imm = 2;
	i[2].d.i.f = 64;
	i[3].op = IADDF;
	i[3].add = SRC(AMP)|DST(AFP)|AXNON;
	i[3].s.ind = 24;
	i[3].d.ind = 88;
	i[4].op = IBEQW;
	i[4].add = SRC(AFP)|DST(AIMM)|AXIMM;
	i[4].s.ind = 80;
	i[4].reg = 11;
	frame[11] = bits(3.0);
	check(run(i, 5) == 1 && frame[10] == 11 && values[2] == 42 &&
	      frame[11] == bits(5.0) && faultpc == i+4,
	      "index, indirect update, FP and branch in one block");
	frame[9] = 4;
	frame[10] = 10;
	check(run(i, 5) == JitGuardFailed && faultpc == i+2 && frame[10] == 11 &&
	      values[2] == 42 && frame[11] == bits(5.0),
	      "late bounds guard preserves completed prefix and fault PC");
	frame[9] = 2;
	check(run(i+1, 4) == 1 && frame[10] == 11 && values[2] == 44 &&
	      frame[11] == bits(7.0), "independent suffix entry");
	frame[8] = (uintptr)H;
	check(run(i+2, 3) == JitGuardFailed && faultpc == i+3 && frame[11] == bits(7.0),
	      "indirect guard stops before following FP");
}

static void
cachetests(void)
{
	Inst i[3];
	JitEmit e;
	JitCache empty, prev, next, reload;

	memset(i, 0, sizeof i);
	memset(&empty, 0, sizeof empty);
	i[0].op = IADDW;
	i[0].add = SRC(AIMM)|DST(AFP)|AXINF;
	i[0].s.imm = 7;
	i[0].reg = 80;
	i[0].d.ind = 64;
	i[1].op = IMULW;
	i[1].add = SRC(AIMM)|DST(AFP)|AXINF;
	i[1].s.imm = 3;
	i[1].reg = 64;
	i[1].d.ind = 72;
	check(jitfast(i, &e, &empty, &prev, &reload) && prev.kind,
	      "scalar fast path");
	check(jitfast(i+1, &e, &prev, &next, &reload) && reload.kind &&
	      (e.features & JitReuse), "scalar cached middle");
	frame[10] = 5;
	run(i, 2);
	check(frame[8] == 12 && frame[9] == 36, "write-through scalar reuse");
	frame[8] = 9;
	runfrom(i, 2, 1);
	check(frame[8] == 9 && frame[9] == 27, "scalar suffix reload");
	i[1].d.ind = 64;
	check(jitfast(i+1, &e, &prev, &next, &reload) &&
	      jitcanomit(i+1, &reload, &next), "redundant store proof");
	run(i, 2);
	check(frame[8] == 36, "overwrite after elided store");
	frame[8] = 8;
	runfrom(i, 2, 1);
	check(frame[8] == 24, "standalone entry after elided store");
	i[1].add = SRC(AFP)|DST(AFP)|AXINF;
	i[1].s.ind = 64;
	check(jitfast(i+1, &e, &prev, &next, &reload) &&
	      !jitcanomit(i+1, &reload, &next), "source alias prevents elision");
	run(i, 2);
	check(frame[8] == 144, "source alias sees first write");
	i[1].d.ind = 72;
	i[0].op = IADDF;
	i[0].add = SRC(AMP)|DST(AFP)|AXINF;
	i[0].s.ind = 16;
	i[1].op = IMULF;
	i[1].add = SRC(AMP)|DST(AFP)|AXINF;
	i[1].s.ind = 24;
	data[2] = bits(2.0);
	data[3] = bits(4.0);
	frame[10] = bits(3.0);
	check(jitfast(i, &e, &empty, &prev, &reload) &&
	      (e.features & JitMemOperands), "SSE direct memory arithmetic");
	check(jitfast(i+1, &e, &prev, &next, &reload) && reload.kind &&
	      (e.features & JitReuse), "SSE cached middle");
	run(i, 2);
	check(frame[8] == bits(5.0) && frame[9] == bits(20.0) &&
	      faultpc == i+2, "SSE write-through reuse and PC");
	frame[8] = bits(7.0);
	runfrom(i, 2, 1);
	check(frame[8] == bits(7.0) && frame[9] == bits(28.0) &&
	      faultpc == i+2, "SSE suffix reload");
	/* Source aliases the destination; all reads precede the store. */
	i[1].s.ind = 72;
	i[1].add = SRC(AFP)|DST(AFP)|AXINF;
	frame[9] = bits(2.0);
	runfrom(i, 2, 1);
	check(frame[9] == bits(14.0), "SSE destination alias");
	i[2].op = IBGTF;
	i[2].add = SRC(AMP)|DST(AIMM)|AXINF;
	i[2].s.ind = 32;
	i[2].reg = 72;
	data[4] = bits(30.0);
	i[1].add = SRC(AMP)|DST(AFP)|AXINF;
	i[1].s.ind = 24;
	check(run(i, 3) == 1 && faultpc == i+3, "cached SSE comparison");
	frame[9] = bits(40.0);
	check(runfrom(i, 3, 2) == 0, "SSE comparison suffix");
	frame[9] = bits(NAN);
	{
		uint csr = _mm_getcsr();
		_mm_setcsr(csr | 0x1f80);
		check(runfrom(i, 3, 2) == 0, "cached ordered comparison rejects NaN");
		_mm_setcsr(csr);
	}
}

/* LEA must store the address, not the contents of the operand. The target
 * may be a raw interior/return-slot pointer, not a managed reference. */
static void
leatests(void)
{
	Inst i;
	JitEmit e;
	uintptr slots[4] = { 11, 22, 33, 44 };

	memset(&i, 0, sizeof i);
	i.op = ILEA;
	i.add = SRC(AFP)|DST(AMP)|AXNON;
	i.s.ind = 81; /* byte-granular interior address */
	i.d.ind = 24;
	frame[10] = 1234;
	check(run(&i, 1) == 0 && data[3] == (uintptr)((uchar*)frame+81) &&
	      frame[10] == 1234, "LEA direct frame address");
	i.add = SRC(AMP)|DST(AFP)|AXNON;
	i.s.ind = 17;
	i.d.ind = 64;
	check(run(&i, 1) == 0 && frame[8] == (uintptr)((uchar*)data+17),
	      "LEA direct module address");
	check(jitemit(&i, &e) && e.mp >= 18 && e.fp >= 72,
	      "LEA source bounds use byte extent; destination pointer width");
	i.add = SRC(AFP)|DST(AMP|AIND)|AXNON;
	i.s.ind = 81; i.d.i.f = 16; i.d.i.s = 0;
	data[2] = (uintptr)slots;
	check(run(&i, 1) == 0 && slots[0] == (uintptr)((uchar*)frame+81),
	      "LEA direct source and indirect return slot");
	i.add = SRC(AMP|AIND)|DST(AFP)|AXNON;
	i.s.i.f = 16; i.s.i.s = 3; i.d.ind = 64;
	check(run(&i, 1) == 0 && frame[8] == (uintptr)((uchar*)slots+3),
	      "LEA indirect source and direct destination");
	i.add = SRC(AFP|AIND)|DST(AMP|AIND)|AXNON;
	i.s.i.f = 64; i.s.i.s = 3;
	i.d.i.f = 16; i.d.i.s = 8;
	frame[8] = (uintptr)slots;
	data[2] = (uintptr)slots;
	check(run(&i, 1) == 0 && slots[1] == (uintptr)((uchar*)slots+3) &&
	      faultpc == &i+1, "LEA indirect frame source and module destination");
	i.add = SRC(AMP|AIND)|DST(AFP|AIND)|AXNON;
	i.s.i.f = 16; i.s.i.s = 16;
	i.d.i.f = 64; i.d.i.s = 0;
	check(run(&i, 1) == 0 && slots[0] == (uintptr)&slots[2],
	      "LEA indirect module source and frame destination");
	frame[8] = (uintptr)H;
	check(run(&i, 1) == JitGuardFailed && faultpc == &i+1 &&
	      slots[0] == (uintptr)&slots[2], "LEA nil destination fallback");
	frame[8] = (uintptr)slots;
	data[2] = (uintptr)H;
	check(run(&i, 1) == JitGuardFailed && slots[0] == (uintptr)&slots[2],
	      "LEA nil source fallback");
	data[2] = (uintptr)-8;
	check(run(&i, 1) == JitGuardFailed && slots[0] == (uintptr)&slots[2],
	      "LEA source overflow fallback");
	i.add = SRC(AFP)|DST(AFP)|AXNON;
	i.s.ind = 80; i.d.ind = 0;
	check(!jitemit(&i, &e), "LEA direct frame header store rejected");
	i.add = SRC(AIMM)|DST(AFP)|AXNON;
	i.s.imm = 123; i.d.ind = 64;
	check(!jitemit(&i, &e), "LEA address of immediate stays interpreted");
}

/* Compare every scalar relation under both indirect source bases.
 * Values cover signed wide integers, unsigned byte and unordered reals. */
static void
indirectbranchtests(void)
{
	Inst i[2];
	JitEmit e;
	uintptr vals[3];
	uint ops[4][6] = {
		{IBEQB, IBNEB, IBLTB, IBLEB, IBGTB, IBGEB},
		{IBEQW, IBNEW, IBLTW, IBLEW, IBGTW, IBGEW},
		{IBEQL, IBNEL, IBLTL, IBLEL, IBGTL, IBGEL},
		{IBEQF, IBNEF, IBLTF, IBLEF, IBGTF, IBGEF}
	};
	int expected[4][6] = {
		{0,1,0,0,1,1}, {0,1,1,1,0,0},
		{0,1,1,1,0,0}, {0,1,0,0,0,0}
	};
	int eq[6] = {1,0,0,1,0,1};
	int base, t, k;
	uint csr = _mm_getcsr();

	_mm_setcsr((csr | 0x1f80) & ~0x3fU);
	memset(i, 0, sizeof i);
	for(base=0; base<2; base++){
		i[0].add = SRC((base ? AFP : AMP)|AIND)|DST(AIMM)|AXINM;
		i[0].s.i.f = base ? 64 : 16;
		i[0].s.i.s = 8;
		i[0].reg = 32;
		frame[8] = data[2] = (uintptr)vals;
		for(t=0; t<4; t++){
			for(k=0; k<6; k++){
				i[0].op = ops[t][k];
				vals[1] = t == 0 ? 200 : t == 3 ? bits(NAN) : (uintptr)(-(1LL<<40));
				data[4] = t == 0 ? 127 : t == 3 ? bits(1.0) : (uintptr)(1LL<<40);
				check(jitemit(i, &e) && e.kind == JitBranch &&
				      (e.features & JitIndirect), "indirect comparison remains branch terminator");
				check(run(i, 1) == expected[t][k] && faultpc == i+1,
				      "indirect scalar relation and PC");
				vals[1] = data[4];
				check(run(i, 1) == eq[k], "indirect equality boundary");
			}
		}
	}
	/* Branch after a committed prefix, with immediate and frame middles. */
	i[0].op = IADDW;
	i[0].add = SRC(AIMM)|DST(AFP)|AXNON;
	i[0].s.imm = 1; i[0].d.ind = 80;
	i[1].op = IBGEW;
	i[1].add = SRC(AMP|AIND)|DST(AIMM)|AXIMM;
	i[1].s.i.f = 16; i[1].s.i.s = 8; i[1].reg = (ushort)-3;
	data[2] = (uintptr)vals; vals[1] = (uintptr)-2; frame[10] = 10;
	check(run(i, 2) == 1 && frame[10] == 11 && faultpc == i+2,
	      "indirect branch taken after committed prefix");
	i[1].add = SRC(AMP|AIND)|DST(AIMM)|AXINF; i[1].reg = 88;
	frame[11] = (uintptr)-1;
	check(run(i, 2) == 0 && frame[10] == 12,
	      "indirect branch fallthrough after committed prefix");
	data[2] = 0;
	check(run(i, 2) == JitGuardFailed && frame[10] == 13 && faultpc == i+2,
	      "failed branch leaves prefix committed, precise retry PC");
	data[2] = (uintptr)H;
	check(runfrom(i, 2, 1) == JitGuardFailed && frame[10] == 13 && faultpc == i+2,
	      "standalone suffix nil branch fallback");
	data[2] = (uintptr)-4;
	check(runfrom(i, 2, 1) == JitGuardFailed && faultpc == i+2,
	      "indirect branch address wrap fallback");
	data[2] = (uintptr)-12;
	check(runfrom(i, 2, 1) == JitGuardFailed && faultpc == i+2,
	      "indirect branch word range wrap fallback");
	i[1].add = SRC(AMP|AIND)|DST(AMP)|AXINF;
	check(!jitemit(i+1, &e), "dynamic branch target remains interpreted");
	_mm_setcsr(csr);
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
	check(run(i, 1) == 0 && frame[8] == (uintptr)-4, "signed shift");
	i[0].op = ILSRW;
	check(run(i, 1) == 0 && frame[8] == ((uintptr)-29 >> 3), "unsigned shift");
	i[0].op = ISHLB;
	((uchar*)frame)[72] = 200;
	check(run(i, 1) == 0 && ((uchar*)frame)[64] == 64, "byte shift");
	data[2] = 256;
	check(run(i, 1) == JitGuardFailed && ((uchar*)frame)[64] == 64, "wide count fallback");
	frame[9] = (uintptr)-29;
	data[2] = 7;
	i[0].op = IDIVW;
	check(run(i, 1) == 0 && frame[8] == (uintptr)-4, "signed division");
	i[0].op = IMODW;
	check(run(i, 1) == 0 && frame[8] == (uintptr)-1, "signed remainder");
	i[0].add = SRC(AMP)|DST(AMP)|AXINF;
	i[0].d.ind = 32;
	check(run(i, 1) == 0 && data[4] == (uintptr)-1, "module base restored after division");
	i[0].add = SRC(AMP)|DST(AFP)|AXINF;
	i[0].d.ind = 64;
	data[2] = 0;
	check(run(i, 1) == JitGuardFailed && frame[8] == (uintptr)-1, "zero divisor fallback");
	data[2] = (uintptr)-1;
	check(run(i, 1) == JitGuardFailed && frame[8] == (uintptr)-1, "signed -1 fallback");
	i[0].op = IMODB;
	((uchar*)data)[16] = 7;
	((uchar*)frame)[72] = 200;
	check(run(i, 1) == 0 && ((uchar*)frame)[64] == 4, "unsigned byte remainder");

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
	realtests();
	conversiontests();
#ifndef _WIN64
	realtraptest();
	indirectbranchtraptest();
#endif
	arraytests();
	movptests();
	movpfusiontests();
	mframetests();
	inlinemframetests();
	frametests();
	inlineframetests();
	mcalltests();
	calltests();
	rettests();
	directtests();
	fusiontests();
	cachetests();
	leatests();
	indirectbranchtests();

	i[0].op = IMOVW;
	i[0].add = SRC(AIMM)|DST(AFP);
	i[0].d.ind = 0;
	check(!jitemit(i, &e), "frame header store rejected");
	if(fails) return 1;
	puts("HOSTED64-WIN-AMD64-NATIVE-ABI PASS");
	return 0;
}
