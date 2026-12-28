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
typedef uintptr (__attribute__((ms_abi)) *JitFn)(uchar*, uchar*, JitHelper, REG*);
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
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
	int ownfeatures;
	uint shortoff, shortfp, shortmp; /* compact singleton, offset plus one */
	int shortfeatures;
#endif
	Inst *target;   /* validated Dis target of a branch terminator */
};
struct JitModule {
	int slot, slots;
	int reported, features;
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
	int fused, partial, shortreported, movpfused, mframefused, mframeextend, mcallfused;
	int retfused, retextend, retmodule, retlast;
	int framefused, frameextend, callfused;
	int directcallreported, directretreported, callhelperreported, rethelperreported;
#endif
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
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
/* Keep the verified fused backend as default until the experimental code
 * selection has a reproducible gain on native Windows. Read once per VM. */
static int jitoptimize, jitdirect;
int hostjitchainmode;
static HostJitChainStats chainstats;
static int jitmanaged, jitmframes, jitmcalls, jitrets, jitframes, jitcalls;

static int
jithelpermode(char *name)
{
	char *opt = getenv(name);
	return opt == nil ? 0 : strcmp(opt, "1") == 0 ? 1 :
		strcmp(opt, "2") == 0 ? 2 : strcmp(opt, "3") == 0 ? 3 : 0;
}

static int
jitfusedonly(int features)
{
	return ((features & JitMovp) && jitmanaged == 3) ||
		((features & JitFrame) && jitframes == 3) ||
		((features & JitMframe) && jitmframes == 3) ||
		((features & JitCall) && jitcalls == 3) ||
		((features & JitMcall) && jitmcalls == 3) ||
		((features & JitReturn) && jitrets == 3);
}
#endif

int
hostjitinit(void)
{
	void *p;
#if !defined(MACOSX_ARM64)
	long pagesize;
#endif

	if(arena != nil)
		return 1;
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
	{
		char *opt = getenv("INFERNO_WIN_JIT_CACHE");
		jitoptimize = opt != nil && strcmp(opt, "1") == 0;
		jitdirect = jithelpermode("INFERNO_WIN_JIT_DIRECT") == 1;
		hostjitchainmode = jithelpermode("INFERNO_WIN_JIT_CHAIN") == 1;
		/* Helpers remain experimental pending native Windows tests. */
		jitmanaged = jithelpermode("INFERNO_WIN_JIT_MOVP");
		jitframes = jithelpermode("INFERNO_WIN_JIT_FRAME");
		jitmframes = jithelpermode("INFERNO_WIN_JIT_MFRAME");
		jitcalls = jithelpermode("INFERNO_WIN_JIT_CALL");
		jitmcalls = jithelpermode("INFERNO_WIN_JIT_MCALL");
		jitrets = jithelpermode("INFERNO_WIN_JIT_RET");
	}
#endif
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
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
	if((!jitmanaged && m->prog[index].op == IMOVP) ||
	   (!jitframes && m->prog[index].op == IFRAME) ||
	   (!jitmframes && m->prog[index].op == IMFRAME) ||
	   (!jitcalls && m->prog[index].op == ICALL) ||
	   (!jitmcalls && m->prog[index].op == IMCALL) ||
	   (!jitrets && m->prog[index].op == IRET))
		return 0;
	if(!(jitdirect ? jitemitdirect(&m->prog[index], e) : jitemit(&m->prog[index], e)))
		return 0;
	if(jitmanaged >= 2 && (e->features & JitMovp) &&
	   !jitbindmovp(e, hostjitmovp))
		return 0;
	if(e->features & JitCall){
		if(jitdirect)
			e->kind = jitcalls >= 2 ? JitTail : JitSingle;
		else if(!jitbindcall(e, hostjitcall, jitcalls >= 2))
			return 0;
	}
	if((e->features & JitMcall) && !jitbindmcall(e, hostjitmcall, jitmcalls >= 2))
		return 0;
	if((e->features & JitReturn) && !jitbindret(e, hostjitret, jitrets >= 2))
		return 0;
	if((e->features & JitFrame) && !jitbindframe(e, hostjitframe, jitframes >= 2))
		return 0;
	if((e->features & JitMframe) &&
	   !jitbindmframe(e, hostjitmframe, jitmframes >= 2))
		return 0;
#else
	if(!jitemit(&m->prog[index], e))
		return 0;
#endif
	if(e->kind == JitBranch
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
	   || (e->features & JitCall)
#endif
	){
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
 * Compile maximal short runs of supported scalar instructions.
 * Generate an entry for every Dis PC in a run: a jump into the middle of a
 * block starts that suffix, not the preceding instructions. Compact AMD64
 * direct ops also have a singleton for a short remaining quantum. Other
 * unsupported or out-of-range operands use the VM.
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
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
	JitEmit fast;
	JitCache cache, next, empty, single, restore, reload[JitBlockMax];
	int prevstore;
#endif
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
			words += e.n+nelem(jitpad)+1
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
				+(jitoptimize ? 128 : 2) /* epilogue and optional stubs */
#endif
				;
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
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
		memset(&cache, 0, sizeof cache);
		prevstore = 0;
#endif
		while(i < m->nprog && n < JitBlockMax && jitencode(m, i, &e)){
			/* ARM64 retains standalone guards. AMD64 can return the
			 * completed prefix using the failing instruction's PC. */
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
			if((n && e.kind == JitSingle) ||
			   (!n && e.kind == JitTail && jitfusedonly(e.features)))
#else
			if(n && (e.kind == JitGuard || e.kind == JitSingle ||
			   (e.features & JitReals)))
#endif
				break;
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
			/* The normal lowering is still the validity reference.
			 * Use the direct path only when it is supported and bounded. */
			if(jitoptimize && jitfast(m->prog+i, &fast, &cache, &next, &reload[n]) &&
			   fast.n <= e.n+16){
				e = fast;
				if(prevstore && jitcanomit(m->prog+i, &reload[n], &next)){
					pos -= prevstore;
					e.features |= JitStoreElide;
				}
				cache = next;
			}else{
				memset(&cache, 0, sizeof cache);
				memset(&reload[n], 0, sizeof reload[n]);
			}
			prevstore = e.storelen;
#endif
			b = &j->entry[i];
			b->off = pos*sizeof(JitUnit);
			b->fp = e.fp;
			b->mp = e.mp;
			b->features = e.features;
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
			b->ownfeatures = e.features;
#endif
			memmove(buf+pos, jitpad, sizeof(jitpad));
			pos += nelem(jitpad);
			memmove(buf+pos, e.w, e.n*sizeof(JitUnit));
			pos += e.n;
			n++;
			kind = e.kind;
			if(kind == JitBranch)
				target = m->prog[i].d.ins;
			i++;
			if(kind != JitLinear
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
			   && kind != JitGuard
#endif
			   )
				break;
		}
		if(n == 0){
			i++;
			continue;
		}
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
		/* Non-branch success has a normalized return value, even
		 * when the final scalar instruction leaves 2 in RAX. */
		if(kind != JitBranch && kind != JitTail){
			buf[pos++] = 0x31; buf[pos++] = 0xc0; /* xor eax,eax */
		}
#endif
		buf[pos++] = JitRet;
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
		/* External entries into a reused instruction reconstruct its
		 * one live value; ordinary fallthrough skips the trampoline. */
		for(k = first; k < i; k++){
			if(!reload[k-first].kind)
				continue;
			b = &j->entry[k];
			jitcachestub(&e, &reload[k-first], (intptr)b->off-(intptr)pos);
			if(e.n > 24 || pos+e.n > words){
				free(buf);
				free(j);
				return 0;
			}
			b->off = pos;
			memmove(buf+pos, e.w, e.n);
			pos += e.n;
		}
		/* Compact direct operations also have an independent singleton
		 * for the last few instructions of a scheduler quantum. Avoid a
		 * costly duplicate of complex/guarded instructions. */
		memset(&empty, 0, sizeof empty);
		for(k = first; jitoptimize && k < i-1; k++){
			if(!jitfast(m->prog+k, &fast, &empty, &single, &restore) ||
			   fast.kind != JitLinear || fast.n > 60)
				continue;
			if(pos+nelem(jitpad)+fast.n+3 > words){
				free(buf);
				free(j);
				return 0;
			}
			b = &j->entry[k];
			b->shortoff = pos+1;
			b->shortfp = fast.fp;
			b->shortmp = fast.mp;
			b->shortfeatures = fast.features;
			memmove(buf+pos, jitpad, sizeof(jitpad));
			pos += nelem(jitpad);
			memmove(buf+pos, fast.w, fast.n);
			pos += fast.n;
			buf[pos++] = 0x31; buf[pos++] = 0xc0; buf[pos++] = JitRet;
		}
#endif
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
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
		/* Fused-only terminals are reachable by fallthrough, not by
		 * a separate native dispatch (including after a short quantum
		 * or completed-prefix fallback). Keep their ownfeatures for
		 * accounting, but leave the independent entry disabled. */
		if(kind == JitTail && jitfusedonly(j->entry[i-1].ownfeatures))
			j->entry[i-1].n = 0;
#endif
	}
	if(pos == 0){
		free(buf);
		free(j);
		return 1;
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

/* Ordinary and direct exits report after returning. A helper RET must
 * report before cleanup, while the departing module and code still live. */
static void
jitreport(Module *m, JitModule *j, JitEntry *b, int index, int done
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
	, int shortentry, int failed, uchar *oldex, int direct
#endif
)
{
	int features;

	if(cflag > 1 && !j->reported){
		j->reported = 1;
		print(HOSTJIT_ARCH " JIT: %s native block executed\n", m->name);
	}
	if(cflag > 1){
		features = b->features;
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
		if(shortentry){
			features = b->shortfeatures;
			if(!j->shortreported){
				j->shortreported = 1;
				print(HOSTJIT_ARCH " JIT: %s native short quantum executed\n", m->name);
			}
		}else if(done < b->n){
			int k;
			features = 0;
			for(k = 0; k < done; k++)
				features |= j->entry[index+k].ownfeatures;
		}
		if(!j->retfused && done > 1 && (features & JitReturn)){
			j->retfused = 1;
			print(HOSTJIT_ARCH " JIT: %s native ret block fused\n", m->name);
		}
		if(!j->callfused && done > 1 && (features & JitCall)){
			j->callfused = 1;
			print(HOSTJIT_ARCH " JIT: %s native call block fused\n", m->name);
		}
		if(!j->mcallfused && done > 1 && (features & JitMcall)){
			j->mcallfused = 1;
			print(HOSTJIT_ARCH " JIT: %s native mcall block fused\n", m->name);
		}
		if(!j->framefused && done > 1 && (features & JitFrame)){
			j->framefused = 1;
			print(HOSTJIT_ARCH " JIT: %s native frame block fused\n", m->name);
		}
		if(!j->frameextend && (features & JitFrame) && oldex != R.EX){
			j->frameextend = 1;
			print(HOSTJIT_ARCH " JIT: %s native frame stack extension\n", m->name);
		}
		if(!j->mframefused && done > 1 && (features & JitMframe)){
			j->mframefused = 1;
			print(HOSTJIT_ARCH " JIT: %s native mframe block fused\n", m->name);
		}
		if(!j->mframeextend && (features & JitMframe) && oldex != R.EX){
			j->mframeextend = 1;
			print(HOSTJIT_ARCH " JIT: %s native mframe stack extension\n", m->name);
		}
		if(!j->movpfused && done > 1 && (features & JitMovp)){
			j->movpfused = 1;
			print(HOSTJIT_ARCH " JIT: %s native movp block fused\n", m->name);
		}
		if(!j->fused && done > 1 &&
		   (features & (JitArrays|JitIndirect)) == (JitArrays|JitIndirect)){
			j->fused = 1;
			print(HOSTJIT_ARCH " JIT: %s native array block fused\n", m->name);
		}
		if(!j->partial && failed && done < b->n){
			j->partial = 1;
			print(HOSTJIT_ARCH " JIT: %s native partial block fallback\n", m->name);
		}
#endif
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
		if(features & JitCall){
			if(direct && !j->directcallreported){
				j->directcallreported = 1;
				print(HOSTJIT_ARCH " JIT: %s native direct call executed\n", m->name);
			}else if(!direct && !j->callhelperreported){
				j->callhelperreported = 1;
				print(HOSTJIT_ARCH " JIT: %s native call helper executed\n", m->name);
			}
		}
		if(features & JitReturn){
			if(direct && !j->directretreported){
				j->directretreported = 1;
				print(HOSTJIT_ARCH " JIT: %s native direct ret executed\n", m->name);
			}else if(!direct && !j->rethelperreported){
				j->rethelperreported = 1;
				print(HOSTJIT_ARCH " JIT: %s native ret helper executed\n", m->name);
			}
		}
#endif
		features &= ~j->features;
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
		if(features & JitMcall)
			print(HOSTJIT_ARCH " JIT: %s native mcall helper executed\n", m->name);
		if(features & JitFrame)
			print(HOSTJIT_ARCH " JIT: %s native frame helper executed\n", m->name);
		if(features & JitMframe)
			print(HOSTJIT_ARCH " JIT: %s native mframe helper executed\n", m->name);
		if(features & JitMovp)
			print(HOSTJIT_ARCH " JIT: %s native movp helper executed\n", m->name);
		if(features & JitLea)
			print(HOSTJIT_ARCH " JIT: %s native address calculation executed\n", m->name);
		if(features & JitIndirectBranch)
			print(HOSTJIT_ARCH " JIT: %s native indirect branch executed\n", m->name);
		if(features & JitReuse)
			print(HOSTJIT_ARCH " JIT: %s native register reuse executed\n", m->name);
		if(features & JitMemOperands)
			print(HOSTJIT_ARCH " JIT: %s native memory operands executed\n", m->name);
		if(features & JitStoreElide)
			print(HOSTJIT_ARCH " JIT: %s native redundant store removed\n", m->name);
#endif
	}
}

#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
void
hostjitretreport(void)
{
	Module *m;
	JitModule *j;
	Frame *f;
	int index, done;

	m = R.M->m;
	j = m->jit;
	done = R.jitprefix+1;
	index = R.PC-m->prog-done;
	jitreport(m, j, &j->entry[index], index, done, 0, 0, R.EX, 0);
	f = (Frame*)R.FP;
	if(!j->retextend && f->t == nil){
		j->retextend = 1;
		print(HOSTJIT_ARCH " JIT: %s native ret stack extension\n", m->name);
	}
	if(!j->retmodule && f->mr != nil){
		j->retmodule = 1;
		print(HOSTJIT_ARCH " JIT: %s native ret module transfer\n", m->name);
	}
	if(!j->retlast && f->mr != nil && D2H(R.M)->ref == 1 && m->ref == 1){
		j->retlast = 1;
		print(HOSTJIT_ARCH " JIT: %s native ret last module reference\n", m->name);
	}
}
#endif

int
hostjitrun(Module *m, int index, int budget, HostJitExit *exit)
{
	JitModule *j;
	JitEntry *b;
	Frame *f;
	Type *t;
	JitFn fn;
	uintptr result;
	int done;
	uint off, fp, mp;
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
	int shortentry = 0, failed = 0, retiring, k;
	uchar *oldex;
#endif

	exit->transferred = exit->snapshot = exit->guardfailed = 0;
	j = m->jit;
	if(j == nil || index < 0 || index >= m->nprog)
		return 0;
	b = &j->entry[index];
	if(b->n == 0 || budget <= 0)
		return 0;
	done = b->n;
	off = b->off; fp = b->fp; mp = b->mp;
	if(done > budget){
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
		if(!b->shortoff)
			return 0;
		shortentry = 1;
		done = 1;
		off = b->shortoff-1; fp = b->shortfp; mp = b->shortmp;
#else
		return 0;
#endif
	}
	if(fp != 0){
		f = (Frame*)R.FP;
		if(f == nil)
			return 0;
		t = f->t;
		if(t == nil)
			t = SEXTYPE(f)->reg.TR;
		if(t == nil || t->size < fp)
			return 0;
	}
	if(mp != 0){
		if(R.MP == nil || R.MP == H)
			return 0;
		t = D2H(R.MP)->t;
		if(t == nil || t->size < mp)
			return 0;
	}
	fn = (JitFn)(arena+j->slot*slotsize+off);
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
	/* R9 remains live, and each guarded or FP operation publishes its
	 * precise post-instruction PC. 2 is reserved for a failed guard. */
	oldex = R.EX;
	/* The exact count is a dispatch property, not a terminal
	 * property: independently entered suffixes have shorter prefixes.
	 * Only successful transferring terminals read it, before any VM call. */
	retiring = !shortentry && (b->features & JitReturn);
	if(!shortentry && (b->features & (JitMcall|JitReturn|JitCall)))
		R.jitprefix = done-1;
	/* A RET can free all source text and JIT metadata. Snapshot opcodes
	 * before entry, independently of whether profiling is enabled. */
	if(retiring)
		for(k = 0; k < done; k++)
			exit->ops[k] = m->prog[index+k].op;
	result = fn(R.FP, R.MP, b->kind == JitSingle && (b->features & JitMovp) ? hostjitmovp : nil, &R);
	if(result == JitTransferred && retiring){
		/* Do NOT touch m, j, b or source text after the tail helper.
		 * They may already be gone, including the native allocation. */
		exit->transferred = exit->snapshot = 1;
		exit->pc = R.PC;
		return done;
	}
	if(result == JitGuardFailed){
		failed = exit->guardfailed = 1;
		done = R.PC-(m->prog+index)-1;
		R.PC = m->prog+index;
		if(done <= 0)
			return 0; /* retry first instruction in Dis */
		exit->pc = m->prog+index+done;
	}else if(result == JitDirectTransferred){
		/* No helper ran: source metadata is still live. RET's snapshot
		 * remains available to the same profiling protocol. */
		exit->transferred = 1;
		exit->snapshot = retiring;
		exit->pc = R.PC;
	}else if(result == JitTransferred && (b->features & (JitMcall|JitCall))){
		/* The terminal charged its completed prefix before the
		 * helper. Do not restore caller PC or charge it again. */
		exit->transferred = 1;
		exit->pc = R.PC;
	}else{
		R.PC = m->prog+index;
		exit->pc = b->kind == JitBranch && result ? b->target : m->prog+index+done;
	}
#else
	if((b->features & JitReals) || b->kind == JitGuard)
		R.PC = m->prog+index+1;
	result = fn(R.FP, R.MP);
	if((b->features & JitReals) || b->kind == JitGuard)
		R.PC = m->prog+index;
	if(b->kind == JitGuard && result == 0)
		return 0;
	exit->pc = b->kind == JitBranch && result ? b->target : m->prog+index+done;
#endif
	if(cflag > 1){
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
		jitreport(m, j, b, index, done, shortentry, failed, oldex, result == JitDirectTransferred);
#else
		jitreport(m, j, b, index, done);
#endif
	}
	return done;
}

#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
const HostJitChainStats *
hostjitchainstats(void)
{
	return &chainstats;
}

/* Chain ordinary native blocks and transferring terminals in C, under the
 * VM lock, without re-entering the general interpreter dispatch. Each native
 * entry retains its own frame/module bounds, quantum, PC and guard checks.
 * No generated code calls another native block. A helper may block, raise
 * or reclaim its module: after it returns, use only the saved opcode (or
 * RET snapshot) and the *live* R to select the next entry.
 *
 * Return the number of completed native blocks. As for xec's single-block
 * path, leave exactly the final one-instruction loop decrement to xec.
 * On zero return PC/IC are unchanged; on partial guard exit the completed
 * prefix is committed and the failing instruction remains in Dis.
 */
int
hostjitchain(Module *m, int index, HostJitChainExit *last, HostJitProfile profile)
{
	HostJitExit exit;
	uintptr pc, base, off;
	int blocks, done, op, prevop = INOP;

	last->dis = 0;
	for(blocks = 0; blocks < HostJitChainMax && R.IC > 0; ){
		/* Do not consult m after a successful retiring RET. Capture
		 * integer addresses before entry for diagnostics/profile only. */
		pc = (uintptr)R.PC;
		base = (uintptr)m->prog;
		done = hostjitrun(m, index, R.IC, &exit);
		if(done <= 0){
			/* The next PC was validated before the attempt; the
			 * normal interpreter path need not repeat this lookup. */
			last->dis = 1;
			break;
		}
		if(exit.snapshot)
			op = exit.ops[done-1];
		else
			op = ((Inst*)pc)[done-1].op;
		last->pc = pc+(done-1)*sizeof(Inst);
		last->base = base;
		last->op = op;
		/* A link is counted only if its successor actually ran. */
		if(blocks && cflag == 3){
			if(blocks == 1)
				chainstats.runs++;
			chainstats.links++;
			switch(prevop){
			case IFRAME: chainstats.frame++; break;
			case IMFRAME: chainstats.mframe++; break;
			case ICALL: chainstats.call++; break;
			case IMCALL: chainstats.mcall++; break;
			case IRET: chainstats.ret++; break;
			}
		}
		if(profile != nil)
			profile((Inst*)pc, exit.snapshot ? exit.ops : nil, done, 1, 0);
		prevop = op;
		blocks++;
		if(!exit.transferred){
			R.PC = exit.pc;
			R.IC -= done-1;
		}
		/* Transferring helpers already charged the prefix, possibly
		 * changing the remaining quantum. Never re-use old jitprefix. */
		--R.IC;
		if(R.IC <= 0 || blocks == HostJitChainMax)
			break;
		if(exit.guardfailed){
			last->dis = 1; /* exact failed instruction after prefix */
			break;
		}
		/* Reacquire from the callee/caller, not the previous module.
		 * Leave bad PCs, compiled domains and unsupported entries to xec. */
		if(R.M->compiled || (m = R.M->m) == nil || R.M->prog != m->prog)
			break;
		pc = (uintptr)R.PC;
		base = (uintptr)m->prog;
		off = pc-base;
		if(pc < base || off % sizeof(Inst) ||
		   off / sizeof(Inst) >= (uintptr)m->nprog)
			break;
		if(m->jit == nil){
			last->dis = 1;
			break;
		}
		index = (int)(off / sizeof(Inst));
	}
	if(blocks)
		R.IC++; /* xec still owns the final loop decrement */
	return blocks;
}
#endif
#endif
