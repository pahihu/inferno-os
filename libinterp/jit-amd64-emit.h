/*
 * Microsoft x64 hybrid encoder.
 * RCX = Dis frame, RDX = module data. RAX, R8, R9, R10 and R11
 * are volatile scratch; no calls, stack use or nonvolatile registers.
 * R9 is the fourth ABI argument, a pointer to REG. Linear instructions
 * preserve it so each direct SSE2 operation can publish its precise Dis PC
 * before executing. Guarded instructions also preserve R9.
 * Keep both frame/module argument registers live across each leaf instruction.
 * Helper entries tail-jump using R8; standalone entries receive it as
 * the third ABI argument, fused terminals bind it after all prefix
 * instructions. Both inherit the caller's return address and shadow space. MFRAME/MCALL
 * consume three resolved operand addresses (or a signed middle
 * immediate) in RCX/RDX/R8/R9 and bind their helper in R11.
 */
enum { JitMaxBytes = 768, JitBlockMax = HostJitBlockMax };
enum { JitLinear, JitBranch, JitGuard, JitSingle, JitTail };
enum { JitGuardFailed = 2, JitFrameAllocated = 6 };
enum { JitBranches = 1, JitShifts = 2, JitDivides = 4, JitReals = 8, JitArrays = 16, JitIndirect = 32, JitReuse = 64, JitMemOperands = 128, JitStoreElide = 256, JitLea = 512, JitIndirectBranch = 1024, JitMovp = 2048, JitMframe = 4096, JitMcall = 8192, JitReturn = 16384, JitFrame = 32768, JitCall = 65536, JitInlineFrame = 131072, JitInlineMframe = 262144 };
typedef uintptr (__attribute__((ms_abi)) *JitHelper)(WORD**, WORD**);
typedef uintptr (__attribute__((ms_abi)) *JitLocalFrameHelper)(WORD*, void**);
typedef uintptr (__attribute__((ms_abi)) *JitFrameHelper)(Modlink**, void**, WORD*, WORD);
typedef uintptr (__attribute__((ms_abi)) *JitLocalCallHelper)(void**, Inst**);
typedef uintptr (__attribute__((ms_abi)) *JitCallHelper)(void**, Modlink**, WORD*, WORD);
typedef uintptr (__attribute__((ms_abi)) *JitRetHelper)(void);
typedef struct JitEmit JitEmit;
struct JitEmit {
	uchar w[JitMaxBytes];
	int n, kind, features, storelen;
	int retlink; /* optional direct RET success RET offset plus one */
	uint fp, mp;
};

enum { Jax = 0, Jcx = 1, Jdx = 2, J8 = 8, J9 = 9, J10 = 10, J11 = 11 };

static void
jb(JitEmit *e, uint b)
{
	e->w[e->n++] = b;
}

static void
jimm(JitEmit *e, uintptr v, int bytes)
{
	int i;
	for(i = 0; i < bytes; i++){
		jb(e, v);
		v >>= 8;
	}
}

/* REX.W and extension bits, followed by register-direct ModRM. */
static void
jreg(JitEmit *e, int op, int dst, int src)
{
	jb(e, 0x48 | ((src>>3)<<2) | (dst>>3));
	jb(e, op);
	jb(e, 0xc0 | ((src&7)<<3) | (dst&7));
}

/* Base registers used here never need a SIB byte. */
static void
jrawmem(JitEmit *e, int base, intptr off, int size, int reg, int store)
{
	if(store && size == 2)
		jb(e, 0x66);
	jb(e, (size == 8 ? 0x48 : 0x40) | ((reg>>3)<<2) | (base>>3));
	if(!store && size <= 2){
		jb(e, 0x0f);
		jb(e, size == 1 ? 0xb6 : 0xb7);
	}else
		jb(e, store ? (size == 1 ? 0x88 : 0x89) : 0x8b);
	jb(e, 0x80 | ((reg&7)<<3) | (base&7));
	jimm(e, off, 4);
}

static int
jitbase(JitEmit *e, int mode, intptr off, int size, int store)
{
	int base;
	uint end;

	if(mode != AFP && mode != AMP)
		return -1;
	if(off < 0 || off % size || (uintptr)off / size > 4095 ||
	   (store && mode == AFP && off < sizeof(Frame)))
		return -1;
	end = off + size;
	if(mode == AFP){
		base = Jcx;
		if(e->fp < end) e->fp = end;
	}else{
		base = Jdx;
		if(e->mp < end) e->mp = end;
	}
	return base;
}

static int
jitmem(JitEmit *e, int mode, intptr off, int size, int reg, int store)
{
	int base = jitbase(e, mode, off, size, store);
	if(base < 0)
		return 0;
	jrawmem(e, base, off, size, reg, store);
	return 1;
}

/* Jcc skips the failure return. No guard can write a Dis destination. */
static void
jitguard(JitEmit *e, int cc)
{
	jb(e, 0x70|cc); jb(e, 6);
	jb(e, 0xb8); jimm(e, JitGuardFailed, 4); jb(e, 0xc3); /* mov eax,2; ret */
}

static void
jitvalidptr(JitEmit *e, int reg)
{
	jreg(e, 0x85, reg, reg);
	jitguard(e, 5); /* not host null */
	jb(e, 0x48 | (reg>>3)); jb(e, 0x83);
	jb(e, 0xf8 | (reg&7)); jb(e, 0xff);
	jitguard(e, 5); /* not Dis H (-1) */
}

/* DIND in dec.c loads an interior pointer, then adds a ushort offset.
 * Its provenance remains the verified Dis program's responsibility: the
 * pointer need not point at a heap header (array indexes, slice interiors,
 * VAR/return slots). Bound the direct pointer slot and guard nil/wrap before
 * accessing it. Never inspect a guessed heap header or write a managed ref.
 */
static int
jitaddress(JitEmit *e, int mode, Adr *a, int size, int reg)
{
	if(mode != (AFP|AIND) && mode != (AMP|AIND))
		return 0;
	if(!jitmem(e, mode & ~AIND, a->i.f, sizeof(uintptr), reg, 0))
		return 0;
	jitvalidptr(e, reg);
	if(a->i.s){
		jb(e, 0x48 | (reg>>3)); jb(e, 0x81);
		jb(e, 0xc0 | (reg&7)); jimm(e, a->i.s, 4);
		jitguard(e, 3); /* no address carry */
	}
	/* Byte range must not wrap even when the second offset is zero. */
	if(size > 1){
		jb(e, 0x48 | (reg>>3)); jb(e, 0x83);
		jb(e, 0xf8 | (reg&7)); jb(e, -(size-1));
		jitguard(e, 2);
	}
	e->kind = JitGuard;
	e->features |= JitIndirect;
	return 1;
}

static int
jitload(JitEmit *e, int mode, intptr off, int size, int reg)
{
	uintptr v;
	if(mode != AIMM)
		return jitmem(e, mode, off, size, reg, 0);
	v = off;
	if(size == 1) v &= 255;
	if(size == 2) v &= 65535;
	if(size == 4) v &= 0xffffffffU;
	jb(e, 0x48 | (reg>>3));
	jb(e, 0xb8 | (reg&7));
	jimm(e, v, 8);
	return 1;
}

static int
jitloadarg(JitEmit *e, int mode, Adr *a, int size, int reg)
{
	if(!(mode & AIND))
		return jitload(e, mode, a->imm, size, reg);
	if(!jitaddress(e, mode, a, size, J10))
		return 0;
	jrawmem(e, J10, 0, size, reg, 0);
	return 1;
}

static int
jitmiddle(Inst *i, JitEmit *e, int size, int branch)
{
	int mode;
	intptr off;
	switch(i->add & ARM){
	case AXNON:
		if(branch) return 0;
		return jitloadarg(e, UDST(i->add), &i->d, size, Jax);
	case AXIMM: mode = AIMM; off = (short)i->reg; break;
	case AXINF: mode = AFP; off = i->reg; break;
	case AXINM: mode = AMP; off = i->reg; break;
	default: return 0;
	}
	return jitload(e, mode, off, size, Jax);
}

static void
jittrue(JitEmit *e)
{
	jb(e, 0xb8); jimm(e, 1, 4); /* mov eax,1 */
}

/* Update R.PC without changing the operand registers or touching the
 * stack. This is emitted in each direct FP instruction, including branches.
 * Entry into any suffix of a block receives the same REG pointer.
 */
