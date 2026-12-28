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
	uint linkoff; /* rel32 fixup offset plus one */
	int linkclean; /* eligible linked suffix */
	uint linkentry; /* linked-only entry offset (RET cleanup precheck) */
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
	int frameinlinereported, framehelperreported, mframeinlinereported, mframehelperreported;
	int directcallreported, directretreported, callhelperreported, rethelperreported;
	int linkreported, retlinkreported, transferlinkreported;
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
/* Native Windows tuning selected the LinkFast profile. Read once per VM;
 * AMD64_HYBRID_TEST deliberately exercises the identical configuration. */
static int jitoptimize, jitdirect, jitlink, jitretlink, jitmulti, jittransferlink;
static int jitlinkfast;
static uvlong jitlinks, jitretlinks, jitmultiruns, jittransferlinks;
static int jitmultimax;
int hostjitchainmode;
static HostJitChainStats chainstats;
static int jitmanaged, jitmframes, jitmcalls, jitrets, jitframes, jitcalls;
static int jitframeinline, jitmframeinline;

static int
jithelpermode(char *name, int def)
{
	char *opt = getenv(name);
	return opt == nil ? def : strcmp(opt, "1") == 0 ? 1 :
		strcmp(opt, "2") == 0 ? 2 : strcmp(opt, "3") == 0 ? 3 : 0;
}

/* Only absence selects the default. Explicit zero and invalid values
 * still disable the corresponding option, as in the experimental backend. */
