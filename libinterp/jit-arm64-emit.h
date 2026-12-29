/*
 * Conservative AArch64 leaf-block encoder.
 * x0 = Dis frame, x1 = module data; x2/x3 are caller-saved scratch.
 * No generated code calls C or modifies the VM registers or pointer maps.
 */
enum { JitMaxWords = 24, JitBlockMax = HostJitBlockMax };
enum { JitLinear, JitBranch, JitGuard, JitSingle };
enum { JitBranches = 1, JitShifts = 2, JitDivides = 4, JitReals = 8 };
typedef struct JitEmit JitEmit;
struct JitEmit {
	uint w[JitMaxWords];
	int n;
	int kind, features;
	uint fp, mp;  /* exclusive upper bounds of direct accesses */
};

static int
jitmem(JitEmit *e, int mode, intptr off, int size, int reg, int store)
{
	uint r, end, op;

	if(mode != AFP && mode != AMP)
		return 0;
	if(off < 0 || off % size || (uintptr)off / size > 4095 ||
	   (store && mode == AFP && off < sizeof(Frame)))
		return 0;
	end = off + size;
	if(mode == AFP){
		r = 0;
		if(e->fp < end)
			e->fp = end;
	}else{
		r = 1;
		if(e->mp < end)
			e->mp = end;
	}
	if(size == 8)
		op = store ? 0xf9000000U : 0xf9400000U;
	else if(size == 4)
		op = store ? 0xb9000000U : 0xb9400000U;
	else if(size == 2)
		op = store ? 0x79000000U : 0x79400000U;
	else
		op = store ? 0x39000000U : 0x39400000U;
	e->w[e->n++] = op | ((uint)(off/size)<<10) | (r<<5) | reg;
	return 1;
}

static void
jitimm(JitEmit *e, uintptr value, int size, int r)
{
	uint j;
	if(size == 1)
		value &= 255;
	else if(size == 4)
		value &= 0xffffffffU;
	else if(size == 2)
		value &= 65535;
	e->w[e->n++] = 0xd2800000U | ((value & 65535)<<5) | r;
	for(j = 1; j < 4; j++)
		if((value>>(j*16)) & 65535)
			e->w[e->n++] = 0xf2800000U | (j<<21) |
				(((value>>(j*16)) & 65535)<<5) | r;
}

static int
jitload(JitEmit *e, int mode, intptr off, int size, int r)
{
	if(mode == AIMM){
		jitimm(e, off, size, r);
		return 1;
	}
	return jitmem(e, mode, off, size, r, 0);
}

/* Decode the middle operand exactly as dec.c does. */
static int
jitmiddle(Inst *i, JitEmit *e, int size, int branch)
{
	int mode;
	intptr off;
	switch(i->add & ARM){
	case AXNON:
		if(branch) return 0; /* destination is already the jump target */
		mode = UDST(i->add); off = i->d.imm; break;
	case AXIMM: mode = AIMM; off = (short)i->reg; break;
	case AXINF: mode = AFP; off = i->reg; break;
	case AXINM: mode = AMP; off = i->reg; break;
	default: return 0;
	}
	return jitload(e, mode, off, size, 3);
}

/* x2 = source, x3 = middle. Integer/real compare uses source vs middle. */
static int
jitbranch(Inst *i, JitEmit *e)
{
	int size, cond, real;
	if(UDST(i->add) != AIMM)
		return 0;
	size = 8;
	real = 0;
	switch(i->op){
	case IJMP:
		e->w[e->n++] = 0xd2800020U; /* mov x0,#1 */
		goto done;
	case IBEQB: size = 1; /* fall through */
	case IBEQW: case IBEQL: cond = 0; break;
	case IBNEB: size = 1; /* fall through */
	case IBNEW: case IBNEL: cond = 1; break;
	case IBLTB: size = 1; cond = 3; break;
	case IBLEB: size = 1; cond = 9; break;
	case IBGTB: size = 1; cond = 8; break;
	case IBGEB: size = 1; cond = 2; break;
	case IBLTW: case IBLTL: cond = 11; break;
	case IBLEW: case IBLEL: cond = 13; break;
	case IBGTW: case IBGTL: cond = 12; break;
	case IBGEW: case IBGEL: cond = 10; break;
	/* Ordered FP comparisons: NaN sets NZCV=0011. */
	case IBEQF: real = 1; cond = 0; break;
	case IBNEF: real = 1; cond = 1; break;
	case IBLTF: real = 1; cond = 4; break;
	case IBLEF: real = 1; cond = 9; break;
	case IBGTF: real = 1; cond = 12; break;
	case IBGEF: real = 1; cond = 10; break;
	default: return 0;
	}
	if(!jitload(e, USRC(i->add), i->s.imm, size, 2) ||
	   !jitmiddle(i, e, size, 1))
		return 0;
	if(real){
		e->w[e->n++] = 0x9e670040U; /* fmov d0,x2 */
		e->w[e->n++] = 0x9e670061U; /* fmov d1,x3 */
		e->w[e->n++] = 0x1e612000U; /* fcmp d0,d1 */
		e->features |= JitReals;
	}else
		e->w[e->n++] = 0xeb03005fU; /* cmp x2,x3 */
	e->w[e->n++] = 0x9a9f07e0U | ((cond^1)<<12); /* cset x0,cond */
done:
	e->kind = JitBranch;
	e->features |= JitBranches;
	return e->n;
}