static void
jitfpc(JitEmit *e, Inst *i)
{
	jb(e, 0x49); jb(e, 0xbb); jimm(e, (uintptr)(i+1), 8);
	jrawmem(e, J9, offsetof(REG, PC), sizeof(Inst*), J11, 1);
}

static void jmovx(JitEmit*, int, int, int);

static int
jitbranch(Inst *i, JitEmit *e)
{
	int size, cc, real, swap;
	if(UDST(i->add) != AIMM)
		return 0;
	size = 8;
	real = swap = 0;
	switch(i->op){
	case IJMP: jittrue(e); goto done;
	case IBEQB: size = 1; /* fall through */
	case IBEQW: case IBEQL: cc = 4; break;
	case IBNEB: size = 1; /* fall through */
	case IBNEW: case IBNEL: cc = 5; break;
	case IBLTB: size = 1; cc = 2; break;
	case IBLEB: size = 1; cc = 6; break;
	case IBGTB: size = 1; cc = 7; break;
	case IBGEB: size = 1; cc = 3; break;
	case IBLTW: case IBLTL: cc = 12; break;
	case IBLEW: case IBLEL: cc = 14; break;
	case IBGTW: case IBGTL: cc = 15; break;
	case IBGEW: case IBGEL: cc = 13; break;
	case IBEQF: real = 1; cc = 4; break;
	case IBNEF: real = 1; cc = 5; break;
	case IBLTF: real = swap = 1; cc = 7; break;
	case IBLEF: real = swap = 1; cc = 3; break;
	case IBGTF: real = 1; cc = 7; break;
	case IBGEF: real = 1; cc = 3; break;
	default: return 0;
	}
	if(!jitloadarg(e, USRC(i->add), &i->s, size, J8) ||
	   !jitmiddle(i, e, size, 1))
		return 0;
	if(real){
		/* Guarded branches publish the post-instruction PC before the
		 * indirect read itself, not just before the FP comparison. */
		if(e->kind != JitGuard)
			jitfpc(e, i);
		jmovx(e, 0, J8, 1);
		jmovx(e, 1, Jax, 1);
		jb(e, 0x66); jb(e, 0x0f);
		/* Equality uses UCOMISD; ordered relations use COMISD like C.
		 * Swapping operands allows below/less tests to reject unordered. */
		jb(e, cc == 4 || cc == 5 ? 0x2e : 0x2f);
		jb(e, swap ? 0xc8 : 0xc1);
		e->features |= JitReals;
	}else
		jreg(e, 0x39, J8, Jax); /* cmp source, middle */
	jb(e, 0x0f); jb(e, 0x90|cc); jb(e, 0xc0); /* setcc al */
	if(real && (cc == 4 || cc == 5)){
		jb(e, 0x41); jb(e, 0x0f); jb(e, cc == 4 ? 0x9b : 0x9a); jb(e, 0xc0);
		jb(e, 0x44); jb(e, cc == 4 ? 0x20 : 0x08); jb(e, 0xc0);
	}
	jb(e, 0x0f); jb(e, 0xb6); jb(e, 0xc0); /* movzx eax,al */
done:
	/* A branch still terminates the native block and needs a validated
	 * Dis target. Guard failure is the separate return value 2. */
	if(e->kind == JitGuard)
		e->features |= JitIndirectBranch;
	e->kind = JitBranch;
	e->features |= JitBranches;
	return e->n;
}

/* Register bit moves between volatile GPRs and XMM0/XMM1. */
static void
jmovx(JitEmit *e, int xmm, int gpr, int to_xmm)
{
	jb(e, 0x66); jb(e, 0x48 | (gpr>>3));
	jb(e, 0x0f); jb(e, to_xmm ? 0x6e : 0x7e);
	jb(e, 0xc0 | (xmm<<3) | (gpr&7));
}

static void
jitreal(JitEmit *e, Inst *i)
{
	int op = i->op;
	if(op == ICVTFW || op == ICVTFL){
		/* Match the interpreter's add/subtract half followed by
		 * truncation, including current MXCSR rounding. Defer NaNs,
		 * infinities and magnitudes >= 2^62 before any FP side effect.
		 * This conservative integer-bit test avoids conversion traps
		 * or implementation-defined overflow differences. */
		e->kind = JitGuard;
		jreg(e, 0x89, J11, Jax);
		jb(e, 0x49); jb(e, 0xd1); jb(e, 0xe3); /* shl r11,1 */
		jb(e, 0x49); jb(e, 0xb8); jimm(e, 0x87a0000000000000ULL, 8);
		jreg(e, 0x39, J11, J8);
		jitguard(e, 2);
		jb(e, 0x49); jb(e, 0xb8); jimm(e, 0x3fe0000000000000ULL, 8);
		jreg(e, 0x85, Jax, Jax);
		jb(e, 0x79); jb(e, 5); /* jns: positive half */
		jb(e, 0x49); jb(e, 0x0f); jb(e, 0xba); jb(e, 0xe8); jb(e, 63);
		jmovx(e, 0, Jax, 1);
		jmovx(e, 1, J8, 1);
		jb(e, 0xf2); jb(e, 0x0f); jb(e, 0x58); jb(e, 0xc1);
		jb(e, 0xf2); jb(e, 0x48); jb(e, 0x0f); jb(e, 0x2c); jb(e, 0xc0);
		e->features |= JitReals;
		return;
	}
	/* Guarded instructions have a PC checkpoint prepended by jitemit. */
	if(e->kind != JitGuard)
		jitfpc(e, i);
	switch(op){
	case INEGF:
		/* IEEE sign flip, including signed zero and NaN payloads. */
		jb(e, 0x49); jb(e, 0xb8); jimm(e, (uintptr)1<<63, 8);
		jreg(e, 0x31, Jax, J8);
		break;
	case ICVTWF: case ICVTLF:
		jb(e, 0xf2); jb(e, 0x48); jb(e, 0x0f); jb(e, 0x2a); jb(e, 0xc0);
		jmovx(e, 0, Jax, 0);
		break;
	case ICVTRF: case ICVTFR:
		jmovx(e, 0, Jax, 1);
		jb(e, op == ICVTRF ? 0xf3 : 0xf2);
		jb(e, 0x0f); jb(e, 0x5a); jb(e, 0xc0);
		jmovx(e, 0, Jax, 0);
		break;
	default:
		jmovx(e, 0, Jax, 1);
		jmovx(e, 1, J8, 1);
		jb(e, 0xf2); jb(e, 0x0f);
		jb(e, op == IADDF ? 0x58 : op == ISUBF ? 0x5c :
		      op == IMULF ? 0x59 : 0x5e);
		jb(e, 0xc1);
		jmovx(e, 0, Jax, 0);
		break;
	}
	e->features |= JitReals;
}

/* All array indexing opcodes take the index in d and store the raw interior
 * pointer in m. Use actual hosted structure offsets and WORD widths. */
static int
jitarray(Inst *i, JitEmit *e)
{
	int mode, size;

	switch(i->op){
	case IINDX: size = 0; break;
	case IINDB: size = sizeof(BYTE); break;
	case IINDW: size = sizeof(WORD); break;
	case IINDF: size = sizeof(REAL); break;
	case IINDL: size = sizeof(LONG); break;
	default: return 0;
	}
	switch(i->add & ARM){
	case AXINF: mode = AFP; break;
	case AXINM: mode = AMP; break;
	default: return 0;
	}
	if(!jitloadarg(e, USRC(i->add), &i->s, 8, J8) ||
	   !jitloadarg(e, UDST(i->add), &i->d, 8, Jax))
		return 0;
	jitvalidptr(e, J8);
	/* Unsigned compare catches negative as well as too-large indexes. */
	jb(e, 0x49); jb(e, 0x3b); jb(e, 0x80);
	jimm(e, offsetof(Array, len), 4);
	jitguard(e, 2);
	if(size == 0){
		jrawmem(e, J8, offsetof(Array, t), 8, J10, 0);
		jitvalidptr(e, J10);
		jrawmem(e, J10, offsetof(Type, size), 8, J10, 0);
		jreg(e, 0x85, J10, J10);
		jitguard(e, 15); /* positive element size */
		jb(e, 0x49); jb(e, 0x0f); jb(e, 0xaf); jb(e, 0xc2); /* imul rax,r10 */
		jitguard(e, 1); /* no signed overflow */
	}else if(size != 1){
		jb(e, 0x48); jb(e, 0x6b); jb(e, 0xc0); jb(e, size);
		jitguard(e, 1);
	}
	jrawmem(e, J8, offsetof(Array, data), 8, J10, 0);
	jitvalidptr(e, J10);
	jreg(e, 0x01, Jax, J10);
	jitguard(e, 3);
	if(!jitmem(e, mode, i->reg, 8, Jax, 1))
		return 0;
	e->kind = JitGuard;
	e->features |= JitArrays;
	return e->n;
}