static void
jitreadconfig(void)
{
	jitoptimize = jithelpermode("INFERNO_WIN_JIT_CACHE", 1) == 1;
	jitdirect = jithelpermode("INFERNO_WIN_JIT_DIRECT", 1) == 1;
	jitlink = jithelpermode("INFERNO_WIN_JIT_LINK", 1) == 1;
	jitretlink = jithelpermode("INFERNO_WIN_JIT_RETLINK", 1) == 1;
	jitmulti = jitlink && jithelpermode("INFERNO_WIN_JIT_MULTILINK", 1) == 1;
	jittransferlink = jitmulti && jitdirect &&
		jithelpermode("INFERNO_WIN_JIT_TRANSFERLINK", 1) == 1;
	jitlinkfast = jithelpermode("INFERNO_WIN_JIT_LINKFAST", 1) == 1;
	hostjitchainmode = jithelpermode("INFERNO_WIN_JIT_CHAIN", 0) == 1;
	jitmanaged = jithelpermode("INFERNO_WIN_JIT_MOVP", 3);
	jitframes = jithelpermode("INFERNO_WIN_JIT_FRAME", 3);
	jitframeinline = jithelpermode("INFERNO_WIN_JIT_FRAMEINLINE", 1) == 1;
	jitmframes = jithelpermode("INFERNO_WIN_JIT_MFRAME", 3);
	jitmframeinline = jithelpermode("INFERNO_WIN_JIT_MFRAMEINLINE", 1) == 1;
	jitcalls = jithelpermode("INFERNO_WIN_JIT_CALL", 3);
	jitmcalls = jithelpermode("INFERNO_WIN_JIT_MCALL", 3);
	jitrets = jithelpermode("INFERNO_WIN_JIT_RET", 3);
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
	jitreadconfig();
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
	if(jitframeinline && jitframes &&
	   jitinlineframe(&m->prog[index], e, m, hostjitframe, jitframes >= 2))
		return e->n;
	if(jitmframeinline && jitmframes &&
	   jitbindinlinemframe(&m->prog[index], e, hostjitmframe, jitmframes >= 2))
		return e->n;
	if(jitlink && jitdirect && jitretlink && m->prog[index].op == IRET){
		if(!jitemitretlink(&m->prog[index], e, jittransferlink))
			return 0;
	}else if(!(jitdirect ? jitemitdirect(&m->prog[index], e) : jitemit(&m->prog[index], e)))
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
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
/* Build immutable rel32 links before publishing RX. A successor must be
 * a complete nontrapping leaf suffix, or an explicitly enabled direct
 * local transfer with a clean scalar prefix and no helper path.
 * The original source result in RAX survives all failed edge checks.
 * On success the target reconstructs any cached value at its normal entry. */
static void
jitlinkpatch(uchar *buf, usize off, usize dest)
{
	uint delta = (uint)(dest-off-4);
	int k;
	for(k = 0; k < 4; k++)
		buf[off+k] = delta >> (8*k);
}

/* A native jump commits one trace entry only after all guards pass.
 * The count limit bounds both this array and the outer C dispatch.
 * R8 and R11 are volatile; RAX retains the preceding branch result. */
static int
jitmultiguard(JitEmit *e)
{
	jb(e, 0x41); jb(e, 0x83); jb(e, 0xb9);
	jimm(e, offsetof(REG, jitlinklimit), 4); jb(e, 0);
	return jitnearbranch(e, 14); /* jle */
}

static void
jitmulticommit(JitEmit *e)
{
	jrawmem(e, J9, offsetof(REG, jitlinkcount), 4, J8, 0);
	/* mov [r9+r8*4+trace],r11d */
	jb(e, 0x47); jb(e, 0x89); jb(e, 0x9c); jb(e, 0x81);
	jimm(e, offsetof(REG, jitlinktrace), 4);
	jb(e, 0x41); jb(e, 0xff); jb(e, 0x81);
	jimm(e, offsetof(REG, jitlinkcount), 4);
	jb(e, 0x41); jb(e, 0xff); jb(e, 0x89);
	jimm(e, offsetof(REG, jitlinklimit), 4);
}

/* A linked RET may not enter the shared cleanup helper. Check the
 * frame header before executing even the scalar prefix. Eligible scalar
 * prefixes cannot modify frame headers; the RET itself rechecks them.
 * Deferral consumes no instruction in the attempted entry and leaves
 * the ordinary dispatcher free to run its full native/helper path. */
static int
jitlinkentries(Module *m, JitModule *j, uchar *buf, usize words, usize *pos)
{
	JitEmit e;
	JitEntry *b;
	int i, k, fail[4];
	for(i = 0; i < m->nprog; i++){
		b = &j->entry[i];
		b->linkentry = b->off;
		if(!jittransferlink || !b->n || !b->linkclean || !(b->features & JitReturn))
			continue;
		memset(&e, 0, sizeof e);
		jrawmem(&e, Jcx, offsetof(Frame, fp), 8, J10, 0);
		jreg(&e, 0x85, J10, J10);
		fail[0] = jitnearbranch(&e, 4);
		jrawmem(&e, Jcx, offsetof(Frame, t), 8, J10, 0);
		jreg(&e, 0x85, J10, J10);
		fail[1] = jitnearbranch(&e, 4);
		jrawmem(&e, Jcx, offsetof(Frame, mr), 8, J11, 0);
		jreg(&e, 0x85, J11, J11);
		fail[2] = jitnearbranch(&e, 5);
		jrawmem(&e, J10, offsetof(Type, np), 4, J11, 0);
		jreg(&e, 0x85, J11, J11);
		fail[3] = jitnearbranch(&e, 5);
		jb(&e, 0xe9); jimm(&e, (intptr)b->off-(intptr)(*pos+e.n+4), 4);
		for(k = 0; k < nelem(fail); k++)
			jitlinkpatch(e.w, fail[k], e.n);
		jb(&e, 0xb8); jimm(&e, JitLinkDeferred, 4); jb(&e, 0xc3);
		if(*pos+e.n > words)
			return 0;
		b->linkentry = *pos;
		memmove(buf+*pos, e.w, e.n);
		*pos += e.n;
	}
	return 1;
}

static void
jitlinkedge(JitEmit *e, JitModule *j, int index, int nprog, usize pos)
{
	JitEntry *b;
	int fail[6], n = 0, k;
	if(index < 0 || index >= nprog ||
	   (b = &j->entry[index])->n == 0 || !b->linkclean){
		jb(e, 0xc3);
		return;
	}
	if(jitmulti)
		fail[n++] = jitmultiguard(e);
	/* cmp dword ptr [r9+remaining], target instructions; jl return */
	jb(e, 0x41); jb(e, 0x81); jb(e, 0xb9);
	jimm(e, offsetof(REG, jitlinkremaining), 4); jimm(e, b->n, 4);
	fail[n++] = jitnearbranch(e, 12);
	if(b->fp){
		/* The frame may have changed at direct CALL. An extended
		 * frame is left to the regular dispatcher (which knows TR). */
		jrawmem(e, J9, offsetof(REG, FP), 8, J10, 0);
		jreg(e, 0x85, J10, J10);
		fail[n++] = jitnearbranch(e, 4);
		jrawmem(e, J10, offsetof(Frame, t), 8, J11, 0);
		jreg(e, 0x85, J11, J11);
		fail[n++] = jitnearbranch(e, 4);
		jrawmem(e, J11, offsetof(Type, size), 8, J11, 0);
		jb(e, 0x49); jb(e, 0x81); jb(e, 0xfb); jimm(e, b->fp, 4);
		/* all failed checks converge on the original leaf return */
		fail[n++] = jitnearbranch(e, 12);
	}
	if(b->mp){
		/* Module data remains unchanged. If not validated by the
		 * source dispatch, defer to C for the full check. */
		jrawmem(e, J9, offsetof(REG, jitlinkmp), 8, J11, 0);
		jb(e, 0x49); jb(e, 0x81); jb(e, 0xfb); jimm(e, b->mp, 4);
		fail[n++] = jitnearbranch(e, 12);
	}
	jb(e, 0x41); jb(e, 0xbb); jimm(e, index+1, 4);
	if(jitmulti){
		jitmulticommit(e);
		jb(e, 0x41); jb(e, 0x81); jb(e, 0xa9);
		jimm(e, offsetof(REG, jitlinkremaining), 4); jimm(e, b->n, 4);
	}else{
		jrawmem(e, J9, offsetof(REG, jitlinkindex), 4, J11, 1);
		jb(e, 0x45); jb(e, 0x31); jb(e, 0xdb);
		jrawmem(e, J9, offsetof(REG, jitlinkremaining), 4, J11, 1);
	}
	if(jittransferlink && (b->features & (JitCall|JitReturn))){
		/* Every successor can have a different suffix length. */
		jb(e, 0x41); jb(e, 0xc7); jb(e, 0x81);
		jimm(e, offsetof(REG, jitprefix), 4); jimm(e, b->n-1, 4);
	}
	jrawmem(e, J9, offsetof(REG, FP), 8, Jcx, 0);
	jb(e, 0xe9); jimm(e, (intptr)b->linkentry-(intptr)(pos+e->n+4), 4);
	for(k = 0; k < n; k++)
		jitlinkpatch(e->w, fail[k], e->n);
	jb(e, 0xc3);
}

/* At most two edges per terminal, each with a separate guard path.
 * Never patch published native pages, including on module unload. */
static int
jitlinkable(JitModule *j, int index, int nprog)
{
	return index >= 0 && index < nprog && j->entry[index].n != 0 && j->entry[index].linkclean;
}

static int
jitlinkfinish(Module *m, JitModule *j, uchar *buf, usize words, usize *pos)
{
	JitEmit e;
	JitEntry *b;
	int i, fall, target, next;
	for(i = 0; i < m->nprog; i++){
		b = &j->entry[i];
		if(!b->linkoff || (b->ownfeatures & JitReturn))
			continue;
		target = b->kind == JitBranch ? b->target-m->prog :
			(b->ownfeatures & JitCall) ? m->prog[i].d.ins-m->prog : i+1;
		next = i+1;
		if(!jitlinkable(j, target, m->nprog) &&
		   (b->kind != JitBranch || !jitlinkable(j, next, m->nprog))){
			/* The reserved rel32 jump becomes the original plain RET. */
			buf[b->linkoff-2] = JitRet;
			memset(buf+b->linkoff-1, 0x90, 4);
			continue;
		}
		memset(&e, 0, sizeof e);
		if(b->kind == JitBranch){
			jreg(&e, 0x85, Jax, Jax);
			fall = jitnearbranch(&e, 4);
			jitlinkedge(&e, j, b->target-m->prog, m->nprog, *pos);
			jitlinkpatch(e.w, fall, e.n);
			jitlinkedge(&e, j, i+1, m->nprog, *pos);
		}else if(b->ownfeatures & JitCall)
			jitlinkedge(&e, j, m->prog[i].d.ins-m->prog, m->nprog, *pos);
		else
			jitlinkedge(&e, j, i+1, m->nprog, *pos);
		if(*pos+e.n > words)
			return 0;
		jitlinkpatch(buf, b->linkoff-1, *pos);
		memmove(buf+*pos, e.w, e.n);
		*pos += e.n;
	}
	return 1;
}

/* One immutable, compact RX lookup record per Dis PC. Only eligible
 * successor suffixes have nonzero n. The table contains
 * code-relative offsets, never host pointers or another module's entry. */
typedef struct JitRetLink JitRetLink;
struct JitRetLink {
	uint off, n, fp, mp;
};
enum { JitRetLinkSize = 16 };

/* A direct RET already installed the live caller FP/SP/PC and debited
 * its prefix. Validate the runtime LR before reading a lookup record.
 * Use unsigned full-width subtraction and exact division (Inst need not
 * have power-of-two size). RAX/RDX are scratch here; restore both ABI
 * frame/data arguments before jumping. A failure returns the ordinary
 * direct-transfer result with the already committed VM state intact.
 * Nothing in this stub can enter C or reclaim the source module. */
static int
jitretlinkfinish(Module *m, JitModule *j, uchar *buf, usize words, usize *pos)
{
	JitEmit e;
	JitEntry *b;
	JitRetLink entry;
	int i, k, fail[11], n = 0, table, skipfp, base, any = 0;
	usize stub, end;

	for(i = 0; i < m->nprog; i++)
		if(j->entry[i].linkoff && (j->entry[i].ownfeatures & JitReturn)){
			any = 1;
			break;
		}
	if(!any)
		return 1;
	memset(&e, 0, sizeof e);
	if(jitmulti)
		fail[n++] = jitmultiguard(&e);
	/* Reject exhausted quantum before doing the dynamic lookup. */
	jb(&e, 0x41); jb(&e, 0x83); jb(&e, 0xb9);
	jimm(&e, offsetof(REG, jitlinkremaining), 4); jb(&e, 0);
	fail[n++] = jitnearbranch(&e, 14); /* jle */
	jrawmem(&e, J9, offsetof(REG, PC), 8, Jax, 0);
	jb(&e, 0x49); jb(&e, 0xba); jimm(&e, (uintptr)m->prog, 8);
	jreg(&e, 0x29, Jax, J10); /* sub rax,r10 */
	jb(&e, 0x49); jb(&e, 0xba); jimm(&e, (uintptr)m->nprog*sizeof(Inst), 8);
	jreg(&e, 0x39, Jax, J10);
	fail[n++] = jitnearbranch(&e, 3); /* jae, including underflow */
	jb(&e, 0x31); jb(&e, 0xd2); /* xor edx,edx */
	jb(&e, 0x41); jb(&e, 0xba); jimm(&e, sizeof(Inst), 4);
	jb(&e, 0x49); jb(&e, 0xf7); jb(&e, 0xf2); /* div r10 */
	jreg(&e, 0x85, Jdx, Jdx);
	fail[n++] = jitnearbranch(&e, 5); /* misaligned Dis PC */
	jreg(&e, 0x89, J8, Jax);
	jb(&e, 0x49); jb(&e, 0xc1); jb(&e, 0xe0); jb(&e, 4); /* index * 16 */
	jb(&e, 0x4c); jb(&e, 0x8d); jb(&e, 0x15); /* lea r10,[rip+table] */
	table = e.n; jimm(&e, 0, 4);
	jreg(&e, 0x01, J10, J8);
	jrawmem(&e, J10, offsetof(JitRetLink, n), 4, J11, 0);
	jreg(&e, 0x85, J11, J11);
	fail[n++] = jitnearbranch(&e, 4); /* no eligible code */
	jb(&e, 0x45); jb(&e, 0x39); jb(&e, 0x99);
	jimm(&e, offsetof(REG, jitlinkremaining), 4);
	fail[n++] = jitnearbranch(&e, 12); /* insufficient quantum */
	jrawmem(&e, J10, offsetof(JitRetLink, fp), 4, J11, 0);
	jreg(&e, 0x85, J11, J11);
	skipfp = jitnearbranch(&e, 4);
	jrawmem(&e, J9, offsetof(REG, FP), 8, Jcx, 0);
	jreg(&e, 0x85, Jcx, Jcx);
	fail[n++] = jitnearbranch(&e, 4);
	jb(&e, 0x48); jb(&e, 0x83); jb(&e, 0xf9); jb(&e, 0xff);
	fail[n++] = jitnearbranch(&e, 4);
	jrawmem(&e, Jcx, offsetof(Frame, t), 8, Jcx, 0);
	jreg(&e, 0x85, Jcx, Jcx);
	fail[n++] = jitnearbranch(&e, 4); /* extended caller */
	jb(&e, 0x4c); jb(&e, 0x39); jb(&e, 0x99);
	jimm(&e, offsetof(Type, size), 4);
	fail[n++] = jitnearbranch(&e, 12);
	jitlinkpatch(e.w, skipfp, e.n);
	jrawmem(&e, J10, offsetof(JitRetLink, mp), 4, J11, 0);
	jb(&e, 0x4d); jb(&e, 0x39); jb(&e, 0x99);
	jimm(&e, offsetof(REG, jitlinkmp), 4);
	fail[n++] = jitnearbranch(&e, 12);
	/* Commit only after every check. */
	jb(&e, 0xff); jb(&e, 0xc0); /* inc eax */
	if(jitmulti){
		jreg(&e, 0x89, J11, Jax);
		jitmulticommit(&e);
		jrawmem(&e, J10, offsetof(JitRetLink, n), 4, J11, 0);
		jb(&e, 0x45); jb(&e, 0x29); jb(&e, 0x99);
		jimm(&e, offsetof(REG, jitlinkremaining), 4);
		if(jittransferlink){
			/* The table need not distinguish transfer and scalar
			 * entries: only transferring terminals read this. */
			jb(&e, 0x41); jb(&e, 0xff); jb(&e, 0xcb); /* dec r11d */
			jrawmem(&e, J9, offsetof(REG, jitprefix), 4, J11, 1);
		}
	}else{
		jrawmem(&e, J9, offsetof(REG, jitlinkindex), 4, Jax, 1);
		jb(&e, 0x31); jb(&e, 0xc0);
		jrawmem(&e, J9, offsetof(REG, jitlinkremaining), 4, Jax, 1);
	}
	jrawmem(&e, J10, offsetof(JitRetLink, off), 4, J11, 0);
	jb(&e, 0x4c); jb(&e, 0x8d); jb(&e, 0x15);
	base = e.n; jimm(&e, 0, 4); /* lea r10,[rip+codebase] */
	jreg(&e, 0x01, J11, J10);
	jrawmem(&e, J9, offsetof(REG, FP), 8, Jcx, 0);
	jrawmem(&e, J9, offsetof(REG, MP), 8, Jdx, 0);
	jb(&e, 0x41); jb(&e, 0xff); jb(&e, 0xe3); /* jmp r11 */
	for(k = 0; k < n; k++)
		jitlinkpatch(e.w, fail[k], e.n);
	jb(&e, 0xb8); jimm(&e, JitDirectTransferred, 4); jb(&e, 0xc3);
	stub = *pos;
	end = stub+e.n;
	if(sizeof entry != JitRetLinkSize || end > words ||
	   (usize)m->nprog > (words-end)/sizeof entry)
		return 0;
	jitlinkpatch(e.w, table, e.n);
	jitlinkpatch(e.w, base, (usize)0-stub);
	memmove(buf+stub, e.w, e.n);
	for(i = 0; i < m->nprog; i++){
		b = &j->entry[i];
		memset(&entry, 0, sizeof entry);
		if(jitlinkable(j, i, m->nprog)){
			entry.off = b->linkentry; entry.n = b->n;
			entry.fp = b->fp; entry.mp = b->mp;
		}
		memmove(buf+end, &entry, sizeof entry);
		end += sizeof entry;
		if(b->linkoff && (b->ownfeatures & JitReturn)){
			buf[b->linkoff-2] = 0xe9;
			jitlinkpatch(buf, b->linkoff-1, stub);
		}
	}
	*pos = end;
	return 1;
}
#endif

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
	int prevstore, clean, retlinks = 0;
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
		if(jitencode(m, i, &e)){
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
			retlinks |= e.retlink != 0;
#endif
			words += e.n+nelem(jitpad)+1
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
				+(jitoptimize ? 128 : 2) /* epilogue and optional stubs */
				+(jitlink ? (jitmulti ? 448 : 320) : 0) /* two guarded rel32 edges */
				+(jittransferlink ? 128 : 0) /* RET entry precheck */
#endif
				;
		}
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
	if(retlinks){
		if((usize)m->nprog > JitArenaSize/JitRetLinkSize)
			return 0;
		words += (usize)m->nprog*JitRetLinkSize+JitMaxBytes;
	}
#endif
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
			b->linkclean = (e.kind == JitLinear || e.kind == JitBranch) &&
				!(e.features & ~(JitBranches|JitReuse|JitMemOperands|JitStoreElide|JitLea));
			if(jittransferlink && ((e.features == JitCall &&
			   (USRC(m->prog[i].add) == AFP || USRC(m->prog[i].add) == AMP)) ||
			   (e.features == JitReturn && e.retlink)))
				b->linkclean = 1;
#endif
			memmove(buf+pos, jitpad, sizeof(jitpad));
			pos += nelem(jitpad);
			memmove(buf+pos, e.w, e.n*sizeof(JitUnit));
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
			if(e.retlink)
				b->linkoff = pos+e.retlink+1;
#endif
			pos += e.n;
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
			if(jitlink && jitdirect && (e.features & JitCall)){
				/* Direct CALL's success ends in RET, with RAX=4.
				 * Guards still return independently. */
				buf[--pos] = 0xe9;
				pos++;
				b->linkoff = pos+1;
				memset(buf+pos, 0, 4); pos += 4;
			}
#endif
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
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
		if(jitlink && (kind == JitBranch || kind == JitLinear || kind == JitGuard)){
			buf[pos++] = 0xe9;
			j->entry[i-1].linkoff = pos+1;
			memset(buf+pos, 0, 4); pos += 4;
		}else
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
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
		clean = 1;
#endif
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
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
			clean &= b->linkclean;
			b->linkclean = clean;
#endif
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
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
	if(jitlink && (!jitlinkentries(m, j, buf, words, &pos) ||
	   !jitlinkfinish(m, j, buf, words, &pos) ||
	   (retlinks && !jitretlinkfinish(m, j, buf, words, &pos)))){
		free(buf); free(j);
		return 0;
	}
#endif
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

static int
jitrun(Module *m, int index, int budget, HostJitExit *exit, int maxlinks)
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
	int shortentry = 0, failed = 0, retiring, k, linked, nlinks;
	WORD mpbound = 0;
	uchar *oldex;
#endif

	exit->transferred = exit->snapshot = exit->guardfailed = 0;
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
	exit->linked = exit->nlinks = 0;
#else
	USED(maxlinks);
#endif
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
#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
		mpbound = t->size;
#endif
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
	if(jitlink){
		R.jitlinkindex = 0;
		R.jitlinkremaining = maxlinks > 0 && !shortentry ? budget-done : 0;
		if(jitmulti){
			R.jitlinkcount = 0;
			R.jitlinklimit = maxlinks < HostJitChainMax ? maxlinks : HostJitChainMax-1;
		}
		R.jitlinkmp = mpbound;
	}
	result = fn(R.FP, R.MP, b->kind == JitSingle && (b->features & JitMovp) ? hostjitmovp : nil, &R);
	if(result == JitTransferred && retiring){
		/* Do NOT touch m, j, b or source text after the tail helper.
		 * They may already be gone, including the native allocation. */
		exit->transferred = exit->snapshot = 1;
		exit->pc = R.PC;
		return done;
	}
	/* Linked entries never run helpers. The trace can include one final
	 * attempted entry, which may defer entirely or complete a prefix.
	 * An initial helper return is deliberately excluded. */
	if(jitlink && !shortentry &&
	   (result <= 1 || (jittransferlink && (result == JitDirectTransferred ||
	    result == JitGuardFailed || result == JitLinkDeferred))) &&
	   (b->kind == JitLinear || b->kind == JitGuard || b->kind == JitBranch ||
	    (jitdirect && ((b->features & JitCall) ||
	     (jitretlink && retiring)))) &&
	   (nlinks = jitmulti ? R.jitlinkcount : (R.jitlinkindex != 0)) > 0){
		JitEntry *next, *prev = b;
		int total = done, debited = 0, retjumps = 0, transfers = 0;
		int transfer = (b->features & (JitCall|JitReturn)) != 0;
		Inst *pc;
		if(transfer)
			debited = done-1;
		/* Normal unprofiled completion: no partial entries or reports.
		 * Preserve the ordered exit trace for chain consumers, and
		 * charge each direct terminal's prefix only once. The helper
		 * retirement barrier above also protects this path. */
		if(jitlinkfast && cflag == 1 &&
		   (result <= 1 || result == JitDirectTransferred)){
			for(k = 0; k < nlinks; k++){
				linked = jitmulti ? R.jitlinktrace[k] : R.jitlinkindex;
				next = &j->entry[linked-1];
				pc = m->prog+linked-1;
				exit->links[k].pc = pc;
				exit->links[k].n = next->n;
				total += next->n;
				if(next->features & (JitCall|JitReturn))
					debited += next->n-1;
			}
			exit->nlinks = nlinks;
			exit->linked = done;
			exit->linkpc = exit->links[0].pc;
			exit->transferred = 1;
			exit->pc = result == JitDirectTransferred ? R.PC :
				next->kind == JitBranch && result ? next->target : pc+next->n;
			R.PC = exit->pc;
			R.IC -= total-1-debited;
			return total;
		}
		if(cflag > 1)
			jitreport(m, j, b, index, done, 0, 0, oldex, transfer);
		for(k = 0; k < nlinks; k++){
			int n, partial = 0;
			linked = jitmulti ? R.jitlinktrace[k] : R.jitlinkindex;
			next = &j->entry[linked-1];
			pc = m->prog+linked-1;
			n = next->n;
			if(k == nlinks-1){
				if(result == JitLinkDeferred){
					exit->pc = pc;
					break;
				}
				if(result == JitGuardFailed){
					partial = exit->guardfailed = 1;
					n = R.PC-pc-1;
					exit->pc = pc+n;
					if(n == 0)
						break;
				}else if(result == JitDirectTransferred)
					exit->pc = R.PC;
				else
					exit->pc = next->kind == JitBranch && result ? next->target : pc+n;
			}
			transfer = !partial && (next->features & (JitCall|JitReturn)) != 0;
			if(transfer){
				debited += n-1;
				transfers++;
			}
			if(prev->features & JitReturn)
				retjumps++;
			exit->links[exit->nlinks].pc = pc;
			exit->links[exit->nlinks++].n = n;
			total += n;
			if(cflag > 1)
				jitreport(m, j, next, linked-1, n, 0, partial, oldex, transfer);
			prev = next;
		}
		if(exit->nlinks){
			exit->linked = done;
			exit->linkpc = exit->links[0].pc;
		}
		exit->transferred = 1;
		R.PC = exit->pc;
		/* Every successful direct terminal already debited its own
		 * prefix. Account everything else, leaving xec's decrement. */
		R.IC -= total-1-debited;
		if(cflag > 1){
			if(retjumps && !j->retlinkreported){
				j->retlinkreported = 1;
				print(HOSTJIT_ARCH " JIT: %s native ret successor linked\n", m->name);
			}
			if(exit->nlinks && !j->linkreported){
				j->linkreported = 1;
				print(HOSTJIT_ARCH " JIT: %s native successor linked\n", m->name);
			}
			if(transfers && !j->transferlinkreported){
				j->transferlinkreported = 1;
				print(HOSTJIT_ARCH " JIT: %s native transfer successor linked\n", m->name);
			}
		}
		if(cflag == 3){
			jitlinks += exit->nlinks;
			jitretlinks += retjumps;
			jittransferlinks += transfers;
			if(exit->nlinks > 1){
				jitmultiruns++;
				if(exit->nlinks > jitmultimax)
					jitmultimax = exit->nlinks;
			}
		}
		return total;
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
		if(!shortentry && !failed && (b->features & JitFrame)){
			if(result == JitFrameAllocated && !j->frameinlinereported){
				j->frameinlinereported = 1;
				print(HOSTJIT_ARCH " JIT: %s native inline frame executed\n", m->name);
			}else if(result != JitFrameAllocated && !j->framehelperreported){
				j->framehelperreported = 1;
				print(HOSTJIT_ARCH " JIT: %s native frame helper executed\n", m->name);
			}
		}
		if(!shortentry && !failed && (b->features & JitMframe)){
			if(result == JitFrameAllocated && !j->mframeinlinereported){
				j->mframeinlinereported = 1;
				print(HOSTJIT_ARCH " JIT: %s native inline mframe executed\n", m->name);
			}else if(result != JitFrameAllocated && !j->mframehelperreported){
				j->mframehelperreported = 1;
				print(HOSTJIT_ARCH " JIT: %s native mframe helper executed\n", m->name);
			}
		}
		jitreport(m, j, b, index, done, shortentry, failed, oldex, result == JitDirectTransferred);
#else
		jitreport(m, j, b, index, done);
#endif
	}
	return done;
}

