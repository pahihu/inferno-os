/*
 * Microsoft x64 leaf-block encoder.
 * RCX = Dis frame, RDX = module data. RAX, R8, R9, R10 and R11
 * are volatile scratch; no calls, stack use or nonvolatile registers.
 * R9 is the fourth ABI argument, a pointer to R.PC. Linear instructions
 * preserve it so each direct SSE2 operation can publish its precise Dis PC
 * before executing. Guarded instructions also preserve R9.
 * Keep both frame/module argument registers live across each instruction.
 */
enum { JitMaxBytes = 512, JitBlockMax = 16 };
enum { JitLinear, JitBranch, JitGuard, JitSingle };
enum { JitGuardFailed = 2 };
enum { JitBranches = 1, JitShifts = 2, JitDivides = 4, JitReals = 8, JitArrays = 16, JitIndirect = 32 };
typedef struct JitEmit JitEmit;
struct JitEmit {
	uchar w[JitMaxBytes];
	int n, kind, features;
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
jitmem(JitEmit *e, int mode, intptr off, int size, int reg, int store)
{
	int base;
	uint end;

	if(mode != AFP && mode != AMP)
		return 0;
	if(off < 0 || off % size || (uintptr)off / size > 4095 ||
	   (store && mode == AFP && off < sizeof(Frame)))
		return 0;
	end = off + size;
	if(mode == AFP){
		base = Jcx;
		if(e->fp < end) e->fp = end;
	}else{
		base = Jdx;
		if(e->mp < end) e->mp = end;
	}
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
 * Entry into any suffix of a block receives the same R.PC pointer.
 */
static void
jitfpc(JitEmit *e, Inst *i)
{
	jb(e, 0x49); jb(e, 0xbb); jimm(e, (uintptr)(i+1), 8);
	jrawmem(e, J9, 0, sizeof(Inst*), J11, 1);
}

static void jmovx(JitEmit*, int, int, int);

static int
jitbranch(Inst *i, JitEmit *e)
{
	int size, cc, real, swap;
	if(UDST(i->add) != AIMM || (USRC(i->add) & AIND))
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
	if(!jitload(e, USRC(i->add), i->s.imm, size, J8) ||
	   !jitmiddle(i, e, size, 1))
		return 0;
	if(real){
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
	/* Managed pointer operations and other complex instructions stay Dis. */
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
jitemit(Inst *i, JitEmit *e)
{
	JitEmit pc;

	if(!jitemitbody(i, e))
		return 0;
	if(e->kind == JitGuard){
		memset(&pc, 0, sizeof pc);
		jitfpc(&pc, i);
		if(e->n+pc.n > sizeof e->w)
			return 0;
		memmove(e->w+pc.n, e->w, e->n);
		memmove(e->w, pc.w, pc.n);
		e->n += pc.n;
	}
	return e->n;
}