/* LEA assigns R.s itself, not the contents of R.s. These are raw
 * interior pointers (not IMOVP managed references), including a callee's
 * return address slot. Bound a direct source by one byte, not pointer
 * width: byte-sized or unaligned fields may legitimately be addressed.
 * Indirect operands use the existing nil/wrap guards before any store.
 * Addressing the instruction's immediate storage is left to Dis. */
static int
jitlea(Inst *i, JitEmit *e)
{
	int sm, dm, base;

	if(i->op != ILEA || (i->add & ARM) != AXNON)
		return 0;
	sm = USRC(i->add);
	dm = UDST(i->add);
	if(sm & AIND){
		if(!jitaddress(e, sm, &i->s, 1, Jax))
			return 0;
	}else{
		base = jitbase(e, sm, i->s.ind, 1, 0);
		if(base < 0)
			return 0;
		jb(e, 0x48); jb(e, 0x8d); /* lea rax,[frame/module+offset] */
		jb(e, 0x80 | base); jimm(e, i->s.ind, 4);
	}
	if(dm & AIND){
		if(!jitaddress(e, dm, &i->d, sizeof(uintptr), J10))
			return 0;
		jrawmem(e, J10, 0, sizeof(uintptr), Jax, 1);
	}else if(!jitmem(e, dm, i->d.ind, sizeof(uintptr), Jax, 1))
		return 0;
	e->features |= JitLea;
	return e->n;
}

/* Resolve a pointer-sized SLOT, without reading or changing its
 * contents. Direct destinations cannot overwrite the frame header.
 * Only the Dis nil sentinel is accepted as an immediate pointer. */
static int
jitptrslot(JitEmit *e, int mode, Adr *a, int reg, int store)
{
	int base;

	if(mode & AIND)
		return jitaddress(e, mode, a, sizeof(WORD*), reg);
	if(mode == AIMM && !store && a->imm == (intptr)H){
		jb(e, 0x48 | (reg>>3)); jb(e, 0xb8 | (reg&7));
		jimm(e, (uintptr)&a->imm, 8);
		return 1;
	}
	base = jitbase(e, mode, a->ind, sizeof(WORD*), store);
	if(base < 0)
		return 0;
	jb(e, 0x48 | ((reg>>3)<<2)); jb(e, 0x8d);
	jb(e, 0x80 | ((reg&7)<<3) | base); jimm(e, a->ind, 4);
	return 1;
}

/* This is deliberately not a C call inside a leaf block. A standalone
 * entry resolves both slots, publishes the Dis PC and tail-jumps to the
 * ABI-compatible runtime helper. No generated stack frame needs SEH
 * unwind metadata, including if destroy() raises a Dis exception.
 * Preserve R8 (helper) and R9 (REG pointer) until the transfer. */
static int
jitmovp(Inst *i, JitEmit *e)
{
	if(i->op != IMOVP || (i->add & ARM) != AXNON ||
	   !jitptrslot(e, USRC(i->add), &i->s, Jax, 0) ||
	   !jitptrslot(e, UDST(i->add), &i->d, J10, 1))
		return 0;
	jreg(e, 0x89, Jcx, Jax);
	jreg(e, 0x89, Jdx, J10);
	jb(e, 0x41); jb(e, 0xff); jb(e, 0xe0); /* jmp r8 */
	e->kind = JitSingle;
	e->features |= JitMovp;
	return e->n;
}

/* Transferring terminals debit the exact completed prefix only after
 * all guards have succeeded. R9 still addresses the live REG. */
static void
jitdebitprefix(JitEmit *e)
{
	jrawmem(e, J9, offsetof(REG, jitprefix), sizeof(int), J11, 0);
	jb(e, 0x45); jb(e, 0x29); jb(e, 0x99); /* sub [r9+disp32],r11d */
	jimm(e, offsetof(REG, IC), 4);
}

/* FRAME uses the current module's type table. Unlike MFRAME the
 * source is an integer type index, not a module reference. Pass its
 * full-width slot (including the Dis immediate) to the shared allocator.
 * Resolve both slots before changing the ABI argument registers. */
static int
jitframeop(Inst *i, JitEmit *e)
{
	if(i->op != IFRAME || (i->add & ARM) != AXNON)
		return 0;
	if(USRC(i->add) == AIMM){
		jb(e, 0x48); jb(e, 0xb8);
		jimm(e, (uintptr)&i->s.imm, 8);
	}else if(!jitptrslot(e, USRC(i->add), &i->s, Jax, 0))
		return 0;
	if(!jitptrslot(e, UDST(i->add), &i->d, J10, 1))
		return 0;
	jreg(e, 0x89, Jcx, Jax);
	jreg(e, 0x89, Jdx, J10);
	jb(e, 0x41); jb(e, 0xff); jb(e, 0xe3); /* jmp r11; bound below */
	e->kind = JitSingle;
	e->features |= JitFrame;
	return e->n;
}

/* Local CALL consumes a raw frame-pointer slot and a loader-relocated
 * immediate Dis target (validated against the current module by jitencode).
 * Check the source slot and frame value before the quantum debit. The
 * shared call operation installs the caller link and switches FP/PC. */
static int
jitcallop(Inst *i, JitEmit *e)
{
	if(i->op != ICALL || (i->add & ARM) != AXNON ||
	   UDST(i->add) != AIMM || USRC(i->add) == AIMM ||
	   !jitptrslot(e, USRC(i->add), &i->s, Jax, 0))
		return 0;
	jrawmem(e, Jax, 0, sizeof(void*), J11, 0);
	jitvalidptr(e, J11);
	jitdebitprefix(e);
	jreg(e, 0x89, Jcx, Jax);
	jb(e, 0x48); jb(e, 0xba); /* mov rdx, &i->d.ins */
	jimm(e, (uintptr)&i->d.ins, 8);
	jb(e, 0x41); jb(e, 0xff); jb(e, 0xe3); /* jmp r11; bound below */
	e->kind = JitSingle;
	e->features |= JitCall;
	return e->n;
}

/* Local CALL is just a frame link and PC transfer. Preserve canonical
 * decoded slots as in hostjitcall; no allocation or module change. */
static int
jitdirectcall(Inst *i, JitEmit *e)
{
	if(i->op != ICALL || (i->add & ARM) != AXNON ||
	   UDST(i->add) != AIMM || USRC(i->add) == AIMM ||
	   !jitptrslot(e, USRC(i->add), &i->s, Jax, 0))
		return 0;
	jrawmem(e, Jax, 0, sizeof(void*), J10, 0);
	jitvalidptr(e, J10);
	jitdebitprefix(e);
	jrawmem(e, J9, offsetof(REG, s), 8, Jax, 1);
	jb(e, 0x49); jb(e, 0xb8); jimm(e, (uintptr)&i->d.ins, 8);
	jrawmem(e, J9, offsetof(REG, d), 8, J8, 1);
	jrawmem(e, J9, offsetof(REG, m), 8, J8, 1);
	jrawmem(e, J9, offsetof(REG, PC), 8, J11, 0);
	jrawmem(e, J10, offsetof(Frame, lr), 8, J11, 1);
	jrawmem(e, J10, offsetof(Frame, fp), 8, Jcx, 1);
	jrawmem(e, J9, offsetof(REG, FP), 8, J10, 1);
	jrawmem(e, J8, 0, 8, J11, 0);
	jrawmem(e, J9, offsetof(REG, PC), 8, J11, 1);
	jb(e, 0xb8); jimm(e, JitDirectTransferred, 4); jb(e, 0xc3);
	e->kind = JitSingle;
	e->features |= JitCall;
	return e->n;
}

/* MFRAME writes a raw frame pointer, not a managed reference; MCALL
 * reads the frame and module slots. Resolve
 * source/destination slots and the middle index slot before transferring
 * to the shared interpreter operation. AXIMM is a signed short, as
 * in dec.c; AXNON aliases the destination (read before allocation).
 * The PC checkpoint precedes all guards and is the last use of R9 as
 * an entry argument except for MCALL's quantum debit. No debit can
 * occur until all operand guards have succeeded. */
