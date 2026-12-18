/*
 * Hosted Apple Silicon JIT.  The legacy ARM64 full-module translator remains
 * disabled on Darwin: its native PC relocation and helper calls need work.
 * This block compiler retains Dis PCs and the interpreter's ABI and GC.
 */
#ifdef MACOSX_ARM64
#include <sys/mman.h>
#include <pthread.h>
#include "lib9.h"
#include "isa.h"
#include "interp.h"
#include "jit-arm64-emit.h"

enum {
	JitSlot = 4096,
	JitSlots = 16*1024,
	JitArenaSize = JitSlots*JitSlot,
	JitRet = 0xd65f03c0U,
	JitBti = 0xd503245fU,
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
 * Allocation, publication, execution and reclamation run under the Dis VM lock.
 */
static uchar *arena;
static uchar occupied[JitSlots];

int
arm64jitinit(void)
{
	void *p;

	if(arena != nil)
		return 1;
	if(!pthread_jit_write_protect_supported_np())
		return 0;
	p = mmap(nil, JitArenaSize, PROT_READ|PROT_WRITE|PROT_EXEC,
		MAP_PRIVATE|MAP_ANON|MAP_JIT, -1, 0);
	if(p == MAP_FAILED)
		return 0;
	arena = p;
	pthread_jit_write_protect_np(1);
	return 1;
}

static int
jitreserve(int slots)
{
	int i, n, start;

	for(i = n = 0; i < JitSlots; i++){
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
arm64jitfree(Module *m)
{
	JitModule *j;

	j = m->jit;
	if(j == nil)
		return;
	m->jit = nil;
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
arm64jitcompile(Module *m)
{
	int i, k, first, n, slots, slot, kind, features;
	Inst *target;
	uint fp, mp, *buf;
	usize words, pos, size;
	JitEmit e;
	JitEntry *b;
	JitModule *j;

	if(m->jit != nil)
		return 1;
	if(m->nprog <= 0)
		return 1;
	if(!arm64jitinit())
		return 0;
	/* Upper bound: each emitted instruction has an entry and a return. */
	words = 0;
	for(i = 0; i < m->nprog; i++)
		if(jitencode(m, i, &e))
			words += e.n+2;
	if(words == 0)
		return 1;      /* nothing safe to compile */
	if(words > JitArenaSize/sizeof(uint))
		return 0;
	j = mallocz(sizeof(*j)+(m->nprog-1)*sizeof(JitEntry), 1);
	buf = malloc(words*sizeof(uint));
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
			/* Guarded and FP instructions have their own entry so that
			 * fallback/fault cannot replay prior side effects. */
			if(n && (e.kind == JitGuard || e.kind == JitSingle ||
			   (e.features & JitReals)))
				break;
			b = &j->entry[i];
			b->off = pos*sizeof(uint);
			b->fp = e.fp;
			b->mp = e.mp;
			b->features = e.features;
			buf[pos++] = JitBti; /* valid indirect call landing pad; NOP on older cores */
			memmove(buf+pos, e.w, e.n*sizeof(uint));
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
	size = pos*sizeof(uint);
	slots = (size+JitSlot-1)/JitSlot;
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
	 * possible Dis longjmp here. Write permission is per host thread.
	 * Publish the entry table only after restoring RX and flushing caches.
	 */
	pthread_jit_write_protect_np(0);
	memmove(arena+slot*JitSlot, buf, size);
	pthread_jit_write_protect_np(1);
	segflush(arena+slot*JitSlot, size);
	free(buf);
	m->jit = j;
	return 1;
}

int
arm64jitrun(Module *m, int index, int budget, Inst **nextpc)
{
	JitModule *j;
	JitEntry *b;
	Frame *f;
	Type *t;
	uintptr (*fn)(uchar*, uchar*);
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
	fn = (uintptr(*)(uchar*, uchar*))(arena+j->slot*JitSlot+b->off);
	/* New interpreter threads start RX; every publisher restores RX too.
	 * FP operations are standalone, with the same exception PC as Dis. */
	if(b->features & JitReals)
		R.PC = m->prog+index+1;
	result = fn(R.FP, R.MP);
	if(b->features & JitReals)
		R.PC = m->prog+index;
	if(b->kind == JitGuard && result == 0)
		return 0;  /* retry the untouched instruction in Dis */
	*nextpc = b->kind == JitBranch && result ? b->target : m->prog+index+b->n;
	if(cflag > 1 && !j->reported){
		j->reported = 1;
		print("ARM64 JIT: %s native block executed\n", m->name);
	}
	if(cflag > 1){
		features = b->features & ~j->features;
		j->features |= features;
		if(features & JitBranches)
			print("ARM64 JIT: %s native branch executed\n", m->name);
		if(features & JitShifts)
			print("ARM64 JIT: %s native shift executed\n", m->name);
		if(features & JitDivides)
			print("ARM64 JIT: %s native division executed\n", m->name);
		if(features & JitReals)
			print("ARM64 JIT: %s native real executed\n", m->name);
	}
	return b->n;
}
#endif
