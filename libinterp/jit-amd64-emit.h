/*
 * Microsoft x64 leaf-block encoder.
 * RCX = Dis frame, RDX = module data. RAX, R8, R9, R10 and R11
 * are volatile scratch; no calls, stack use or nonvolatile registers.
 * Keep both argument registers live across every linear instruction.
 */
enum { JitMaxBytes = 96, JitBlockMax = 16 };
enum { JitLinear, JitBranch, JitGuard, JitSingle };
enum { JitBranches = 1, JitShifts = 2, JitDivides = 4, JitReals = 8 };
typedef struct JitEmit JitEmit;
struct JitEmit {
	uchar w[JitMaxBytes];
	int n, kind, features;
	uint fp, mp;
};

enum { Jax = 0, Jcx = 1, Jdx = 2, J8 = 8, J9 = 9, J11 = 11 };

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
	if(store && size == 2)
		jb(e, 0x66);
	jb(e, (size == 8 ? 0x48 : 0x40) | ((reg>>3)<<2));
	if(!store && size <= 2){
		jb(e, 0x0f);
		jb(e, size == 1 ? 0xb6 : 0xb7);
	}else
		jb(e, store ? (size == 1 ? 0x88 : 0x89) : 0x8b);
	jb(e, 0x80 | ((reg&7)<<3) | base);
	jimm(e, off, 4);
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
jitmiddle(Inst *i, JitEmit *e, int size, int branch)
{
	int mode;
	intptr off;
	switch(i->add & ARM){
	case AXNON:
		if(branch) return 0;
		mode = UDST(i->add); off = i->d.imm; break;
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

static int
jitbranch(Inst *i, JitEmit *e)
{
	int size, cc;
	if(UDST(i->add) != AIMM)
		return 0;
	size = 8;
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
	default: return 0;
	}
	if(!jitload(e, USRC(i->add), i->s.imm, size, J8) ||
	   !jitmiddle(i, e, size, 1))
		return 0;
	jreg(e, 0x39, J8, Jax); /* cmp source, middle */
	jb(e, 0x0f); jb(e, 0x90|cc); jb(e, 0xc0); /* setcc al */
	jb(e, 0x0f); jb(e, 0xb6); jb(e, 0xc0); /* movzx eax,al */
done:
	e->kind = JitBranch;
	e->features = JitBranches;
	return e->n;
}

/* Jcc skips the failure return. No guard can write a Dis destination. */
static void
jitguard(JitEmit *e, int cc)
{
	jb(e, 0x70|cc); jb(e, 3);
	jb(e, 0x31); jb(e, 0xc0); jb(e, 0xc3); /* xor eax,eax; ret */
}

static int
jitemit(Inst *i, JitEmit *e)
{
	int sz, dsz, msz, binary, shift, divide, rem, op;

	memset(e, 0, sizeof(*e));
	if(jitbranch(i, e))
		return e->n;
	memset(e, 0, sizeof(*e));
	sz = dsz = 8;
	binary = 1;
	shift = divide = rem = op = 0;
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
	/* Real arithmetic and conversions use the interpreter's FP environment.
	 * Raw real moves are safe. Indirect/pointer/GC operations are also Dis. */
	default: return 0;
	}
	msz = shift ? dsz : sz;
	if(!jitload(e, USRC(i->add), i->s.imm, sz, binary ? J8 : Jax))
		return 0;
	if(binary && !jitmiddle(i, e, msz, 0))
		return 0;
	if(i->op == ICVTSW){
		jb(e, 0x48); jb(e, 0x0f); jb(e, 0xbf); jb(e, 0xc0); /* movsx rax,ax */
	}else if(shift){
		e->kind = JitGuard;
		e->features = JitShifts;
		jb(e, 0x49); jb(e, 0x83); jb(e, 0xf8); jb(e, dsz == 1 ? 32 : 64);
		jitguard(e, 2); /* unsigned count < width */
		jreg(e, 0x89, J11, Jcx);
		jreg(e, 0x89, Jcx, J8);
		jb(e, 0x48); jb(e, 0xd3); jb(e, 0xc0 | (shift<<3));
		jreg(e, 0x89, Jcx, J11);
	}else if(divide){
		e->kind = JitGuard;
		e->features = JitDivides;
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
	if(!jitmem(e, UDST(i->add), i->d.imm, dsz, Jax, 1))
		return 0;
	if(e->kind == JitGuard)
		jittrue(e);
	return e->n;
}