static int
jitmoduleslots(Inst *i, JitEmit *e)
{
	Adr a;
	int mode;

	if((i->op != IMFRAME && i->op != IMCALL) ||
	   (i->op == IMCALL && USRC(i->add) == AIMM) ||
	   !jitptrslot(e, USRC(i->add), &i->s, Jax, 0) ||
	   !jitptrslot(e, UDST(i->add), &i->d, J10, i->op == IMFRAME))
		return 0;
	switch(i->add & ARM){
	case AXNON:
		jreg(e, 0x89, J8, J10);
		break;
	case AXIMM:
		jb(e, 0x45); jb(e, 0x31); jb(e, 0xc0); /* xor r8d,r8d */
		break;
	case AXINF: case AXINM:
		mode = (i->add & ARM) == AXINF ? AFP : AMP;
		a.ind = i->reg;
		if(!jitptrslot(e, mode, &a, J8, 0))
			return 0;
		break;
	default:
		return 0;
	}
	return 1;
}

static int
jitmoduleop(Inst *i, JitEmit *e)
{
	if(!jitmoduleslots(i, e))
		return 0;
	if(i->op == IMCALL){
		/* Debit the entry-specific completed prefix before MCALL can
		 * change the quantum, block or raise. All guards are behind
		 * us; a failed guard still uses the normal prefix exit.
		 * R11 is scratch and R9 still addresses the live REG. */
		jitdebitprefix(e);
	}
	if((i->add & ARM) == AXIMM)
		jitload(e, AIMM, (short)i->reg, sizeof(WORD), J9);
	else{
		jb(e, 0x45); jb(e, 0x31); jb(e, 0xc9); /* xor r9d,r9d */
	}
	jreg(e, 0x89, Jcx, Jax);
	jreg(e, 0x89, Jdx, J10);
	jb(e, 0x41); jb(e, 0xff); jb(e, 0xe3); /* jmp r11; bound below */
	e->kind = JitSingle;
	e->features |= i->op == IMFRAME ? JitMframe : JitMcall;
	return e->n;
}

/* Canonical RET has no decoded operands. The root frame's nil
 * caller is a process exit, not a transfer: leave it to the interpreter
 * (including its final profile flush). No cleanup until the guard passes. */
static int
jitretop(Inst *i, JitEmit *e)
{
	if(i->op != IRET || i->add != (SRC(AXXX)|DST(AXXX)|AXNON) ||
	   !jitload(e, AFP, offsetof(Frame, fp), sizeof(void*), J11))
		return 0;
	jreg(e, 0x85, J11, J11);
	jitguard(e, 5);
	jitdebitprefix(e);
	jb(e, 0x41); jb(e, 0xff); jb(e, 0xe3); /* jmp r11; bound below */
	e->kind = JitSingle;
	e->features |= JitReturn;
	return e->n;
}

/* All slow RET branches converge before debit and the existing helper
 * tail jump. Relative offsets survive checkpoint insertion and copying. */
static int
jitnearbranch(JitEmit *e, int cc)
{
	int off;
	jb(e, 0x0f); jb(e, 0x80|cc);
	off = e->n;
	jimm(e, 0, 4);
	return off;
}

static int
jitdirectret(Inst *i, JitEmit *e, int link)
{
	int slow[3], k, end;
	if(i->op != IRET || i->add != (SRC(AXXX)|DST(AXXX)|AXNON) ||
	   !jitload(e, AFP, offsetof(Frame, fp), sizeof(void*), J10))
		return 0;
	jreg(e, 0x85, J10, J10);
	jitguard(e, 5);
	jrawmem(e, Jcx, offsetof(Frame, t), 8, Jax, 0);
	jreg(e, 0x85, Jax, Jax);
	slow[0] = jitnearbranch(e, 4); /* extended frame */
	jrawmem(e, Jcx, offsetof(Frame, mr), 8, J8, 0);
	jreg(e, 0x85, J8, J8);
	slow[1] = jitnearbranch(e, 5); /* module return */
	jrawmem(e, Jax, offsetof(Type, np), 4, J8, 0);
	jreg(e, 0x85, J8, J8);
	slow[2] = jitnearbranch(e, 5); /* managed references */
	jrawmem(e, Jcx, offsetof(Frame, lr), 8, J8, 0);
	jitdebitprefix(e);
	jrawmem(e, J9, offsetof(REG, FP), 8, J10, 1);
	jrawmem(e, J9, offsetof(REG, SP), 8, Jcx, 1);
	jrawmem(e, J9, offsetof(REG, PC), 8, J8, 1);
	jb(e, 0xb8); jimm(e, JitDirectTransferred, 4);
	if(link)
		e->retlink = e->n+1;
	jb(e, 0xc3);
	if(link)
		jimm(e, 0x90909090U, 4); /* reserved rel32 jump on fast path only */
	end = e->n;
	for(k = 0; k < 3; k++){
		e->n = slow[k];
		jimm(e, end-slow[k]-4, 4);
	}
	e->n = end;
	/* A linked RET must never call C on the shared native return
	 * address. The linked entry prechecks cleanup before its prefix;
	 * this additional guard is the final lifetime barrier. */
	if(link == 2){
		jb(e, 0x41); jb(e, 0x83); jb(e, 0xb9);
		jimm(e, offsetof(REG, jitlinkcount), 4); jb(e, 0);
		jitguard(e, 4);
	}
	jitdebitprefix(e);
	jb(e, 0x41); jb(e, 0xff); jb(e, 0xe3); /* bind shared RET below */
	e->kind = JitSingle;
	e->features |= JitReturn;
	return e->n;
}

