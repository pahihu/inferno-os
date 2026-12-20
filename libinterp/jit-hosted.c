/*
 * Hosted hybrid JIT: native leaf blocks retain Dis text, PCs, scheduler,
 * exception dispatch, GC and complex operations in the interpreter.
 */
#ifndef NT_AMD64
#include <sys/mman.h>
#ifdef MACOSX_ARM64
#include <pthread.h>
#endif
#endif
#include "lib9.h"
#include "isa.h"
#include "interp.h"

#ifdef HOSTED_HYBRID_JIT
#ifdef NT_AMD64
#include "jit-winmem.h"
#endif
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
#include "jit-amd64-emit.h"
typedef uchar JitUnit;
#define JitRet 0xc3
static const JitUnit jitpad[] = {0xf3, 0x0f, 0x1e, 0xfa}; /* ENDBR64 */
typedef uintptr (__attribute__((ms_abi)) *JitFn)(uchar*, uchar*, void*, Inst**);
#else
#include "jit-arm64-emit.h"
typedef uint JitUnit;
#define JitRet 0xd65f03c0U
static const JitUnit jitpad[] = {0xd503245fU}; /* BTI c */
typedef uintptr (*JitFn)(uchar*, uchar*);
#endif

enum {
	JitSlot = 4096,
	JitSlots = 16*1024,
	JitArenaSize = JitSlots*JitSlot,
};
typedef struct JitEntry JitEntry;
typedef struct JitModule JitModule;
struct JitEntry {
	uint off;       /* byte offset into immutable executable block */
	uint fp, mp;    /* bounds of frame and module accesses */
	int n;          /* Dis instructions through the common block return */
	int kind, features;
	Inst *target;   /* validated Dis target of a branch terminator */
};
struct JitModule {
	int slot, slots;
	int reported, features;
	JitEntry entry[1];
};

/*
 * Single MAP_JIT reservation, so hardened-runtime builds do not need multiple
 * JIT mappings.  Slot bitmap and all compiler metadata live in normal RW data.
 * Linux and Windows use inaccessible reservations with per-module RW to RX transitions.
 * Allocation, publication, execution and reclamation run under the Dis VM lock.
 */
static uchar *arena;
static uchar occupied[JitSlots];
static usize slotsize = JitSlot;
static int nslots = JitSlots;