int
hostjitrun(Module *m, int index, int budget, HostJitExit *exit)
{
	return jitrun(m, index, budget, exit, HostJitChainMax-1);
}

#if defined(NT_AMD64) || defined(AMD64_HYBRID_TEST)
uvlong
hostjitmultiruns(void)
{
	return jitmultiruns;
}

int
hostjitmultimax(void)
{
	return jitmultimax;
}

uvlong
hostjittransferlinks(void)
{
	return jittransferlinks;
}

uvlong
hostjitretlinks(void)
{
	return jitretlinks;
}

uvlong
hostjitlinks(void)
{
	return jitlinks;
}

const HostJitChainStats *
hostjitchainstats(void)
{
	return &chainstats;
}

/* Chain ordinary native blocks and transferring terminals in C, under the
 * VM lock, without re-entering the general interpreter dispatch. Each native
 * entry retains its own frame/module bounds, quantum, PC and guard checks.
 * Bounded native successor jumps may run several leaf entries at once.
 * A helper may block, raise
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
	int blocks, done, op, k, prevop = INOP, cruns = 0;

	last->dis = 0;
	for(blocks = 0; blocks < HostJitChainMax && R.IC > 0; ){
		/* Do not consult m after a successful retiring RET. Capture
		 * integer addresses before entry for diagnostics/profile only. */
		pc = (uintptr)R.PC;
		base = (uintptr)m->prog;
		done = jitrun(m, index, R.IC, &exit, HostJitChainMax-blocks-1);
		if(done <= 0){
			/* The next PC was validated before the attempt; the
			 * normal interpreter path need not repeat this lookup. */
			last->dis = 1;
			break;
		}
		if(exit.snapshot)
			op = exit.ops[done-1];
		else if(exit.linked)
			op = exit.links[exit.nlinks-1].pc[exit.links[exit.nlinks-1].n-1].op;
		else
			op = ((Inst*)pc)[done-1].op;
		last->pc = exit.linked ? (uintptr)(exit.links[exit.nlinks-1].pc+exit.links[exit.nlinks-1].n-1) : pc+(done-1)*sizeof(Inst);
		last->base = base;
		last->op = op;
		/* A link is counted only if its successor actually ran. */
		if(blocks && cflag == 3){
			if(!cruns++)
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
		if(exit.linked){
			/* The inner machine-code jump is counted separately from
			 * C chain links. Preserve both per-block profile events. */
			if(profile != nil){
				profile((Inst*)pc, nil, exit.linked, 1, 0);
				for(k = 0; k < exit.nlinks; k++)
					profile(exit.links[k].pc, nil, exit.links[k].n, 1, 0);
			}
			blocks += exit.nlinks;
		}else if(profile != nil)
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