static int
jitemitbody(Inst *i, JitEmit *e)
{
	int sz, dsz, msz, binary, shift, divide, rem, op, real, indirect;

	memset(e, 0, sizeof(*e));
	if(jitbranch(i, e))
		return e->n;
	memset(e, 0, sizeof(*e));
	if(jitarray(i, e))
		return e->n;
	memset(e, 0, sizeof(*e));
	if(jitlea(i, e))
		return e->n;
	memset(e, 0, sizeof(*e));
	if(jitmovp(i, e))
		return e->n;
	memset(e, 0, sizeof(*e));
	if(jitframeop(i, e))
		return e->n;
	memset(e, 0, sizeof(*e));
	if(jitcallop(i, e))
		return e->n;
	memset(e, 0, sizeof(*e));
	if(jitmoduleop(i, e))
		return e->n;
	memset(e, 0, sizeof(*e));
	if(jitretop(i, e))
		return e->n;
	memset(e, 0, sizeof(*e));
	sz = dsz = 8;
	binary = 1;
	shift = divide = rem = op = real = 0;
	switch(i->op){
	case IMOVB: sz = dsz = 1; /* fall through */
	case IMOVW: case IMOVL: case IMOVF:
	case ICVTLW: case ICVTWL: binary = 0; break;
	case ICVTBW: sz = 1; binary = 0; break;
	case ICVTWB: dsz = 1; binary = 0; break;
	case ICVTWS: dsz = 2; binary = 0; break;
	case ICVTSW: sz = 2; binary = 0; break;
	case IADDB: sz = dsz = 1; /* fall through */
	case IADDW: case IADDL: op = 0x01; break;
	case ISUBB: sz = dsz = 1; /* fall through */
	case ISUBW: case ISUBL: op = 0x29; break;
	case IMULB: sz = dsz = 1; /* fall through */
	case IMULW: case IMULL: op = 0xaf; break;
	case IANDB: sz = dsz = 1; /* fall through */
	case IANDW: case IANDL: op = 0x21; break;
	case IORB: sz = dsz = 1; /* fall through */
	case IORW: case IORL: op = 0x09; break;
	case IXORB: sz = dsz = 1; /* fall through */
	case IXORW: case IXORL: op = 0x31; break;
	case ISHLB: dsz = 1; /* fall through */
	case ISHLW: case ISHLL: shift = 4; break;
	case ISHRB: dsz = 1; shift = 5; break;
	case ISHRW: case ISHRL: shift = 7; break;
	case ILSRW: case ILSRL: shift = 5; break;
	case IMODB: rem = 1; /* fall through */
	case IDIVB: sz = dsz = 1; divide = 1; break;
	case IMODW: case IMODL: rem = 1; /* fall through */
	case IDIVW: case IDIVL: divide = 1; break;
	case IADDF: case ISUBF: case IMULF: case IDIVF: real = 1; break;
	case INEGF: case ICVTWF: case ICVTLF:
	case ICVTFW: case ICVTFL: real = 1; binary = 0; break;
	case ICVTRF: sz = 4; real = 1; binary = 0; break;
	case ICVTFR: dsz = 4; real = 1; binary = 0; break;
	/* Other managed operations and complex instructions stay Dis. */
	default: return 0;
	}
	msz = shift ? dsz : sz;
	if(!jitloadarg(e, USRC(i->add), &i->s, sz, binary ? J8 : Jax))
		return 0;
	if(binary && !jitmiddle(i, e, msz, 0))
		return 0;
	/* Resolve an indirect destination before any FP operation so fallback
	 * cannot alter FP flags or replay a fault. J10 survives division/shift. */
	indirect = UDST(i->add) & AIND;
	if(indirect && !jitaddress(e, UDST(i->add), &i->d, dsz, J10))
		return 0;
	if(real)
		jitreal(e, i);
	else if(i->op == ICVTSW){
		jb(e, 0x48); jb(e, 0x0f); jb(e, 0xbf); jb(e, 0xc0); /* movsx rax,ax */
	}else if(shift){
		e->kind = JitGuard;
		e->features |= JitShifts;
		jb(e, 0x49); jb(e, 0x83); jb(e, 0xf8); jb(e, dsz == 1 ? 32 : 64);
		jitguard(e, 2); /* unsigned count < width */
		jreg(e, 0x89, J11, Jcx);
		jreg(e, 0x89, Jcx, J8);
		jb(e, 0x48); jb(e, 0xd3); jb(e, 0xc0 | (shift<<3));
		jreg(e, 0x89, Jcx, J11);
	}else if(divide){
		e->kind = JitGuard;
		e->features |= JitDivides;
		jreg(e, 0x85, J8, J8);
		jitguard(e, 5); /* nonzero */
		if(sz == 8){
			jb(e, 0x49); jb(e, 0x83); jb(e, 0xf8); jb(e, 0xff);
			jitguard(e, 5); /* defer -1, including INT64_MIN/-1 */
		}
		jreg(e, 0x89, J11, Jdx);
		if(sz == 8){
			jb(e, 0x48); jb(e, 0x99); /* cqo */
		}else{
			jb(e, 0x31); jb(e, 0xd2); /* xor edx,edx */
		}
		jb(e, 0x49); jb(e, 0xf7); jb(e, sz == 8 ? 0xf8 : 0xf0);
		if(rem) jreg(e, 0x89, Jax, Jdx);
		jreg(e, 0x89, Jdx, J11);
	}else if(op == 0xaf){
		jb(e, 0x49); jb(e, 0x0f); jb(e, 0xaf); jb(e, 0xc0); /* imul rax,r8 */
	}else if(op)
		jreg(e, op, Jax, J8);
	if(indirect)
		jrawmem(e, J10, 0, dsz, Jax, 1);
	else if(!jitmem(e, UDST(i->add), i->d.imm, dsz, Jax, 1))
		return 0;
	return e->n;
}

/* A guard can leave a partly executed block, never a partly executed
 * instruction. The public PC checkpoint is post-instruction, as in xec.
 * The caller counts only the completed prefix and retries the failed op. */
static int
jitcheckpoint(Inst *i, JitEmit *e)
{
	JitEmit pc;
	if(e->kind == JitGuard || (e->features & (JitIndirectBranch|JitMovp|JitMframe|JitMcall|JitReturn|JitFrame|JitCall))){
		memset(&pc, 0, sizeof pc);
		jitfpc(&pc, i);
		if(e->n+pc.n > sizeof e->w)
			return 0;
		memmove(e->w+pc.n, e->w, e->n);
		memmove(e->w, pc.w, pc.n);
		e->n += pc.n;
		if(e->retlink)
			e->retlink += pc.n;
	}
	return e->n;
}

static int
jitemit(Inst *i, JitEmit *e)
{
	return jitemitbody(i, e) ? jitcheckpoint(i, e) : 0;
}

static int
jitemitdirect(Inst *i, JitEmit *e)
{
	memset(e, 0, sizeof *e);
	if(i->op == ICALL)
		return jitdirectcall(i, e) ? jitcheckpoint(i, e) : 0;
	if(i->op == IRET)
		return jitdirectret(i, e, 0) ? jitcheckpoint(i, e) : 0;
	return jitemit(i, e);
}

static int
jitemitretlink(Inst *i, JitEmit *e, int transfers)
{
	memset(e, 0, sizeof *e);
	return jitdirectret(i, e, transfers ? 2 : 1) ? jitcheckpoint(i, e) : 0;
}

/* A native prefix can freely clobber R8. Replace the final indirect
 * jump with an immediate helper binding followed by that same jump.
 * The PC checkpoint and slot guards emitted by jitemit remain intact,
 * including for independent suffix entries. The caller must terminate
 * the block here: no generated continuation or stack frame exists. */
static int
jitbindmovp(JitEmit *e, JitHelper helper)
{
	if(e->kind != JitSingle || !(e->features & JitMovp) ||
	   e->n < 3 || e->n+10 > sizeof e->w || helper == nil ||
	   memcmp(e->w+e->n-3, "\x41\xff\xe0", 3) != 0)
		return 0;
	e->n -= 3;
	jb(e, 0x49); jb(e, 0xb8); jimm(e, (uintptr)helper, 8);
	jb(e, 0x41); jb(e, 0xff); jb(e, 0xe0); /* jmp r8 */
	e->kind = JitTail;
	return e->n;
}

/* All four Microsoft ABI argument registers belong to MFRAME/MCALL, so
 * bind the helper in R11 even for standalone entries. Tail jumps retain
 * the caller's return address and shadow space, without JIT unwind data. */
static int
jitbindmodule(JitEmit *e, uintptr helper, int feature, int fuse)
{
	if(e->kind != JitSingle || !(e->features & feature) ||
	   e->n < 3 || e->n+10 > sizeof e->w || helper == 0 ||
	   memcmp(e->w+e->n-3, "\x41\xff\xe3", 3) != 0)
		return 0;
	e->n -= 3;
	jb(e, 0x49); jb(e, 0xbb); jimm(e, (uintptr)helper, 8);
	jb(e, 0x41); jb(e, 0xff); jb(e, 0xe3); /* jmp r11 */
	if(fuse)
		e->kind = JitTail;
	return e->n;
}

static int
jitbindframe(JitEmit *e, JitLocalFrameHelper helper, int fuse)
{
	return jitbindmodule(e, (uintptr)helper, JitFrame, fuse);
}

/*
 * Fast local FRAME. The loaded module owns its type descriptors for the
 * lifetime of its native code. Only specialize a valid immediate type
 * index and a small, bounded pointer map. Dynamic indices and larger
 * maps use the ordinary FRAME helper. The terminal keeps that helper as
 * its stack-extension slow path (same resolved slots and checkpoint).
 */
