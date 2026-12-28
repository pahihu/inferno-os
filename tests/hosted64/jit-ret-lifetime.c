/* Run the production AMD64 dispatcher with a synthetic tail helper that
 * revokes the departing module, text and entry-table pages before return.
 * Any post-transfer source dereference must fault, even on a host where
 * an ordinary free happens to leave stale bytes readable. Linux AMD64. */
#include <stdio.h>
#define AMD64_HYBRID_TEST 1
#include "../../libinterp/jit-hosted.c"

#undef malloc
#undef free

REG R;
int cflag = 3;
static usize pagesize, metasize;
static void *meta;
static Inst destination;
static Frame *newframe;
static int mframeslow;
static int localret, reclaimbudget = 1, reclaimend = 2, mcallhandoff;
static Inst *reclaimpc = &destination;
static int profiled, profilecalls, profileframes, profilerets, profilesnapshot;
static uintptr frame[16], callerframe[16];
static struct { Heap h; Modlink link; } active;
static Modlink caller;
static Type type;

static void
require(int ok, char *message)
{
	if(!ok){
		fprintf(stderr, "RET lifetime: %s\n", message);
		exit(1);
	}
}

void*
kmalloc(size_t n)
{
	return malloc(n);
}

void*
mallocz(size_t n, int clear)
{
	USED(clear);
	require(meta == nil, "one entry table allocation");
	metasize = (n+pagesize-1)/pagesize*pagesize;
	meta = mmap(nil, metasize, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
	require(meta != MAP_FAILED, "entry table allocation");
	return meta;
}

void
kfree(void *p)
{
	if(p != nil && p == meta)
		require(mprotect(meta, metasize, PROT_NONE) == 0, "revoke entry table");
	else
		free(p);
}

int
segflush(void *p, ulong n)
{
	__builtin___clear_cache(p, (uchar*)p+n);
	return 0;
}

int
print(char *fmt, ...)
{
	int n;
	va_list a;
	va_start(a, fmt);
	n = vprintf(fmt, a);
	va_end(a);
	return n;
}

uintptr __attribute__((ms_abi))
hostjitmovp(WORD **s, WORD **d)
{
	USED(s); USED(d);
	abort();
}

uintptr __attribute__((ms_abi))
hostjitframe(WORD *s, void **d)
{
	USED(s);
	require(newframe != nil, "test frame allocated");
	*d = newframe;
	return 0;
}

uintptr __attribute__((ms_abi))
hostjitmframe(Modlink **s, void **d, WORD *m, WORD i)
{
	require(mframeslow && s == (Modlink**)&frame[8] && d == (void**)&frame[10] &&
		m == nil && i == 0 && newframe != nil, "MFRAME slow ABI");
	*d = newframe;
	mframeslow++;
	return 0;
}

uintptr __attribute__((ms_abi))
hostjitcall(void **s, Inst **d)
{
	Frame *f = *s;
	f->lr = R.PC;
	f->fp = R.FP;
	R.FP = (uchar*)f;
	R.PC = *d;
	return JitTransferred;
}

uintptr __attribute__((ms_abi))
hostjitmcall(void **s, Modlink **d, WORD *m, WORD i)
{
	USED(s); USED(d); USED(m); USED(i);
	require(mcallhandoff && R.IC == 9, "MCALL entry prefix debit");
	/* Simulate a builtin/domain handoff that resets the quantum and
	 * overwrites the scratch prefix register. Never read it again. */
	R.IC = 1;
	R.jitprefix = 999;
	return JitTransferred;
}

uintptr __attribute__((ms_abi))
hostjitret(void)
{
	Module *m = R.M->m;
	Inst *p = m->prog;

	if(localret){
		Frame *f = (Frame*)R.FP;
		R.PC = f->lr;
		R.FP = f->fp;
		return JitTransferred;
	}
	require(R.IC == reclaimbudget && R.PC == p+reclaimend, "prefix debit and precise RET PC");
	hostjitretreport();
	hostjitfree(m);
	require(mprotect(p, pagesize, PROT_NONE) == 0, "revoke Dis text");
	require(mprotect(m, pagesize, PROT_NONE) == 0, "revoke source module");
	R.PC = reclaimpc;
	R.M = &caller;
	R.FP = (uchar*)callerframe;
	return JitTransferred;
}

/* Unlike RET, local CALL keeps the source module alive. Exercise
 * the real dispatcher, rather than only testing emitted machine code. */
static void
calldispatch(void)
{
	Module m;
	Inst p[3];
	HostJitExit result;
	JitEmit e;
	Frame callee, *f = (Frame*)frame;

	memset(&m, 0, sizeof m);
	memset(p, 0, sizeof p);
	memset(&callee, 0, sizeof callee);
	m.prog = p;
	m.nprog = nelem(p);
	m.name = "CallDispatch";
	active.link.m = &m;
	f->t = &type;
	type.size = sizeof frame;
	R.M = &active.link;
	R.MP = H;
	R.FP = (uchar*)frame;
	R.PC = p;
	p[0].op = IMOVW;
	p[0].add = SRC(AIMM)|DST(AFP)|AXNON;
	p[0].s.imm = 19;
	p[0].d.ind = 72;
	p[1].op = ICALL;
	p[1].add = SRC(AFP)|DST(AIMM)|AXNON;
	p[1].s.ind = 64;
	p[1].d.ins = p+nelem(p);
	require(!jitencode(&m, 1, &e), "call rejects one-past target");
	p[1].d.ins = (Inst*)((uchar*)p+1);
	require(!jitencode(&m, 1, &e), "call rejects unaligned target");
	p[1].d.ins = p+2;
	require(jitencode(&m, 1, &e), "call accepts local target");
	require(hostjitcompile(&m), "compile CALL block");
	R.IC = 1;
	frame[8] = (uintptr)&callee;
	require(hostjitrun(&m, 0, 1, &result) == 1 && !result.transferred &&
		result.pc == p+1 && R.IC == 1 && R.FP == (uchar*)frame &&
		frame[9] == 19, "call short quantum singleton (no debit)");
	R.IC = 2;
	frame[8] = (uintptr)H;
	require(hostjitrun(&m, 0, 2, &result) == 1 && !result.transferred &&
		result.pc == p+1 && R.PC == p && R.IC == 2 &&
		R.FP == (uchar*)frame, "call guard returns completed prefix");
	frame[8] = (uintptr)&callee;
	require(hostjitrun(&m, 0, 2, &result) == 2 && result.transferred &&
		!result.snapshot && result.pc == p+2 && R.PC == p+2 &&
		R.FP == (uchar*)&callee && R.IC == 1 && R.M == &active.link &&
		R.MP == H && callee.lr == p+2 && callee.fp == (uchar*)frame,
		"call transfer exact quantum and saved caller");
	R.PC = p+1;
	R.FP = (uchar*)frame;
	R.IC = 1;
	frame[9] = 99;
	require(hostjitrun(&m, 1, 1, &result) == 1 && result.transferred &&
		result.pc == p+2 && R.IC == 1 && frame[9] == 99,
		"call independent suffix no debit or replay");
	hostjitfree(&m);
	munmap(meta, metasize);
	meta = nil;
	puts("HOSTED64-AMD64-JIT-CALL-DISPATCH PASS");
}

/* Exercise FRAME through the real compiler and dispatch table, including
 * native short quanta, independent suffixes and the helper slow path. */
static void
inlineframedispatch(void)
{
	Module m;
	Inst p[2];
	HostJitExit result;
	Type ft, *types[] = {&ft};
	uintptr stack[16];
	Frame *f = (Frame*)frame;

	memset(&m, 0, sizeof m);
	memset(p, 0, sizeof p);
	memset(&ft, 0, sizeof ft);
	memset(stack, 0x55, sizeof stack);
	ft.size = 64; ft.np = 1; ft.map[0] = 8;
	m.prog = p; m.nprog = nelem(p); m.name = "InlineFrameDispatch";
	m.type = types; m.ntype = nelem(types);
	active.link.m = &m;
	active.link.type = types;
	f->t = &type; type.size = sizeof frame;
	R.M = &active.link; R.MP = H; R.FP = (uchar*)frame;
	R.SP = (uchar*)stack; R.TS = (uchar*)(stack+nelem(stack));
	R.PC = p; R.IC = 1;
	p[0].op = IMOVW; p[0].add = SRC(AIMM)|DST(AFP)|AXNON;
	p[0].s.imm = 19; p[0].d.ind = 72;
	p[1].op = IFRAME; p[1].add = SRC(AIMM)|DST(AFP)|AXNON;
	p[1].d.ind = 64;
	jitframeinline = 1;
	require(hostjitcompile(&m), "compile inline FRAME");
	require(hostjitrun(&m, 0, 1, &result) == 1 && !result.transferred &&
		result.pc == p+1 && R.SP == (uchar*)stack && R.IC == 1,
		"inline FRAME short quantum does not allocate");
	R.IC = 2;
	require(hostjitrun(&m, 0, 2, &result) == 2 && !result.transferred &&
		result.pc == p+2 && R.PC == p && R.IC == 2 && R.FP == (uchar*)frame &&
		R.SP == (uchar*)stack+ft.size && frame[8] == (uintptr)stack &&
		stack[4] == (uintptr)H && ((Frame*)stack)->t == &ft,
		"inline FRAME fused dispatch preserves quantum and pointer map");
	R.PC = p+1; R.IC = 1; frame[9] = 77;
	newframe = (Frame*)callerframe;
	require(hostjitrun(&m, 1, 1, &result) == 1 && !result.transferred &&
		result.pc == p+2 && R.IC == 1 && frame[9] == 77 &&
		frame[8] == (uintptr)newframe && R.SP == (uchar*)stack+ft.size,
		"inline FRAME exact boundary takes helper at independent suffix");
	jitframeinline = 0;
	hostjitfree(&m);
	munmap(meta, metasize); meta = nil;
	active.link.type = nil;
	puts("HOSTED64-AMD64-JIT-FRAME-INLINE-DISPATCH PASS");
}

static void
inlinemframedispatch(void)
{
	Module m;
	Inst p[2];
	HostJitExit result;
	Type ft;
	Modlink callee;
	uintptr stack[16];
	Frame *f = (Frame*)frame;

	memset(&m, 0, sizeof m);
	memset(p, 0, sizeof p);
	memset(&ft, 0, sizeof ft);
	memset(&callee, 0, sizeof callee);
	memset(stack, 0x55, sizeof stack);
	ft.size = 64; ft.np = 1; ft.map[0] = 8;
	callee.nlinks = 1; callee.links[0].frame = &ft;
	m.prog = p; m.nprog = nelem(p); m.name = "InlineMframeDispatch";
	active.link.m = &m;
	f->t = &type; type.size = sizeof frame;
	R.M = &active.link; R.MP = H; R.FP = (uchar*)frame;
	R.SP = (uchar*)stack; R.TS = (uchar*)(stack+nelem(stack));
	R.PC = p; R.IC = 1; frame[8] = (uintptr)&callee;
	p[0].op = IMOVW; p[0].add = SRC(AIMM)|DST(AFP)|AXNON;
	p[0].s.imm = 19; p[0].d.ind = 72;
	p[1].op = IMFRAME; p[1].add = SRC(AFP)|DST(AFP)|AXIMM;
	p[1].s.ind = 64; p[1].d.ind = 80;
	jitmframes = 2; jitmframeinline = 1;
	require(hostjitcompile(&m), "compile inline MFRAME");
	require(hostjitrun(&m, 0, 1, &result) == 1 && !result.transferred &&
		result.pc == p+1 && R.SP == (uchar*)stack && R.IC == 1,
		"inline MFRAME short quantum does not allocate");
	R.IC = 2;
	require(hostjitrun(&m, 0, 2, &result) == 2 && !result.transferred &&
		result.pc == p+2 && R.PC == p && R.IC == 2 && R.FP == (uchar*)frame &&
		R.M == &active.link && R.MP == H && R.SP == (uchar*)stack+ft.size &&
		frame[10] == (uintptr)stack && stack[4] == (uintptr)H &&
		((Frame*)stack)->t == &ft, "inline MFRAME nontransferring dispatch");
	R.PC = p+1; R.IC = 1; frame[9] = 77;
	newframe = (Frame*)callerframe; mframeslow = 1;
	require(hostjitrun(&m, 1, 1, &result) == 1 && !result.transferred &&
		result.pc == p+2 && R.IC == 1 && frame[9] == 77 &&
		frame[10] == (uintptr)newframe && R.SP == (uchar*)stack+ft.size &&
		mframeslow == 2, "inline MFRAME exact boundary helper suffix");
	mframeslow = 0; jitmframeinline = jitmframes = 0;
	hostjitfree(&m);
	munmap(meta, metasize); meta = nil;
	puts("HOSTED64-AMD64-JIT-MFRAME-INLINE-DISPATCH PASS");
}

/* Profile the same completed blocks as xec, including RET snapshots
 * whose source text is now inaccessible. */
static void
chainprofile(Inst *p, uchar *snapshot, int n, int native, int final)
{
	int k, op;

	require(native && !final, "chain profiles only native blocks");
	profiled += n;
	for(k = 0; k < n; k++){
		op = snapshot != nil ? snapshot[k] : p[k].op;
		profilecalls += op == ICALL;
		profileframes += op == IFRAME;
		profilerets += op == IRET;
	}
	profilesnapshot += snapshot != nil;
}

static void
chaindispatch(void)
{
	Module m;
	Inst p[8];
	HostJitChainExit result;
	uintptr callee[16];
	Frame *f = (Frame*)frame;

	memset(&m, 0, sizeof m);
	memset(p, 0, sizeof p);
	memset(callee, 0, sizeof callee);
	m.prog = p;
	m.nprog = nelem(p);
	m.name = "ChainDispatch";
	active.link.m = &m;
	active.link.prog = p;
	f->t = &type;
	((Frame*)callee)->t = &type;
	type.size = sizeof frame;
	newframe = (Frame*)callee;
	localret = 1;
	R.M = &active.link;
	R.MP = H;
	R.FP = (uchar*)frame;
	R.PC = p;
	p[0].op = IFRAME;
	p[0].add = SRC(AIMM)|DST(AFP)|AXNON;
	p[0].d.ind = 64;
	p[1].op = IMOVW;
	p[1].add = SRC(AIMM)|DST(AFP)|AXNON;
	p[1].s.imm = 19;
	p[1].d.ind = 72;
	p[2].op = ICALL;
	p[2].add = SRC(AFP)|DST(AIMM)|AXNON;
	p[2].s.ind = 64;
	p[2].d.ins = p+5;
	p[3] = p[1];
	p[3].s.imm = 31;
	p[5] = p[1];
	p[5].s.imm = 42;
	p[6].op = IRET;
	p[6].add = SRC(AXXX)|DST(AXXX)|AXNON;
	require(hostjitcompile(&m), "compile chain");
	R.IC = 6;
	require(hostjitchain(&m, 0, &result, chainprofile) == 4 &&
		R.IC == 1 && R.PC == p+4 && R.FP == (uchar*)frame &&
		frame[9] == 31 && callee[9] == 42 &&
		result.pc == (uintptr)(p+3) && result.base == (uintptr)p &&
		result.op == IMOVW && profiled == 6 &&
		profileframes == 1 && profilecalls == 1 && profilerets == 1 &&
		profilesnapshot == 1,
		"FRAME/argument/CALL/RET/continuation exact quantum");
	require(hostjitchainstats()->frame == 1 && hostjitchainstats()->call == 1 &&
		hostjitchainstats()->ret == 1 && hostjitchainstats()->links == 3,
		"successful transfer links counted");
	R.PC = p;
	R.IC = 3;
	require(hostjitchain(&m, 0, &result, nil) == 2 &&
		R.IC == 1 && R.PC == p+5 && R.FP == (uchar*)callee,
		"quantum stops exactly at call");
	R.FP = (uchar*)frame;
	R.PC = p+1;
	R.IC = 4;
	frame[8] = (uintptr)H;
	require(hostjitchain(&m, 1, &result, nil) == 1 &&
		R.IC == 4 && R.PC == p+2 && R.FP == (uchar*)frame &&
		frame[9] == 19 && result.op == IMOVW && result.dis,
		"guard returns completed prefix without replay or debit");
	R.PC = p+3;
	R.IC = 4;
	require(hostjitchain(&m, 3, &result, nil) == 1 &&
		R.IC == 4 && R.PC == p+4 && result.dis,
		"native prefix then unsupported entry can decode directly");
	R.PC = p+4;
	require(hostjitchain(&m, 4, &result, nil) == 0 &&
		R.IC == 4 && R.PC == p+4 && result.dis, "unsupported entry unchanged");
	hostjitfree(&m);
	munmap(meta, metasize);
	meta = nil;

	/* A builtin MCALL may reset IC and the scratch prefix during a
	 * handoff. No successor may execute after the new quantum expires. */
	memset(p, 0, sizeof p);
	p[0].op = IMOVW;
	p[0].add = SRC(AIMM)|DST(AFP)|AXNON;
	p[0].s.imm = 19;
	p[0].d.ind = 72;
	p[1].op = IMCALL;
	p[1].add = SRC(AFP)|DST(AFP)|AXIMM;
	p[1].s.ind = 64;
	p[1].d.ind = 80;
	p[2] = p[0];
	p[2].s.imm = 99;
	require(hostjitcompile(&m), "compile MCALL handoff");
	R.PC = p;
	R.IC = 10;
	mcallhandoff = 1;
	require(hostjitchain(&m, 0, &result, nil) == 1 &&
		R.IC == 1 && R.PC == p+2 && frame[9] == 19 &&
		result.op == IMCALL && !result.dis,
		"MCALL handoff expires quantum without stale prefix debit");
	mcallhandoff = 0;
	hostjitfree(&m);
	munmap(meta, metasize);
	meta = nil;

	/* Native branch loop must observe the chain cap before the quantum. */
	memset(p, 0, sizeof p);
	p[0].op = IJMP;
	p[0].add = SRC(AXXX)|DST(AIMM)|AXNON;
	p[0].d.ins = p;
	require(hostjitcompile(&m), "compile branch loop");
	R.PC = p;
	R.IC = HostJitChainMax+3;
	require(hostjitchain(&m, 0, &result, nil) == HostJitChainMax &&
		R.IC == 4 && R.PC == p && result.op == IJMP,
		"bounded chain yields to outer dispatch");
	hostjitfree(&m);
	munmap(meta, metasize);
	meta = nil;
	newframe = nil;
	localret = 0;
	puts("HOSTED64-AMD64-JIT-CHAIN-DISPATCH PASS");
}

/* Native links are actual jumps between separately entered blocks.
 * A successor must fit the remaining quantum and live frame bounds. */
static void
linkdispatch(void)
{
	Module m;
	Inst p[7];
	HostJitExit result;
	HostJitChainExit chain;
	Frame callee, *f = (Frame*)frame;
	Type small;
	struct { Heap h; uintptr values[8]; } md;
	int k;

	memset(&m, 0, sizeof m);
	memset(p, 0, sizeof p);
	memset(&callee, 0, sizeof callee);
	memset(&small, 0, sizeof small);
	m.prog = p; m.nprog = nelem(p); m.name = "LinkDispatch";
	active.link.m = &m; active.link.prog = p;
	R.M = &active.link; R.MP = H;
	f->t = &type; type.size = sizeof frame;
	R.FP = (uchar*)frame;
	p[0].op = IBLTW;
	p[0].add = SRC(AFP)|DST(AIMM)|AXIMM;
	p[0].s.ind = 64; p[0].reg = 2; p[0].d.ins = p+2;
	p[1].op = IJMP;
	p[1].add = SRC(AXXX)|DST(AIMM)|AXNON;
	p[1].d.ins = p+5;
	p[2].op = IMOVW;
	p[2].add = SRC(AIMM)|DST(AFP)|AXNON;
	p[2].s.imm = 19; p[2].d.ind = 72;
	p[3] = p[1]; p[3].d.ins = p+5;
	p[5] = p[2]; p[5].s.imm = 31;
	jitlink = 1;
	require(hostjitcompile(&m), "compile native successor links");
	R.PC = p; R.IC = 3; frame[8] = 1; frame[9] = 99;
	require(hostjitrun(&m, 0, 3, &result) == 3 && result.linked == 1 &&
		result.linkpc == p+2 && result.transferred && result.pc == p+5 &&
		R.PC == p+5 && R.IC == 1 && frame[9] == 19,
		"native branch link and exact debit");
	R.PC = p; R.IC = 2; frame[8] = 3; frame[9] = 99;
	require(hostjitrun(&m, 0, 2, &result) == 2 && result.linked == 1 &&
		result.linkpc == p+1 && R.PC == p+5 && R.IC == 1 && frame[9] == 99,
		"conditional fallthrough links to its own successor");
	R.PC = p; R.IC = 2; frame[8] = 1; frame[9] = 99;
	require(hostjitrun(&m, 0, 2, &result) == 1 && !result.linked &&
		result.pc == p+2 && R.IC == 2 && frame[9] == 99,
		"insufficient quantum does not link");
	R.PC = p; R.IC = 3; type.size = 72;
	require(hostjitrun(&m, 0, 3, &result) == 1 && !result.linked &&
		frame[9] == 99, "target frame bounds stop link");
	type.size = sizeof frame;
	R.PC = p; R.IC = 4;
	k = profiled;
	require(hostjitchain(&m, 0, &chain, chainprofile) == 3 &&
		R.IC == 1 && R.PC == p+6 && frame[9] == 31 &&
		chain.pc == (uintptr)(p+5) && profiled == k+4,
		"linked chain accounts each block and last PC");
	hostjitfree(&m); munmap(meta, metasize); meta = nil;

	/* Static direct CALL enters a new frame. Never reuse caller bounds. */
	memset(p, 0, sizeof p);
	p[0].op = ICALL; p[0].add = SRC(AFP)|DST(AIMM)|AXNON;
	p[0].s.ind = 64; p[0].d.ins = p+2;
	p[2].op = IMOVW; p[2].add = SRC(AIMM)|DST(AFP)|AXNON;
	p[2].s.imm = 31; p[2].d.ind = 32;
	jitdirect = 1;
	require(hostjitcompile(&m), "compile direct CALL link");
	R.FP = (uchar*)frame; R.PC = p; R.IC = 2;
	frame[8] = (uintptr)&callee; small.size = sizeof callee;
	callee.t = &small;
	require(hostjitrun(&m, 0, 2, &result) == 1 && !result.linked &&
		R.FP == (uchar*)&callee && R.PC == p+2 && R.IC == 2,
		"CALL transfers but short callee bounds prevent link");
	/* Use a full-sized aligned frame for the actual successor. */
	R.FP = (uchar*)frame; R.PC = p; R.IC = 2;
	memset(callerframe, 0, sizeof callerframe);
	((Frame*)callerframe)->t = &type; frame[8] = (uintptr)callerframe;
	require(hostjitrun(&m, 0, 2, &result) == 2 && result.linked == 1 &&
		R.FP == (uchar*)callerframe && R.PC == p+3 &&
		R.IC == 1 && callerframe[4] == 31 &&
		((Frame*)callerframe)->lr == p+1, "CALL jumps into new frame");
	R.FP = (uchar*)frame; R.PC = p; R.IC = 2;
	frame[8] = (uintptr)H;
	require(hostjitrun(&m, 0, 2, &result) == 0 && !result.linked &&
		R.IC == 2 && R.FP == (uchar*)frame, "CALL guard never links");
	hostjitfree(&m); munmap(meta, metasize); meta = nil;
	/* A branch into a cached suffix must reload the live operand,
	 * not inherit the source branch result or replay the earlier store. */
	memset(p, 0, sizeof p);
	p[0].op = IJMP; p[0].add = SRC(AXXX)|DST(AIMM)|AXNON; p[0].d.ins = p+2;
	p[1].op = IMOVW; p[1].add = SRC(AIMM)|DST(AFP)|AXNON;
	p[1].s.imm = 99; p[1].d.ind = 72;
	p[2].op = IADDW; p[2].add = SRC(AIMM)|DST(AFP)|AXNON;
	p[2].s.imm = 1; p[2].d.ind = 72;
	require(hostjitcompile(&m), "compile cached suffix target");
	R.PC = p; R.IC = 2; R.FP = (uchar*)frame; frame[9] = 5;
	require(hostjitrun(&m, 0, 2, &result) == 2 && result.linked == 1 &&
		R.PC == p+3 && frame[9] == 6, "linked cached suffix reload");
	hostjitfree(&m); munmap(meta, metasize); meta = nil;

	/* A guarded successor is never entered by a native link. */
	p[2].op = IDIVW; p[2].s.imm = 0;
	require(hostjitcompile(&m), "compile guarded successor");
	R.PC = p; R.IC = 2; frame[9] = 5;
	require(hostjitrun(&m, 0, 2, &result) == 1 && !result.linked &&
		result.pc == p+2 && frame[9] == 5 && R.IC == 2,
		"guarded successor stays in dispatcher");
	hostjitfree(&m); munmap(meta, metasize); meta = nil;

	/* Module-data targets demand a bound established by the source. */
	memset(&md, 0, sizeof md);
	md.h.t = &small; small.size = sizeof md.values;
	R.MP = (uchar*)md.values;
	p[2].op = IMOVW; p[2].add = SRC(AIMM)|DST(AMP)|AXNON;
	p[2].s.imm = 31; p[2].d.ind = 16;
	require(hostjitcompile(&m), "compile module data target");
	R.PC = p; R.IC = 2;
	require(hostjitrun(&m, 0, 2, &result) == 1 && !result.linked &&
		md.values[2] == 0, "module target without source bound stays in C");
	hostjitfree(&m); munmap(meta, metasize); meta = nil;
	p[0].op = IBLTW; p[0].add = SRC(AMP)|DST(AIMM)|AXIMM;
	p[0].s.ind = 0; p[0].reg = 2;
	require(hostjitcompile(&m), "compile validated module edge");
	R.PC = p; R.IC = 2; md.values[0] = 1; small.size = 8;
	require(hostjitrun(&m, 0, 2, &result) == 1 && !result.linked &&
		md.values[2] == 0, "insufficient module target bound stops jump");
	R.PC = p; R.IC = 2; small.size = sizeof md.values;
	require(hostjitrun(&m, 0, 2, &result) == 2 && result.linked == 1 &&
		md.values[2] == 31, "validated module access links");
	hostjitfree(&m); munmap(meta, metasize); meta = nil;
	R.MP = H;
	/* The same native branch loop must respect both the single-link
	 * cap and the original chain cap, including an odd remaining cap. */
	memset(p, 0, sizeof p);
	p[0].op = IJMP; p[0].add = SRC(AXXX)|DST(AIMM)|AXNON; p[0].d.ins = p;
	require(hostjitcompile(&m), "compile linked loop");
	R.FP = (uchar*)frame; R.PC = p; R.IC = 20;
	require(hostjitrun(&m, 0, 20, &result) == 2 && result.linked == 1 &&
		R.IC == 19 && R.PC == p, "one native link per dispatch");
	R.IC = HostJitChainMax+3;
	require(hostjitchain(&m, 0, &chain, nil) == HostJitChainMax &&
		R.IC == 4 && R.PC == p, "native links count toward chain cap");
	hostjitfree(&m); munmap(meta, metasize); meta = nil;
	/* Keep linking enabled for the following guard-page retirement tests. */
	puts("HOSTED64-AMD64-JIT-NATIVE-LINK-DISPATCH PASS");
}

/* A simple RET can link to its runtime return PC, but only after its
 * own cleanup guards and a fresh validation of the caller's entry. */
static void
retlinkdispatch(void)
{
	Module m;
	Inst p[10];
	HostJitExit result;
	HostJitChainExit chain;
	Frame *f = (Frame*)frame, *cf = (Frame*)callerframe;
	Type small;
	int k, i;
	Inst *bad[9];
	struct { Heap h; uintptr values[8]; } md;
	memset(&m, 0, sizeof m);
	memset(p, 0, sizeof p);
	memset(f, 0, sizeof *f);
	memset(cf, 0, sizeof *cf);
	memset(&small, 0, sizeof small);
	m.prog = p; m.nprog = nelem(p); m.name = "RetLinkDispatch";
	active.link.m = &m; active.link.prog = p;
	R.M = &active.link; R.MP = H;
	f->t = cf->t = &type; type.size = sizeof frame;
	f->fp = (uchar*)cf;
	p[0].op = IMOVW; p[0].add = SRC(AIMM)|DST(AFP)|AXNON;
	p[0].s.imm = 19; p[0].d.ind = 72;
	p[1].op = IRET; p[1].add = SRC(AXXX)|DST(AXXX)|AXNON;
	p[3] = p[0]; p[3].s.imm = 99;
	p[4].op = IADDW; p[4].add = SRC(AIMM)|DST(AFP)|AXNON;
	p[4].s.imm = 1; p[4].d.ind = 72;
	p[6] = p[0]; p[6].s.imm = 31;
	p[8].op = IDIVW; p[8].add = SRC(AIMM)|DST(AFP)|AXNON;
	p[8].s.imm = 0; p[8].d.ind = 72;
	jitdirect = jitlink = jitretlink = 1;
	require(hostjitcompile(&m), "compile dynamic RET links");
	R.FP = (uchar*)f; R.PC = p; R.IC = 3;
	f->lr = p+4; callerframe[9] = 5; frame[9] = 0;
	require(hostjitrun(&m, 0, 3, &result) == 3 && result.linked == 2 &&
		!result.snapshot && result.linkpc == p+4 && result.transferred &&
		R.FP == (uchar*)cf && R.SP == (uchar*)f && R.PC == p+5 &&
		R.IC == 1 && callerframe[9] == 6 && frame[9] == 19,
		"RET links to cached caller suffix, exact debit and stack pop");
	R.FP = (uchar*)f; R.PC = p+1; R.IC = 2;
	f->lr = p+6; callerframe[9] = 0;
	require(hostjitrun(&m, 1, 2, &result) == 2 && result.linked == 1 &&
		R.PC == p+7 && R.IC == 1 && callerframe[9] == 31,
		"same RET site resolves a different runtime return target");
	R.FP = (uchar*)f; R.PC = p; R.IC = 2;
	callerframe[9] = 5; f->lr = p+4;
	require(hostjitrun(&m, 0, 2, &result) == 2 && !result.linked &&
		result.snapshot && R.PC == p+4 && R.IC == 1 && callerframe[9] == 5,
		"RET exact quantum no link");
	small.size = 64; cf->t = &small;
	R.FP = (uchar*)f; R.PC = p+1; R.IC = 2;
	require(hostjitrun(&m, 1, 2, &result) == 1 && !result.linked &&
		R.PC == p+4 && R.FP == (uchar*)cf && R.IC == 2 &&
		callerframe[9] == 5, "RET validates caller frame bounds");
	cf->t = nil;
	R.FP = (uchar*)f; R.PC = p+1; R.IC = 2;
	require(hostjitrun(&m, 1, 2, &result) == 1 && !result.linked &&
		R.PC == p+4 && R.IC == 2, "extended caller stays in dispatcher");
	cf->t = &type;
	bad[0] = (Inst*)((uintptr)p-1); bad[1] = p+nelem(p);
	bad[2] = (Inst*)((uintptr)(p+4)+1); bad[3] = &destination;
	bad[4] = p+2; /* unsupported opcode */
	bad[5] = p+8; /* guarded instruction */
	bad[6] = p+1; /* another transferring terminal */
	bad[7] = H; bad[8] = nil;
	for(i = 0; i < nelem(bad); i++){
		R.FP = (uchar*)f; R.PC = p+1; R.IC = 2;
		f->lr = bad[i];
		require(hostjitrun(&m, 1, 2, &result) == 1 && !result.linked &&
			result.snapshot && R.PC == bad[i] && R.IC == 2 &&
			callerframe[9] == 5, "RET rejects invalid/unsupported targets");
	}
	f->fp = nil; f->lr = p+4;
	R.FP = (uchar*)f; R.PC = p+1; R.IC = 2;
	require(hostjitrun(&m, 1, 2, &result) == 0 && !result.linked &&
		R.IC == 2 && R.FP == (uchar*)f, "root RET never links");
	f->fp = (uchar*)cf;
	R.FP = (uchar*)f; R.PC = p; R.IC = 3; k = profiled;
	require(hostjitchain(&m, 0, &chain, chainprofile) == 2 &&
		R.IC == 1 && R.PC == p+5 && chain.pc == (uintptr)(p+4) &&
		profiled == k+3, "linked RET preserves C chain accounting");
	hostjitfree(&m); munmap(meta, metasize); meta = nil;
	/* The same-module data bound must be established by the source
	 * dispatch; the actual indirect jump restores the RDX ABI argument. */
	memset(&md, 0, sizeof md);
	md.h.t = &small; small.size = sizeof md.values;
	R.MP = (uchar*)md.values;
	p[6].add = SRC(AIMM)|DST(AMP)|AXNON;
	p[6].d.ind = 16;
	p[0].add = SRC(AMP)|DST(AFP)|AXNON;
	p[0].s.ind = 0;
	require(hostjitcompile(&m), "compile RET module data target");
	f->lr = p+6; R.FP = (uchar*)f; R.PC = p+1; R.IC = 2;
	require(hostjitrun(&m, 1, 2, &result) == 1 && !result.linked &&
		md.values[2] == 0, "RET refuses unvalidated module bound");
	R.FP = (uchar*)f; R.PC = p; R.IC = 3; small.size = 8;
	require(hostjitrun(&m, 0, 3, &result) == 2 && !result.linked &&
		md.values[2] == 0, "RET refuses undersized module bound");
	R.FP = (uchar*)f; R.PC = p; R.IC = 3; small.size = sizeof md.values;
	require(hostjitrun(&m, 0, 3, &result) == 3 && result.linked == 2 &&
		md.values[2] == 31 && R.IC == 1 && R.PC == p+7,
		"RET links with validated module bound and restored RDX");
	R.FP = (uchar*)f; R.PC = p; R.IC = 3; md.values[2] = 0;
	require(jitrun(&m, 0, 3, &result, 0) == 2 && !result.linked &&
		R.IC == 2 && md.values[2] == 0, "C chain cap prevents RET link");
	hostjitfree(&m); munmap(meta, metasize); meta = nil;
	R.MP = H;
	/* Leave the feature enabled for the subsequent retiring helper
	 * guard-page tests, which must never consult the dynamic table. */
	puts("HOSTED64-AMD64-JIT-RET-LINK-DISPATCH PASS");
}

static void
multilinkdispatch(void)
{
	Module m;
	Inst p[4];
	HostJitExit result;
	HostJitChainExit chain;
	Frame *f = (Frame*)frame, *cf = (Frame*)callerframe;
	int k;

	memset(&m, 0, sizeof m);
	memset(p, 0, sizeof p);
	memset(f, 0, sizeof *f);
	memset(cf, 0, sizeof *cf);
	m.prog = p; m.nprog = nelem(p); m.name = "MultiLinkDispatch";
	active.link.m = &m; active.link.prog = p;
	R.M = &active.link; R.MP = H;
	f->t = cf->t = &type; type.size = sizeof frame;
	f->fp = (uchar*)cf; f->lr = p+1;
	p[0].op = IRET; p[0].add = SRC(AXXX)|DST(AXXX)|AXNON;
	p[1].op = IJMP; p[1].add = SRC(AXXX)|DST(AIMM)|AXNON;
	p[1].d.ins = p+3;
	p[3] = p[1]; p[3].d.ins = p+1;
	jitmulti = 1;
	require(hostjitcompile(&m), "compile multiple native successor links");
	R.FP = (uchar*)f; R.PC = p; R.IC = 30;
	require(hostjitrun(&m, 0, 30, &result) == HostJitChainMax &&
		result.nlinks == HostJitChainMax-1 && R.IC == 30-HostJitChainMax+1 &&
		R.PC == p+3 && R.FP == (uchar*)cf && R.SP == (uchar*)f,
		"dynamic RET followed by bounded native branch cycle");
	for(k = 0; k < result.nlinks; k++)
		require(result.links[k].pc == p+(k%2 ? 3 : 1) && result.links[k].n == 1,
			"ordered successor trace including repeated entries");
	R.PC = p+1; R.IC = 5;
	require(hostjitrun(&m, 1, 5, &result) == 5 && result.nlinks == 4 &&
		R.PC == p+3 && R.IC == 1, "multi-link quantum exhaustion");
	R.PC = p+1; R.IC = 30;
	require(jitrun(&m, 1, 30, &result, 2) == 3 && result.nlinks == 2 &&
		R.PC == p+3 && R.IC == 28, "remaining outer chain cap");
	R.PC = p+1; R.IC = 30;
	require(hostjitchain(&m, 1, &chain, nil) == HostJitChainMax &&
		R.PC == p+1 && R.IC == 30-HostJitChainMax+1 &&
		chain.pc == (uintptr)(p+3), "multi-link chain last opcode and cap");
	hostjitfree(&m); munmap(meta, metasize); meta = nil;
	/* CALL changes the frame, then two distinct leaf blocks consume
	 * different lengths. Stop before a later bound failure or short quantum. */
	memset(p, 0, sizeof p);
	p[0].op = ICALL; p[0].add = SRC(AFP)|DST(AIMM)|AXNON;
	p[0].s.ind = 64; p[0].d.ins = p+1;
	p[1].op = IMOVW; p[1].add = SRC(AIMM)|DST(AFP)|AXNON;
	p[1].s.imm = 13; p[1].d.ind = 72;
	p[2].op = IJMP; p[2].add = SRC(AXXX)|DST(AIMM)|AXNON;
	p[2].d.ins = p+3;
	p[3] = p[1]; p[3].s.imm = 27; p[3].d.ind = 80;
	require(hostjitcompile(&m), "compile multiple CALL successors");
	R.FP = (uchar*)f; R.PC = p; R.IC = 4;
	frame[8] = (uintptr)cf; callerframe[9] = callerframe[10] = 0;
	require(hostjitrun(&m, 0, 4, &result) == 4 && result.nlinks == 2 &&
		result.links[0].pc == p+1 && result.links[0].n == 2 &&
		result.links[1].pc == p+3 && result.links[1].n == 1 &&
		R.PC == p+4 && R.IC == 1 && R.FP == (uchar*)cf &&
		callerframe[9] == 13 && callerframe[10] == 27 && cf->lr == p+1,
		"CALL trace of unequal length successors and final PC");
	R.FP = (uchar*)f; R.PC = p; R.IC = 3;
	callerframe[10] = 0;
	require(hostjitrun(&m, 0, 3, &result) == 3 && result.nlinks == 1 &&
		R.IC == 1 && R.PC == p+3 && callerframe[10] == 0,
		"CALL multi-link stops before exhausted quantum");
	R.FP = (uchar*)f; R.PC = p; R.IC = 4;
	type.size = 80; /* enough for first successor, not second */
	require(hostjitrun(&m, 0, 4, &result) == 3 && result.nlinks == 1 &&
		R.IC == 2 && R.PC == p+3 && callerframe[10] == 0,
		"CALL multi-link stops before later frame bound failure");
	type.size = sizeof frame;
	hostjitfree(&m); munmap(meta, metasize); meta = nil;
	puts("HOSTED64-AMD64-JIT-MULTILINK-DISPATCH PASS");
}

/* A native branch, fused CALL, fused RET and caller continuation
 * must form one sequence, with exact prefix debit and trace accounting. */
static void
transferlinkdispatch(void)
{
	Module m;
	Inst p[8];
	HostJitExit result;
	Frame *f = (Frame*)frame, *cf = (Frame*)callerframe;
	Type managed;
	memset(&m, 0, sizeof m);
	memset(p, 0, sizeof p);
	memset(f, 0, sizeof *f);
	memset(cf, 0, sizeof *cf);
	memset(&managed, 0, sizeof managed);
	m.prog = p; m.nprog = nelem(p); m.name = "TransferLinkDispatch";
	active.link.m = &m; active.link.prog = p;
	R.M = &active.link; R.MP = H;
	f->t = cf->t = &type; type.size = sizeof frame;
	p[0].op = IJMP; p[0].add = SRC(AXXX)|DST(AIMM)|AXNON; p[0].d.ins = p+2;
	p[2].op = IMOVW; p[2].add = SRC(AIMM)|DST(AFP)|AXNON;
	p[2].s.imm = 11; p[2].d.ind = 72;
	p[3].op = ICALL; p[3].add = SRC(AFP)|DST(AIMM)|AXNON;
	p[3].s.ind = 64; p[3].d.ins = p+6;
	p[4] = p[2]; p[4].s.imm = 33;
	p[6] = p[2]; p[6].s.imm = 22;
	p[7].op = IRET; p[7].add = SRC(AXXX)|DST(AXXX)|AXNON;
	jittransferlink = 1;
	require(hostjitcompile(&m), "compile linked direct transfer suffixes");
	R.FP = (uchar*)f; R.PC = p; R.IC = 6;
	frame[8] = (uintptr)cf; frame[9] = callerframe[9] = 0;
	require(hostjitrun(&m, 0, 6, &result) == 6 && result.nlinks == 3 &&
		result.links[0].pc == p+2 && result.links[0].n == 2 &&
		result.links[1].pc == p+6 && result.links[1].n == 2 &&
		result.links[2].pc == p+4 && result.links[2].n == 1 &&
		R.PC == p+5 && R.IC == 1 && R.FP == (uchar*)f &&
		R.SP == (uchar*)cf && frame[9] == 33 && callerframe[9] == 22,
		"branch CALL RET caller sequence and exact cumulative debit");
	R.FP = (uchar*)f; R.PC = p; R.IC = 5;
	frame[9] = callerframe[9] = 0;
	require(hostjitrun(&m, 0, 5, &result) == 5 && result.nlinks == 2 &&
		R.PC == p+4 && R.IC == 1 && R.FP == (uchar*)f &&
		frame[9] == 11 && callerframe[9] == 22,
		"final linked transfer owns PC when quantum exhausted");
	R.FP = (uchar*)f; R.PC = p; R.IC = 6;
	frame[8] = (uintptr)H; frame[9] = 0;
	require(hostjitrun(&m, 0, 6, &result) == 2 && result.nlinks == 1 &&
		result.links[0].n == 1 && result.guardfailed &&
		R.PC == p+3 && R.IC == 5 && R.FP == (uchar*)f && frame[9] == 11,
		"linked CALL guard counts prefix once");
	R.FP = (uchar*)f; R.PC = p; R.IC = 6;
	managed.size = sizeof frame; managed.np = 1; cf->t = &managed;
	frame[8] = (uintptr)cf; callerframe[9] = 0;
	require(hostjitrun(&m, 0, 6, &result) == 3 && result.nlinks == 1 &&
		!result.guardfailed && R.PC == p+6 && R.IC == 4 &&
		R.FP == (uchar*)cf && callerframe[9] == 0,
		"managed RET deferred before executing its prefix");
	/* The immutable dynamic return table must set the new prefix too,
	 * including for successive RETs entered at a fused suffix. */
	cf->t = &type; cf->fp = (uchar*)f; cf->lr = p+4;
	f->fp = (uchar*)cf; f->lr = p+6;
	R.FP = (uchar*)f; R.PC = p+6; R.IC = 5;
	require(hostjitrun(&m, 6, 5, &result) == 5 && result.nlinks == 2 &&
		result.links[0].pc == p+6 && result.links[0].n == 2 &&
		R.PC == p+5 && R.IC == 1 && R.FP == (uchar*)f,
		"dynamic RET-to-RET suffix resets prefix and restores caller");
	/* Root RET must defer before the prefix and not call a helper.
	 * The source RET remains fully accounted even with no completed link. */
	f->fp = (uchar*)cf; f->lr = p+6; cf->fp = nil;
	R.FP = (uchar*)f; R.PC = p+6; R.IC = 5;
	callerframe[9] = 0;
	require(hostjitrun(&m, 6, 5, &result) == 2 && !result.nlinks &&
		!result.linked && !result.guardfailed && R.PC == p+6 &&
		R.IC == 4 && R.FP == (uchar*)cf && callerframe[9] == 0,
		"dynamic root RET deferred with no completed successor");
	cf->fp = (uchar*)f;
	cf->mr = &caller;
	R.FP = (uchar*)f; R.PC = p+6; R.IC = 5;
	require(hostjitrun(&m, 6, 5, &result) == 2 && !result.nlinks &&
		R.PC == p+6 && R.IC == 4 && callerframe[9] == 0,
		"dynamic module-return successor deferred");
	cf->mr = nil;
	cf->t = &type;
	hostjitfree(&m); munmap(meta, metasize); meta = nil;
	/* A branch into an independent CALL suffix may fail on its first
	 * instruction. The source branch is the only completed block. */
	p[0].d.ins = p+3;
	require(hostjitcompile(&m), "compile zero-prefix CALL guard");
	R.FP = (uchar*)f; R.PC = p; R.IC = 6;
	frame[8] = (uintptr)H; frame[9] = 0;
	require(hostjitrun(&m, 0, 6, &result) == 1 && !result.nlinks &&
		!result.linked && result.guardfailed && R.PC == p+3 &&
		R.IC == 6 && R.FP == (uchar*)f && frame[9] == 0,
		"zero-prefix CALL guard never counts attempted successor");
	hostjitfree(&m); munmap(meta, metasize); meta = nil;
	puts("HOSTED64-AMD64-JIT-TRANSFERLINK-DISPATCH PASS");
}

static void
chainretire(void)
{
	Module cm, *m;
	Inst cp[2], *p;
	HostJitChainExit result;
	void *cmeta;
	usize csize;
	Frame *f = (Frame*)frame, *cf = (Frame*)callerframe;

	memset(&cm, 0, sizeof cm);
	memset(cp, 0, sizeof cp);
	cm.prog = cp;
	cm.nprog = nelem(cp);
	cm.name = "ChainCaller";
	caller.m = &cm;
	caller.prog = cp;
	cf->t = &type;
	cp[0].op = IMOVW;
	cp[0].add = SRC(AIMM)|DST(AFP)|AXNON;
	cp[0].s.imm = 88;
	cp[0].d.ind = 64;
	require(hostjitcompile(&cm), "compile live caller");
	cmeta = meta; csize = metasize;
	meta = nil;

	m = mmap(nil, pagesize, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
	p = mmap(nil, pagesize, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
	require(m != MAP_FAILED && p != MAP_FAILED, "departing module pages");
	m->prog = p;
	m->nprog = 4;
	m->name = "ChainRetire";
	m->ref = 1;
	active.link.m = m;
	active.link.prog = p;
	active.h.ref = 1;
	f->t = &type;
	f->fp = (uchar*)callerframe;
	f->mr = &caller;
	/* A linked branch must defer the retiring RET suffix before
	 * executing its prefix. The next C dispatch may reclaim it. */
	p[0].op = IJMP; p[0].add = SRC(AXXX)|DST(AIMM)|AXNON;
	p[0].d.ins = p+2;
	p[2] = cp[0];
	p[3].op = IRET;
	p[3].add = SRC(AXXX)|DST(AXXX)|AXNON;
	R.M = &active.link;
	R.FP = (uchar*)frame;
	R.PC = p;
	R.IC = 4;
	reclaimbudget = 2; reclaimend = 4;
	reclaimpc = cp;
	profiled = profilesnapshot = 0;
	require(hostjitcompile(m), "compile retiring module");
	require(hostjitchain(m, 0, &result, chainprofile) == 3 &&
		R.IC == 1 && R.M == &caller && R.PC == cp+1 &&
		callerframe[8] == 88 && result.op == IMOVW &&
		profiled == 4 && profilesnapshot == 1,
		"chain resumes live caller after source text and metadata revoked");
	munmap(p, pagesize);
	munmap(m, pagesize);
	munmap(meta, metasize);
	meta = cmeta; metasize = csize;
	hostjitfree(&cm);
	munmap(meta, metasize);
	meta = nil;
	puts("HOSTED64-AMD64-JIT-CHAIN-RETIRE PASS");
}

/* Run independently of the synthetic dispatcher cases, which deliberately
 * override individual switches and mutate internal state. */
static void
configtest(void)
{
	static char *names[] = {
		"CACHE", "DIRECT", "LINK", "RETLINK", "MULTILINK", "TRANSFERLINK",
		"LINKFAST", "CHAIN", "MOVP", "FRAME", "FRAMEINLINE", "MFRAME",
		"MFRAMEINLINE", "CALL", "MCALL", "RET",
	};
	char name[64];
	int i;

	for(i = 0; i < nelem(names); i++){
		snprintf(name, sizeof name, "INFERNO_WIN_JIT_%s", names[i]);
		require(unsetenv(name) == 0, "clear option");
	}
	jitreadconfig();
	require(jitoptimize && jitdirect && jitlink && jitretlink && jitmulti &&
		jittransferlink && jitlinkfast && !hostjitchainmode &&
		jitframeinline && jitmframeinline, "default linkfast switches");
	require(jitmanaged == 3 && jitframes == 3 && jitmframes == 3 &&
		jitcalls == 3 && jitmcalls == 3 && jitrets == 3, "default fused-only modes");
	for(i = 0; i < nelem(names); i++){
		snprintf(name, sizeof name, "INFERNO_WIN_JIT_%s", names[i]);
		require(setenv(name, "0", 1) == 0, "disable option");
	}
	jitreadconfig();
	require(!jitoptimize && !jitdirect && !jitlink && !jitretlink && !jitmulti &&
		!jittransferlink && !jitlinkfast && !hostjitchainmode &&
		!jitframeinline && !jitmframeinline && !jitmanaged && !jitframes &&
		!jitmframes && !jitcalls && !jitmcalls && !jitrets, "all explicit zero overrides");
	require(setenv("INFERNO_WIN_JIT_FRAME", "1", 1) == 0 &&
		setenv("INFERNO_WIN_JIT_MFRAME", "2", 1) == 0 &&
		setenv("INFERNO_WIN_JIT_MOVP", "", 1) == 0 &&
		setenv("INFERNO_WIN_JIT_MCALL", "bogus", 1) == 0 &&
		setenv("INFERNO_WIN_JIT_CHAIN", "1", 1) == 0 &&
		setenv("INFERNO_WIN_JIT_LINK", "2", 1) == 0,
		"mixed overrides");
	jitreadconfig();
	require(jitframes == 1 && jitmframes == 2 && !jitmanaged &&
		!jitmcalls && hostjitchainmode && !jitlink, "exact mode decoding");
	for(i = 0; i < nelem(names); i++){
		snprintf(name, sizeof name, "INFERNO_WIN_JIT_%s", names[i]);
		require(unsetenv(name) == 0, "restore defaults");
	}
	require(setenv("INFERNO_WIN_JIT_LINK", "0", 1) == 0, "disable LINK");
	jitreadconfig();
	require(!jitlink && !jitmulti && !jittransferlink, "LINK dependency");
	require(unsetenv("INFERNO_WIN_JIT_LINK") == 0 &&
		setenv("INFERNO_WIN_JIT_DIRECT", "0", 1) == 0, "disable DIRECT");
	jitreadconfig();
	require(jitlink && jitmulti && !jitdirect && !jittransferlink, "DIRECT dependency");
	require(unsetenv("INFERNO_WIN_JIT_DIRECT") == 0 &&
		setenv("INFERNO_WIN_JIT_MULTILINK", "0", 1) == 0, "disable MULTILINK");
	jitreadconfig();
	require(jitlink && jitdirect && !jitmulti && !jittransferlink, "MULTILINK dependency");
	puts("HOSTED64-AMD64-JIT-DEFAULT-CONFIG PASS");
}

int
main(int argc, char **argv)
{
	Module *m;
	Inst *p;
	HostJitExit result;
	Frame *f = (Frame*)frame;

	if(argc == 2 && strcmp(argv[1], "--config") == 0){
		configtest();
		return 0;
	}
	pagesize = sysconf(_SC_PAGESIZE);
	/* Keep the existing dispatch regression's baseline independent of
	 * the production defaults. DIRECT and LINKFAST come from the runner. */
	require(setenv("INFERNO_WIN_JIT_MOVP", "0", 1) == 0 &&
		setenv("INFERNO_WIN_JIT_MFRAME", "0", 1) == 0 &&
		setenv("INFERNO_WIN_JIT_FRAMEINLINE", "0", 1) == 0 &&
		setenv("INFERNO_WIN_JIT_MFRAMEINLINE", "0", 1) == 0, "baseline helpers");
	require(setenv("INFERNO_WIN_JIT_RET", "2", 1) == 0, "enable fused RET");
	require(setenv("INFERNO_WIN_JIT_CALL", "2", 1) == 0, "enable fused CALL");
	require(setenv("INFERNO_WIN_JIT_CACHE", "1", 1) == 0, "enable short entries");
	require(setenv("INFERNO_WIN_JIT_FRAME", "2", 1) == 0, "enable FRAME");
	require(setenv("INFERNO_WIN_JIT_MCALL", "2", 1) == 0, "enable MCALL");
	require(setenv("INFERNO_WIN_JIT_CHAIN", "1", 1) == 0, "enable chain");
	require(setenv("INFERNO_WIN_JIT_LINK", "0", 1) == 0, "baseline before link tests");
	require(setenv("INFERNO_WIN_JIT_RETLINK", "0", 1) == 0, "baseline before RET links");
	require(setenv("INFERNO_WIN_JIT_MULTILINK", "0", 1) == 0, "baseline before multiple links");
	require(setenv("INFERNO_WIN_JIT_TRANSFERLINK", "0", 1) == 0, "baseline before transfer links");
	require(hostjitinit(), "initialize JIT");
	calldispatch();
	inlineframedispatch();
	inlinemframedispatch();
	chaindispatch();
	if(jitlinkfast)
		cflag = 1;
	linkdispatch();
	retlinkdispatch();
	multilinkdispatch();
	transferlinkdispatch();
	if(jitlinkfast)
		puts("HOSTED64-AMD64-JIT-LINKFAST-DISPATCH PASS");
	m = mmap(nil, pagesize, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
	p = mmap(nil, pagesize, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
	require(m != MAP_FAILED && p != MAP_FAILED, "source pages");
	m->prog = p;
	m->nprog = 2;
	m->name = "RetLifetime";
	m->ref = 1;
	active.link.m = m;
	active.h.ref = 1;
	f->t = &type;
	type.size = sizeof frame;
	f->mr = &caller;
	f->fp = nil;
	p[0].op = IMOVW;
	p[0].add = SRC(AIMM)|DST(AFP)|AXNON;
	p[0].s.imm = 19;
	p[0].d.ind = 64;
	p[1].op = IRET;
	p[1].add = SRC(AXXX)|DST(AXXX)|AXNON;
	R.M = &active.link;
	R.FP = (uchar*)frame;
	R.PC = p;
	R.MP = H;
	R.IC = 2;
	require(hostjitcompile(m), "compile source block");
	/* Guard failure must preserve the module and not debit the prefix. */
	require(hostjitrun(m, 0, 2, &result) == 1 && !result.transferred &&
		!result.snapshot && result.pc == p+1 && R.IC == 2 && frame[8] == 19,
		"root guard returns only completed prefix");
	f->fp = (uchar*)callerframe;
	/* On return three source pages are inaccessible. Only the snapshot
	 * and transferred VM state may be consulted. */
	require(hostjitrun(m, 0, 2, &result) == 2 &&
		result.transferred && result.snapshot &&
		result.ops[0] == IMOVW && result.ops[1] == IRET &&
		result.pc == &destination && R.PC == &destination &&
		R.FP == (uchar*)callerframe && R.M == &caller && R.IC == 1,
		"return from revoked source with stable opcode snapshot");
	munmap(p, pagesize);
	munmap(m, pagesize);
	munmap(meta, metasize);
	puts("HOSTED64-AMD64-JIT-RET-LIFETIME PASS");
	meta = nil;
	chainretire();
	return 0;
}
