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
	USED(s); USED(d);
	abort();
}

uintptr __attribute__((ms_abi))
hostjitmframe(Modlink **s, void **d, WORD *m, WORD i)
{
	USED(s); USED(d); USED(m); USED(i);
	abort();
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
	abort();
}

uintptr __attribute__((ms_abi))
hostjitret(void)
{
	Module *m = R.M->m;
	Inst *p = m->prog;

	require(R.IC == 1 && R.PC == p+2, "prefix debit and precise RET PC");
	hostjitretreport();
	hostjitfree(m);
	require(mprotect(p, pagesize, PROT_NONE) == 0, "revoke Dis text");
	require(mprotect(m, pagesize, PROT_NONE) == 0, "revoke source module");
	R.PC = &destination;
	R.M = &caller;
	R.FP = (uchar*)callerframe;
	R.IC = 1;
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

int
main(void)
{
	Module *m;
	Inst *p;
	HostJitExit result;
	Frame *f = (Frame*)frame;

	pagesize = sysconf(_SC_PAGESIZE);
	require(setenv("INFERNO_WIN_JIT_RET", "2", 1) == 0, "enable fused RET");
	require(setenv("INFERNO_WIN_JIT_CALL", "2", 1) == 0, "enable fused CALL");
	require(setenv("INFERNO_WIN_JIT_CACHE", "1", 1) == 0, "enable short entries");
	require(hostjitinit(), "initialize JIT");
	calldispatch();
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
	return 0;
}