int
hostjitinit(void)
{
	void *p;
#if !defined(MACOSX_ARM64)
	long pagesize;
#endif

	if(arena != nil)
		return 1;
#ifdef NT_AMD64
	pagesize = winjitpagesize();
	if(pagesize <= 0 || pagesize > JitArenaSize)
		return 0;
	if((usize)pagesize > slotsize)
		slotsize = pagesize;
	if(slotsize % pagesize || JitArenaSize % slotsize)
		return 0;
	nslots = JitArenaSize/slotsize;
	p = winjitreserve(JitArenaSize);
	if(p == nil)
		return 0;
#elif defined(MACOSX_ARM64)
	if(!pthread_jit_write_protect_supported_np())
		return 0;
	p = mmap(nil, JitArenaSize, PROT_READ|PROT_WRITE|PROT_EXEC,
		MAP_PRIVATE|MAP_ANON|MAP_JIT, -1, 0);
#else
	/* Linux ARM64 supports 4, 16 and 64 KiB kernel pages. A slot must
	 * never share a page with another module when permissions change. */
	pagesize = sysconf(_SC_PAGESIZE);
	if(pagesize <= 0 || pagesize > JitArenaSize)
		return 0;
	if((usize)pagesize > slotsize)
		slotsize = pagesize;
	if(slotsize % pagesize || JitArenaSize % slotsize)
		return 0;
	nslots = JitArenaSize/slotsize;
	p = mmap(nil, JitArenaSize, PROT_NONE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
#endif
#ifndef NT_AMD64
	if(p == MAP_FAILED)
		return 0;
#endif
	arena = p;
#ifdef MACOSX_ARM64
	pthread_jit_write_protect_np(1);
#endif
	return 1;
}

static int
jitreserve(int slots)
{
	int i, n, start;

	for(i = n = 0; i < nslots; i++){
		if(occupied[i]){
			n = 0;
			continue;
		}
		if(++n == slots){
			start = i+1-n;
			memset(occupied+start, 1, n);
			return start;
		}
	}
	return -1;
}

void
hostjitfree(Module *m)
{
	JitModule *j;

	j = m->jit;
	if(j == nil)
		return;
	m->jit = nil;
#ifdef NT_AMD64
	/* If decommit fails, keep these slots reserved rather than reuse them. */
	if(winjitdecommit(arena+j->slot*slotsize, j->slots*slotsize))
#endif
		memset(occupied+j->slot, 0, j->slots);
	free(j);
}

/* The loader has already relocated immediate Dis branch targets. Validate
 * again here before accepting them in the native entry table. */
static int
jitencode(Module *m, int index, JitEmit *e)
{
	uintptr pc, base, off;
	if(!jitemit(&m->prog[index], e))
		return 0;
	if(e->kind == JitBranch){
		pc = (uintptr)m->prog[index].d.ins;
		base = (uintptr)m->prog;
		off = pc-base;
		if(pc < base || off % sizeof(Inst) ||
		   off / sizeof(Inst) >= (uintptr)m->nprog)
			return 0;
	}
	return e->n;
}

/*
 * Compile maximal short runs of direct, nontrapping scalar instructions.
 * Generate an entry for every Dis PC in a run: a jump into the middle of a
 * block starts that suffix, not the preceding instructions.  Unsupported
 * operations, short remaining quanta or out-of-range operands use the VM.
 */
int
hostjitcompile(Module *m)
{
	int i, k, first, n, slots, slot, kind, features;
	Inst *target;
	uint fp, mp;
	JitUnit *buf;
	usize words, pos, size;
	JitEmit e;
	JitEntry *b;
	JitModule *j;

	if(m->jit != nil)
		return 1;
	if(m->nprog <= 0)
		return 1;
	if(!hostjitinit())
		return 0;
	/* Upper bound: each emitted instruction has an entry and a return. */
	words = 0;
	for(i = 0; i < m->nprog; i++)
		if(jitencode(m, i, &e))
			words += e.n+nelem(jitpad)+1;
	if(words == 0)
		return 1;      /* nothing safe to compile */
	if(words > JitArenaSize/sizeof(JitUnit))
		return 0;
	j = mallocz(sizeof(*j)+(m->nprog-1)*sizeof(JitEntry), 1);
	buf = malloc(words*sizeof(JitUnit));
	if(j == nil || buf == nil){
		free(j);
		free(buf);
		return 0;
	}
	pos = 0;
	for(i = 0; i < m->nprog; ){
		first = i;
		n = 0;
		kind = JitLinear;
		target = nil;
		while(i < m->nprog && n < JitBlockMax && jitencode(m, i, &e)){
			/* Guards must be standalone so fallback cannot replay stores.
			 * ARM64 FP is standalone; direct AMD64 FP sets its own PC. */
			if(n && (e.kind == JitGuard || e.kind == JitSingle
#if !defined(NT_AMD64) && !defined(AMD64_HYBRID_TEST)
			   || (e.features & JitReals)
#endif
			   ))
				break;
			b = &j->entry[i];
			b->off = pos*sizeof(JitUnit);
			b->fp = e.fp;
			b->mp = e.mp;
			b->features = e.features;
			memmove(buf+pos, jitpad, sizeof(jitpad));
			pos += nelem(jitpad);
			memmove(buf+pos, e.w, e.n*sizeof(JitUnit));
			pos += e.n;
			n++;
			kind = e.kind;
			if(kind == JitBranch)
				target = m->prog[i].d.ins;
			i++;
			if(kind != JitLinear)
				break;
		}
		if(n == 0){
			i++;
			continue;
		}
		buf[pos++] = JitRet;
		fp = mp = 0;
		features = 0;
		for(k = i-1; k >= first; k--){
			b = &j->entry[k];
			if(fp < b->fp)
				fp = b->fp;
			if(mp < b->mp)
				mp = b->mp;
			b->fp = fp;
			b->mp = mp;
			b->n = i-k;
			b->kind = kind;
			b->target = target;
			features |= b->features;
			b->features = features;
		}
	}
	size = pos*sizeof(JitUnit);
	slots = (size+slotsize-1)/slotsize;
	slot = jitreserve(slots);
	if(slot < 0){
		free(buf);
		free(j);
		return 0;
	}
	j->slot = slot;
	j->slots = slots;
	/*
	 * The only writable interval. No VM calls, allocation, callbacks or
	 * possible Dis longjmp here. On Darwin write permission is per host thread.
	 * Publish the entry table only after restoring RX and flushing caches.
	 */
#ifdef NT_AMD64
	if(!winjitpublish(arena+slot*slotsize, slots*slotsize, buf, size))
		goto publishfailed;
#elif defined(MACOSX_ARM64)
	pthread_jit_write_protect_np(0);
	memmove(arena+slot*slotsize, buf, size);
	pthread_jit_write_protect_np(1);
#else
	/* Only the reserved pages are writable. No RWX mappings, including
	 * on systems with pages larger than the original 4 KiB slot. */
	if(mprotect(arena+slot*slotsize, slots*slotsize, PROT_READ|PROT_WRITE) < 0)
		goto publishfailed;
	memmove(arena+slot*slotsize, buf, size);
	if(mprotect(arena+slot*slotsize, slots*slotsize, PROT_READ|PROT_EXEC) < 0)
		goto publishfailed;
#endif
#ifndef NT_AMD64
	segflush(arena+slot*slotsize, size);
#endif
	free(buf);
	m->jit = j;
	return 1;
#ifndef MACOSX_ARM64
publishfailed:
#ifdef NT_AMD64
	if(winjitdecommit(arena+slot*slotsize, slots*slotsize))
#endif
		memset(occupied+slot, 0, slots);
	free(buf);
	free(j);
	return 0;
#endif
}

int
hostjitrun(Module *m, int index, int budget, Inst **nextpc)
{
	JitModule *j;
	JitEntry *b;
	Frame *f;
	Type *t;
	JitFn fn;
	uintptr result;
	int features;

	j = m->jit;
	if(j == nil || index < 0 || index >= m->nprog)
		return 0;
	b = &j->entry[index];
	if(b->n == 0 || b->n > budget)
		return 0;
	if(b->fp != 0){
		f = (Frame*)R.FP;
		if(f == nil)
			return 0;
		t = f->t;
		if(t == nil)
			t = SEXTYPE(f)->reg.TR;
		if(t == nil || t->size < b->fp)
			return 0;
	}
	if(b->mp != 0){
		if(R.MP == nil || R.MP == H)
			return 0;
		t = D2H(R.MP)->t;
		if(t == nil || t->size < b->mp)
			return 0;
	}
	fn = (JitFn)(arena+j->slot*slotsize+b->off);
	/* New interpreter threads start RX; every publisher restores RX too.
	 * ARM64 FP and guarded operations run standalone; AMD64 direct SSE2
	 * may share a block and publishes the precise Dis PC at each FP op. */
	if((b->features & JitReals) || b->kind == JitGuard)
		R.PC = m->prog+index+1;
	#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
	result = fn(R.FP, R.MP, nil, &R.PC);
#else
	result = fn(R.FP, R.MP);
#endif
	if((b->features & JitReals) || b->kind == JitGuard)
		R.PC = m->prog+index;
	if(b->kind == JitGuard && result == 0)
		return 0;  /* retry the untouched instruction in Dis */
	*nextpc = b->kind == JitBranch && result ? b->target : m->prog+index+b->n;
	if(cflag > 1 && !j->reported){
		j->reported = 1;
		print(HOSTJIT_ARCH " JIT: %s native block executed\n", m->name);
	}
	if(cflag > 1){
		features = b->features & ~j->features;
		j->features |= features;
		if(features & JitBranches)
			print(HOSTJIT_ARCH " JIT: %s native branch executed\n", m->name);
		if(features & JitShifts)
			print(HOSTJIT_ARCH " JIT: %s native shift executed\n", m->name);
		if(features & JitDivides)
			print(HOSTJIT_ARCH " JIT: %s native division executed\n", m->name);
		if(features & JitReals)
			print(HOSTJIT_ARCH " JIT: %s native real executed\n", m->name);
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
		if(features & JitArrays)
			print(HOSTJIT_ARCH " JIT: %s native array index executed\n", m->name);
		if(features & JitIndirect)
			print(HOSTJIT_ARCH " JIT: %s native indirect executed\n", m->name);
#endif
	}
	return b->n;
}
#endif