static int
jitinlineframe(Inst *i, JitEmit *e, Module *m, JitLocalFrameHelper helper, int fuse)
{
	Type *t;
	int k, b, nroot, root[24], slow[2], end;
	WORD off;

	if(i->op != IFRAME || USRC(i->add) != AIMM ||
	   i->s.imm < 0 || i->s.imm >= m->ntype || m->type == nil)
		return 0;
	t = m->type[i->s.imm];
	if(t == nil || t->size < (WORD)sizeof(Frame) || t->size > 0x7fffffff ||
	   t->size % sizeof(WORD) || t->np < 0 || t->np > 64)
		return 0;
	nroot = 0;
	for(k = 0; k < t->np; k++)
		for(b = 0; b < 8; b++){
			if(!(t->map[k] & (0x80 >> b)))
				continue;
			off = (k*8+b)*sizeof(WORD);
			if(off < (WORD)sizeof(Frame) || off >= t->size || nroot == nelem(root))
				return 0;
			root[nroot++] = off;
		}
	memset(e, 0, sizeof *e);
	if(!jitframeop(i, e))
		return 0;
	e->n -= 3; /* retain resolved RCX=source, RDX=destination */
	/* Compute the new stack pointer without changing SP. Both carry
	 * and equality with TS take the shared allocation/extension path. */
	jrawmem(e, J9, offsetof(REG, SP), 8, Jax, 0);
	jreg(e, 0x89, J8, Jax);
	jb(e, 0x49); jb(e, 0x81); jb(e, 0xc0); jimm(e, t->size, 4);
	jb(e, 0x0f); jb(e, 0x82); slow[0] = e->n; jimm(e, 0, 4); /* jc */
	jb(e, 0x4d); jb(e, 0x3b); jb(e, 0x81); jimm(e, offsetof(REG, TS), 4);
	jb(e, 0x0f); jb(e, 0x83); slow[1] = e->n; jimm(e, 0, 4); /* jae */
	/* No guards below here: publish the same decoder state and header
	 * as frame(), initialize exactly the pointer slots, not scalar
	 * locals or the not-yet-installed caller link. */
	jrawmem(e, J9, offsetof(REG, s), 8, Jcx, 1);
	jrawmem(e, J9, offsetof(REG, d), 8, Jdx, 1);
	jrawmem(e, J9, offsetof(REG, m), 8, Jdx, 1);
	jrawmem(e, J9, offsetof(REG, SP), 8, J8, 1);
	jitload(e, AIMM, (intptr)t, 8, J11);
	jrawmem(e, Jax, offsetof(Frame, t), 8, J11, 1);
	jb(e, 0x45); jb(e, 0x31); jb(e, 0xdb); /* xor r11d,r11d */
	jrawmem(e, Jax, offsetof(Frame, mr), 8, J11, 1);
	if(nroot){
		jitload(e, AIMM, (intptr)H, 8, J11);
		for(k = 0; k < nroot; k++)
			jrawmem(e, Jax, root[k], 8, J11, 1);
	}
	jrawmem(e, Jdx, 0, 8, Jax, 1);
	jb(e, 0xb8); jimm(e, JitFrameAllocated, 4); jb(e, 0xc3);
	end = e->n;
	for(k = 0; k < nelem(slow); k++){
		e->n = slow[k];
		jimm(e, end-slow[k]-4, 4);
	}
	e->n = end;
	jb(e, 0x41); jb(e, 0xff); jb(e, 0xe3);
	e->features |= JitInlineFrame;
	return jitcheckpoint(i, e) && jitbindframe(e, helper, fuse);
}

static int
jitbindmframe(JitEmit *e, JitFrameHelper helper, int fuse)
{
	return jitbindmodule(e, (uintptr)helper, JitMframe, fuse);
}

/* Patch a rel32 conditional branch. Positions remain valid when the
 * precise-PC checkpoint is prepended. */
static void
jitpatchbranch(JitEmit *e, int at, int target)
{
	int end = e->n;
	e->n = at;
	jimm(e, target-at-4, 4);
	e->n = end;
}

/*
 * MFRAME's descriptor is selected by the live module reference and the
 * signed C int conversion of W(m), not by the caller's module. Use the
 * linked export table only for nonnegative, bounded indices; negative
 * indices select the uncounted ext table and retain the shared helper.
 * Resolve all slots before publishing decoder state. All subsequent
 * slow exits share the existing helper with identical argument slots.
 *
 * A map of up to eight bytes fits into a single, MSB-first register.
 * Read exactly np bytes (dtype's allocation may end at map+np).
 * Check the header bits and the last set bit against size before any
 * frame or SP write. No descriptor address survives the terminal.
 */
static int
jitbindinlinemframe(Inst *i, JitEmit *e, JitFrameHelper helper, int fuse)
{
	int slow[16], ns = 0, k, loop, empty, nomap, done, end;
	int immediate = (i->add & ARM) == AXIMM;

	if(i->op != IMFRAME)
		return 0;
	memset(e, 0, sizeof *e);
	if(!jitmoduleslots(i, e) || e->n > 160)
		return 0;
	/* R9 remains REG; the canonical slots also free volatile registers
	 * for the dynamic type/map lookup. AXIMM uses the decoder temp. */
	jrawmem(e, J9, offsetof(REG, s), 8, Jax, 1);
	jrawmem(e, J9, offsetof(REG, d), 8, J10, 1);
	if(immediate){
		jitload(e, AIMM, (short)i->reg, 8, Jcx);
		jrawmem(e, J9, offsetof(REG, t), 8, Jcx, 1);
		jb(e, 0x4d); jb(e, 0x8d); jb(e, 0x81);
		jimm(e, offsetof(REG, t), 4); /* lea r8,[r9+t] */
	}
	jrawmem(e, J9, offsetof(REG, m), 8, J8, 1);
	jrawmem(e, Jax, 0, 8, J11, 0);
	jreg(e, 0x85, J11, J11);
	slow[ns++] = jitnearbranch(e, 4); /* host nil */
	jb(e, 0x49); jb(e, 0x83); jb(e, 0xfb); jb(e, 0xff);
	slow[ns++] = jitnearbranch(e, 4); /* Dis H: helper raises */
	jrawmem(e, J8, 0, 4, Jcx, 0);
	jb(e, 0x85); jb(e, 0xc9);
	slow[ns++] = jitnearbranch(e, 8); /* negative ext index */
	jb(e, 0x41); jb(e, 0x3b); jb(e, 0x8b);
	jimm(e, offsetof(Modlink, nlinks), 4);
	slow[ns++] = jitnearbranch(e, 13); /* signed >= nlinks */
	jb(e, 0x48); jb(e, 0x69); jb(e, 0xc9);
	jimm(e, sizeof(Modl), 4); /* imul rcx,rcx,sizeof(Modl) */
	jreg(e, 0x01, J11, Jcx);
	jrawmem(e, J11, offsetof(Modlink, links)+offsetof(Modl, frame), 8, J11, 0);
	jreg(e, 0x85, J11, J11);
	slow[ns++] = jitnearbranch(e, 4);
	jb(e, 0x49); jb(e, 0x83); jb(e, 0xfb); jb(e, 0xff);
	slow[ns++] = jitnearbranch(e, 4);
	jrawmem(e, J11, offsetof(Type, size), 8, J10, 0);
	jb(e, 0x49); jb(e, 0x83); jb(e, 0xfa); jb(e, sizeof(Frame));
	slow[ns++] = jitnearbranch(e, 2); /* unsigned below header */
	jb(e, 0x49); jb(e, 0x81); jb(e, 0xfa); jimm(e, 0x7fffffff, 4);
	slow[ns++] = jitnearbranch(e, 7); /* negative or too large */
	jb(e, 0x41); jb(e, 0xf6); jb(e, 0xc2); jb(e, sizeof(WORD)-1);
	slow[ns++] = jitnearbranch(e, 5);
	jrawmem(e, J11, offsetof(Type, np), 4, Jcx, 0);
	jb(e, 0x83); jb(e, 0xf9); jb(e, 8);
	slow[ns++] = jitnearbranch(e, 7); /* negative or >8 */
	jb(e, 0x45); jb(e, 0x31); jb(e, 0xc0);
	jb(e, 0x85); jb(e, 0xc9);
	empty = jitnearbranch(e, 4);
	jb(e, 0x49); jb(e, 0x8d); jb(e, 0x93);
	jimm(e, offsetof(Type, map), 4);
	loop = e->n;
	jrawmem(e, Jdx, 0, 1, Jax, 0);
	jb(e, 0x49); jb(e, 0xc1); jb(e, 0xe0); jb(e, 8);
	jreg(e, 0x09, J8, Jax);
	jb(e, 0x48); jb(e, 0xff); jb(e, 0xc2);
	jb(e, 0xff); jb(e, 0xc9);
	jitpatchbranch(e, jitnearbranch(e, 5), loop);
	jrawmem(e, J11, offsetof(Type, np), 4, Jcx, 0);
	jb(e, 0xf7); jb(e, 0xd9); /* neg ecx */
	jb(e, 0xc1); jb(e, 0xe1); jb(e, 3); /* shl ecx,3 */
	jb(e, 0x49); jb(e, 0xd3); jb(e, 0xe0); /* shl r8,cl */
	jitpatchbranch(e, empty, e->n);
	jreg(e, 0x85, J8, J8);
	nomap = jitnearbranch(e, 4);
	jreg(e, 0x89, Jdx, J8);
	jb(e, 0x48); jb(e, 0xc1); jb(e, 0xea); jb(e, 64-sizeof(Frame)/sizeof(WORD));
	slow[ns++] = jitnearbranch(e, 5); /* map must not cover the header */
	jb(e, 0x49); jb(e, 0x0f); jb(e, 0xbc); jb(e, 0xc0); /* bsf rax,r8 */
	jb(e, 0x83); jb(e, 0xf0); jb(e, 63); /* xor eax,63 */
	jb(e, 0x48); jb(e, 0xc1); jb(e, 0xe0); jb(e, 3);
	jreg(e, 0x39, Jax, J10);
	slow[ns++] = jitnearbranch(e, 3); /* last root outside size */
	jitpatchbranch(e, nomap, e->n);
	jrawmem(e, J9, offsetof(REG, SP), 8, Jax, 0);
	jreg(e, 0x01, J10, Jax);
	slow[ns++] = jitnearbranch(e, 2); /* carry */
	jb(e, 0x4d); jb(e, 0x3b); jb(e, 0x91); jimm(e, offsetof(REG, TS), 4);
	slow[ns++] = jitnearbranch(e, 3); /* >= TS */
	/* Valid descriptor and space. Commit using the same store order as
	 * mframe(), without touching caller links, scalar slots or IC. */
	jrawmem(e, J9, offsetof(REG, SP), 8, J10, 1);
	jrawmem(e, Jax, offsetof(Frame, t), 8, J11, 1);
	jb(e, 0x31); jb(e, 0xd2);
	jrawmem(e, Jax, offsetof(Frame, mr), 8, Jdx, 1);
	loop = e->n;
	jreg(e, 0x85, J8, J8);
	done = jitnearbranch(e, 4);
	jb(e, 0x49); jb(e, 0x0f); jb(e, 0xbd); jb(e, 0xc8); /* bsr rcx,r8 */
	jb(e, 0x49); jb(e, 0x0f); jb(e, 0xb3); jb(e, 0xc8); /* btr r8,rcx */
	jb(e, 0x83); jb(e, 0xf1); jb(e, 63);
	jb(e, 0x48); jb(e, 0xc7); jb(e, 0x04); jb(e, 0xc8);
	jimm(e, -1, 4); /* mov qword [rax+rcx*8],H */
	jb(e, 0xe9); end = e->n; jimm(e, loop-end-4, 4);
	jitpatchbranch(e, done, e->n);
	jrawmem(e, J9, offsetof(REG, d), 8, Jdx, 0);
	jrawmem(e, Jdx, 0, 8, Jax, 1);
	jb(e, 0xb8); jimm(e, JitFrameAllocated, 4); jb(e, 0xc3);
	end = e->n;
	for(k = 0; k < ns; k++)
		jitpatchbranch(e, slow[k], end);
	/* Recreate the helper ABI; it owns extend(), error and negative
	 * export semantics. No SP/destination changes occurred on this path. */
	jrawmem(e, J9, offsetof(REG, s), 8, Jcx, 0);
	jrawmem(e, J9, offsetof(REG, d), 8, Jdx, 0);
	if(immediate){
		jb(e, 0x45); jb(e, 0x31); jb(e, 0xc0);
		jitload(e, AIMM, (short)i->reg, 8, J9);
	}else{
		jrawmem(e, J9, offsetof(REG, m), 8, J8, 0);
		jb(e, 0x45); jb(e, 0x31); jb(e, 0xc9);
	}
	jb(e, 0x41); jb(e, 0xff); jb(e, 0xe3);
	e->kind = JitSingle;
	e->features |= JitMframe|JitInlineMframe;
	return jitcheckpoint(i, e) && jitbindmframe(e, helper, fuse);
}