/* Return zero without modifying the destination if a guard fails. */
static void
jitguard(JitEmit *e, uint branch)
{
	e->w[e->n++] = branch;       /* branch over the failure return */
	e->w[e->n++] = 0xd2800000U;  /* mov x0,#0 */
	e->w[e->n++] = 0xd65f03c0U;  /* ret */
}

/* Emit one instruction, or return 0 for an interpreter boundary. */
static int
jitemit(Inst *i, JitEmit *e)
{
	int sz, dsz, msz, binary, shift, divide, rem, real, signeddiv;
	uint op;

	memset(e, 0, sizeof(*e));
	if(jitbranch(i, e))
		return e->n;
	memset(e, 0, sizeof(*e));
	sz = dsz = msz = 8;
	binary = 1;
	shift = divide = rem = real = 0;
	signeddiv = 1;
	op = 0;
	switch(i->op){
	case IMOVB: sz = dsz = 1; /* fall through */
	case IMOVW: case IMOVL: case IMOVF:
	case ICVTLW: case ICVTWL:
		binary = 0; break;
	case ICVTBW: sz = 1; binary = 0; break;
	case ICVTWB: dsz = 1; binary = 0; break;
	case ICVTWS: dsz = 2; binary = 0; break;
	case ICVTSW: sz = 2; binary = 0; op = 0x93403c42U; break; /* sxth x2,w2 */
	case IADDB: sz = dsz = 1; /* fall through */
	case IADDW: case IADDL: op = 0x8b020062U; break;
	case ISUBB: sz = dsz = 1; /* fall through */
	case ISUBW: case ISUBL: op = 0xcb020062U; break;
	case IMULB: sz = dsz = 1; /* fall through */
	case IMULW: case IMULL: op = 0x9b027c62U; break;
	case IANDB: sz = dsz = 1; /* fall through */
	case IANDW: case IANDL: op = 0x8a020062U; break;
	case IORB: sz = dsz = 1; /* fall through */
	case IORW: case IORL: op = 0xaa020062U; break;
	case IXORB: sz = dsz = 1; /* fall through */
	case IXORW: case IXORL: op = 0xca020062U; break;
	case ISHLB: dsz = 1; /* fall through */
	case ISHLW: case ISHLL: shift = 1; op = 0x9ac22062U; break;
	case ISHRB: dsz = 1; shift = 1; op = 0x9ac22462U; break;
	case ISHRW: case ISHRL: shift = 1; op = 0x9ac22862U; break;
	case ILSRW: case ILSRL: shift = 1; op = 0x9ac22462U; break;
	case IMODB: rem = 1; /* fall through */
	case IDIVB: sz = dsz = 1; divide = 1; signeddiv = 0; break;
	case IMODW: case IMODL: rem = 1; /* fall through */
	case IDIVW: case IDIVL: divide = 1; break;
	case IADDF: real = 1; op = 0x1e602820U; break;
	case ISUBF: real = 1; op = 0x1e603820U; break;
	case IMULF: real = 1; op = 0x1e600820U; break;
	case IDIVF: real = 1; op = 0x1e601820U; break;
	case ICVTRF: sz = 4; real = 3; binary = 0; op = 0x1e22c000U; break;
	case ICVTFR: dsz = 4; real = 1; binary = 0; op = 0x1e624000U; break;
	case INEGF: real = 1; binary = 0; op = 0x1e614000U; break;
	case ICVTWF: case ICVTLF: real = 2; binary = 0; op = 0x9e620040U; break;
	default: return 0;
	}
	msz = shift ? dsz : sz;
	if(!jitload(e, USRC(i->add), i->s.imm, sz, 2))
		return 0;
	if(binary && !jitmiddle(i, e, msz, 0))
		return 0;
	if(shift){
		e->kind = JitGuard;
		e->features = JitShifts;
		/* Reject counts outside C's promoted operand width. */
		e->w[e->n++] = 0xf100005fU | ((dsz == 1 ? 32 : 64)<<10);
		jitguard(e, 0x54000063U); /* b.lo +12 */
	}else if(divide){
		e->kind = JitGuard;
		e->features = JitDivides;
		jitguard(e, 0xb5000062U); /* cbnz x2,+12 */
		if(signeddiv){
			/* Also defer signed -1 (including INT64_MIN/-1). */
			e->w[e->n++] = 0xb100045fU; /* cmn x2,#1 */
			jitguard(e, 0x54000061U); /* b.ne +12 */
		}
		op = (signeddiv ? 0x9ac20c60U : 0x9ac20860U) | (rem ? 4 : 2);
	}
	if(real){
		e->kind = JitSingle;
		e->features = JitReals;
		if(real == 1)
			e->w[e->n++] = 0x9e670040U;
		if(real == 3)
			e->w[e->n++] = 0x1e270040U; /* fmov s0,w2 */
		if(binary)
			e->w[e->n++] = 0x9e670061U;
		e->w[e->n++] = op;
		e->w[e->n++] = dsz == 4 ? 0x1e260002U : 0x9e660002U;
	}else if(op)
		e->w[e->n++] = op;
	if(rem)
		e->w[e->n++] = 0x9b028c82U; /* msub x2,x4,x2,x3 */
	if(!jitmem(e, UDST(i->add), i->d.imm, dsz, 2, 1))
		return 0;
	if(e->kind == JitGuard)
		e->w[e->n++] = 0xd2800020U; /* successful guard */
	return e->n;
}