static int
jitbindcall(JitEmit *e, JitLocalCallHelper helper, int fuse)
{
	return jitbindmodule(e, (uintptr)helper, JitCall, fuse);
}

static int
jitbindmcall(JitEmit *e, JitCallHelper helper, int fuse)
{
	return jitbindmodule(e, (uintptr)helper, JitMcall, fuse);
}

static int
jitbindret(JitEmit *e, JitRetHelper helper, int fuse)
{
	return jitbindmodule(e, (uintptr)helper, JitReturn, fuse);
}

/*
 * Write-through one-value cache for direct scalar/real chains. RAX or XMM0
 * holds the preceding instruction's exact stored value. Every store is
 * materialized before the next instruction, including before any FP trap.
 * Unsupported/indirect instructions clear the cache. A suffix that consumes
 * the cached value gets its own reload trampoline; fallthrough skips it.
 */
enum { JitCacheInt = 1, JitCacheReal };
typedef struct JitCache JitCache;
struct JitCache {
	int kind, mode;
	intptr off;
};

static int
jitcachematch(JitCache *c, int kind, int mode, intptr off)
{
	return c->kind == kind && c->mode == mode && c->off == off;
}

/* Compact ModRM displacement for frame/module bases, no SIB. */
static void
jdispmem(JitEmit *e, int base, intptr off, int reg)
{
	int mod = off == 0 ? 0 : off >= -128 && off <= 127 ? 1 : 2;
	jb(e, (mod<<6) | ((reg&7)<<3) | (base&7));
	if(mod)
		jimm(e, off, mod == 1 ? 1 : 4);
}

static void
jitgmem(JitEmit *e, int base, intptr off, int op)
{
	jb(e, 0x48);
	if(op > 255)
		jb(e, op>>8);
	jb(e, op);
	jdispmem(e, base, off, Jax);
}

/* MOVSD / scalar SSE2 operations with m64 and volatile XMM0. */
static void
jitxmemreg(JitEmit *e, int base, intptr off, int prefix, int op, int reg)
{
	jb(e, prefix); jb(e, 0x0f); jb(e, op);
	jdispmem(e, base, off, reg);
}
static void
jitxmem(JitEmit *e, int base, intptr off, int op)
{
	jitxmemreg(e, base, off, 0xf2, op, 0);
}

static int
jitfastload(JitEmit *e, int kind, int mode, intptr off, JitCache *in, JitCache *reload)
{
	int base;

	if(mode == AIMM){
		jitload(e, mode, off, 8, Jax);
		if(kind == JitCacheReal)
			jmovx(e, 0, Jax, 1);
		return 1;
	}
	base = jitbase(e, mode, off, 8, 0);
	if(base < 0)
		return 0;
	if(jitcachematch(in, kind, mode, off)){
		*reload = *in;
		e->features |= JitReuse;
	}else if(kind == JitCacheReal)
		jitxmem(e, base, off, 0x10);
	else
		jitgmem(e, base, off, 0x8b);
	return 1;
}

/* Full-width scalar branches use CMP r64,m64/imm32; reuse a preceding
 * integer result on either side by reversing the signed condition. */
static int
jitfastintbranch(Inst *i, JitEmit *e, JitCache *in, JitCache *reload)
{
	int cc, lm, rm, base, n;
	intptr lo, ro;

	if(UDST(i->add) != AIMM)
		return 0;
	switch(i->op){
	case IBEQW: case IBEQL: cc = 4; break;
	case IBNEW: case IBNEL: cc = 5; break;
	case IBLTW: case IBLTL: cc = 12; break;
	case IBLEW: case IBLEL: cc = 14; break;
	case IBGTW: case IBGTL: cc = 15; break;
	case IBGEW: case IBGEL: cc = 13; break;
	default: return 0;
	}
	lm = USRC(i->add); lo = i->s.imm;
	switch(i->add & ARM){
	case AXINF: rm = AFP; ro = i->reg; break;
	case AXINM: rm = AMP; ro = i->reg; break;
	case AXIMM: rm = AIMM; ro = (short)i->reg; break;
	default: return 0;
	}
	if(jitcachematch(in, JitCacheInt, rm, ro) &&
	   !jitcachematch(in, JitCacheInt, lm, lo)){
		int m = lm; intptr o = lo;
		lm = rm; lo = ro; rm = m; ro = o;
		if(cc >= 12) cc ^= 3;
	}
	if(!jitfastload(e, JitCacheInt, lm, lo, in, reload))
		return 0;
	if(rm != AIMM){
		base = jitbase(e, rm, ro, 8, 0);
		if(base < 0)
			return 0;
		jitgmem(e, base, ro, 0x3b);
		e->features |= JitMemOperands;
	}else if(ro >= -2147483647LL-1 && ro <= 2147483647LL){
		n = ro >= -128 && ro <= 127 ? 1 : 4;
		jb(e, 0x48); jb(e, n == 1 ? 0x83 : 0x81);
		jb(e, 0xf8); jimm(e, ro, n);
	}else{
		jitload(e, rm, ro, 8, J8);
		jreg(e, 0x39, Jax, J8);
	}
	jb(e, 0x0f); jb(e, 0x90|cc); jb(e, 0xc0);
	jb(e, 0x0f); jb(e, 0xb6); jb(e, 0xc0);
	e->kind = JitBranch;
	e->features |= JitBranches;
	return e->n;
}

/* Direct ordered/unordered real comparisons with SSE memory operands.
 * Operand ordering matches jitbranch, including swapped less relations.
 * If the right operand is already in XMM0, load the left into XMM1. */
static int
jitfastbranch(Inst *i, JitEmit *e, JitCache *in, JitCache *reload)
{
	int cc, swap, lm, rm, lb, rb, op;
	intptr lo, ro;

	if(UDST(i->add) != AIMM)
		return 0;
	swap = 0;
	switch(i->op){
	case IBEQF: cc = 4; break;
	case IBNEF: cc = 5; break;
	case IBLTF: cc = 7; swap = 1; break;
	case IBLEF: cc = 3; swap = 1; break;
	case IBGTF: cc = 7; break;
	case IBGEF: cc = 3; break;
	default: return 0;
	}
	lm = USRC(i->add); lo = i->s.imm;
	switch(i->add & ARM){
	case AXINF: rm = AFP; break;
	case AXINM: rm = AMP; break;
	default: return 0;
	}
	ro = i->reg;
	if(swap){
		int m = lm; intptr o = lo;
		lm = rm; lo = ro; rm = m; ro = o;
	}
	lb = jitbase(e, lm, lo, 8, 0);
	rb = jitbase(e, rm, ro, 8, 0);
	if(lb < 0 || rb < 0)
		return 0;
	jitfpc(e, i);
	op = cc == 4 || cc == 5 ? 0x2e : 0x2f;
	if(jitcachematch(in, JitCacheReal, rm, ro)){
		*reload = *in;
		e->features |= JitReuse;
		jitxmemreg(e, lb, lo, 0xf2, 0x10, 1);
		jb(e, 0x66); jb(e, 0x0f); jb(e, op); jb(e, 0xc8);
	}else{
		if(!jitfastload(e, JitCacheReal, lm, lo, in, reload))
			return 0;
		jitxmemreg(e, rb, ro, 0x66, op, 0);
		e->features |= JitMemOperands;
	}
	jb(e, 0x0f); jb(e, 0x90|cc); jb(e, 0xc0);
	if(cc == 4 || cc == 5){
		jb(e, 0x41); jb(e, 0x0f); jb(e, cc == 4 ? 0x9b : 0x9a); jb(e, 0xc0);
		jb(e, 0x44); jb(e, cc == 4 ? 0x20 : 0x08); jb(e, 0xc0);
	}
	jb(e, 0x0f); jb(e, 0xb6); jb(e, 0xc0);
	e->kind = JitBranch;
	e->features |= JitBranches|JitReals;
	return e->n;
}

/* Only direct full-width operations qualify. The ordinary encoder remains
 * the reference path for guarded operations, narrow values and conversions.
 * For binary instructions load the middle first (or retain it), then use a
 * direct memory or sign-extended immediate source. Neither direct operand
 * has side effects. Alias cases are safe since stores occur last. */
static int
jitfast(Inst *i, JitEmit *e, JitCache *in, JitCache *out, JitCache *reload)
{
	int kind, op, group, unary, sm, mm, dm, db, sb, v;
	intptr so, mo;

	memset(e, 0, sizeof *e);
	memset(out, 0, sizeof *out);
	memset(reload, 0, sizeof *reload);
	if(jitfastbranch(i, e, in, reload))
		return e->n;
	memset(e, 0, sizeof *e);
	memset(reload, 0, sizeof *reload);
	if(jitfastintbranch(i, e, in, reload))
		return e->n;
	memset(e, 0, sizeof *e);
	memset(reload, 0, sizeof *reload);
	kind = JitCacheInt;
	group = -1;
	unary = 0;
	switch(i->op){
	case IMOVW: case IMOVL: case ICVTLW: case ICVTWL:
		unary = 1; op = 0; break;
	case IMOVF: kind = JitCacheReal; unary = 1; op = 0; break;
	case IADDW: case IADDL: op = 0x03; group = 0; break;
	case ISUBW: case ISUBL: op = 0x2b; group = 5; break;
	case IMULW: case IMULL: op = 0x0faf; break;
	case IANDW: case IANDL: op = 0x23; group = 4; break;
	case IORW: case IORL: op = 0x0b; group = 1; break;
	case IXORW: case IXORL: op = 0x33; group = 6; break;
	case IADDF: kind = JitCacheReal; op = 0x58; break;
	case ISUBF: kind = JitCacheReal; op = 0x5c; break;
	case IMULF: kind = JitCacheReal; op = 0x59; break;
	case IDIVF: kind = JitCacheReal; op = 0x5e; break;
	default: return 0;
	}
	sm = USRC(i->add);
	dm = UDST(i->add);
	so = i->s.imm;
	db = jitbase(e, dm, i->d.imm, 8, 1);
	if(db < 0 || (sm != AIMM && sm != AFP && sm != AMP))
		return 0;
	if(unary){
		if(!jitfastload(e, kind, sm, so, in, reload))
			return 0;
	}else{
		switch(i->add & ARM){
		case AXNON: mm = dm; mo = i->d.imm; break;
		case AXIMM: mm = AIMM; mo = (short)i->reg; break;
		case AXINF: mm = AFP; mo = i->reg; break;
		case AXINM: mm = AMP; mo = i->reg; break;
		default: return 0;
		}
		if(!jitfastload(e, kind, mm, mo, in, reload))
			return 0;
		if(kind == JitCacheReal)
			jitfpc(e, i);
		if(sm != AIMM){
			sb = jitbase(e, sm, so, 8, 0);
			if(sb < 0)
				return 0;
			if(kind == JitCacheReal)
				jitxmem(e, sb, so, op);
			else
				jitgmem(e, sb, so, op);
			e->features |= JitMemOperands;
		}else if(kind == JitCacheReal){
			jitload(e, sm, so, 8, J8);
			jmovx(e, 1, J8, 1);
			jb(e, 0xf2); jb(e, 0x0f); jb(e, op); jb(e, 0xc1);
		}else if(so >= -2147483647LL-1 && so <= 2147483647LL){
			v = so >= -128 && so <= 127 ? 1 : 4;
			jb(e, 0x48);
			jb(e, group < 0 ? (v == 1 ? 0x6b : 0x69) : (v == 1 ? 0x83 : 0x81));
			jb(e, 0xc0 | (group < 0 ? 0 : group<<3));
			jimm(e, so, v);
		}else{
			jitload(e, sm, so, 8, J8);
			/* Same register-destination opcode as the memory form. */
			jb(e, 0x49);
			if(op > 255) jb(e, op>>8);
			jb(e, op); jb(e, 0xc0);
		}
	}
	e->storelen = e->n;
	if(kind == JitCacheReal){
		jitxmem(e, db, i->d.imm, 0x11);
		/* MOVF is only a bit copy, but arithmetic needs the PC above. */
		if(!unary)
			e->features |= JitReals;
	}else
		jitgmem(e, db, i->d.imm, 0x89);
	e->storelen = e->n-e->storelen;
	out->kind = kind;
	out->mode = dm;
	out->off = i->d.imm;
	return e->n;
}

/* Independently callable suffix: reload the only live cached value from
 * its validated direct slot, then jump back to the shared instruction.
 * delta is the body entry offset relative to the start of this stub. */
static void
jitcachestub(JitEmit *e, JitCache *c, intptr delta)
{
	int base = c->mode == AFP ? Jcx : Jdx;

	memset(e, 0, sizeof *e);
	jb(e, 0xf3); jb(e, 0x0f); jb(e, 0x1e); jb(e, 0xfa);
	if(c->kind == JitCacheReal)
		jitxmem(e, base, c->off, 0x10);
	else
		jitgmem(e, base, c->off, 0x8b);
	jb(e, 0xe9);
	jimm(e, delta-e->n-4, 4);
}

/* A previous write can be skipped only when this direct, nontrapping
 * integer op consumes it from RAX and overwrites exactly the same slot.
 * Reject a separate memory source alias. No FP/guard/branch can cross
 * this pair; suffix entry still obtains the original value from memory. */
static int
jitcanomit(Inst *i, JitCache *reload, JitCache *out)
{
	if(reload->kind != JitCacheInt ||
	   !jitcachematch(out, JitCacheInt, reload->mode, reload->off))
		return 0;
	switch(i->op){
	case IMOVW: case IMOVL: case ICVTLW: case ICVTWL:
		return 1; /* sole source was cached */
	default:
		return USRC(i->add) != reload->mode || i->s.imm != reload->off;
	}
}
