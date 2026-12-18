/*
 * Conservative AArch64 leaf-block encoder.
 * x0 = Dis frame, x1 = module data; x2/x3 are caller-saved scratch.
 * No generated code calls C or modifies the VM registers or pointer maps.
 */
enum { JitMaxWords = 12, JitBlockMax = 16 };
typedef struct JitEmit JitEmit;
struct JitEmit {
	uint w[JitMaxWords];
	int n;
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

/* Emit one instruction, or return 0 for an interpreter boundary. */
static int
jitemit(Inst *i, JitEmit *e)
{
	int sz, dsz, sm, mm, binary;
	intptr middle;
	uint op;

	memset(e, 0, sizeof(*e));
	sz = dsz = 8;
	binary = 1;
	op = 0;
	switch(i->op){
	case IMOVB: sz = dsz = 1; /* fall through */
	case IMOVW: case IMOVL:
		binary = 0; break;
	case ICVTBW: sz = 1; binary = 0; break;
	case ICVTWB: dsz = 1; binary = 0; break;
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
	default: return 0;
	}
	/* Branches, indirect accesses, GC operations and trapping ops stay in Dis. */
	sm = USRC(i->add);
	if(!jitload(e, sm, i->s.imm, sz, 2))
		return 0;
	if(binary){
		switch(i->add & ARM){
		case AXNON: mm = UDST(i->add); middle = i->d.imm; break;
		case AXIMM: mm = AIMM; middle = (short)i->reg; break;
		case AXINF: mm = AFP; middle = i->reg; break;
		case AXINM: mm = AMP; middle = i->reg; break;
		default: return 0;
		}
		if(!jitload(e, mm, middle, sz, 3))
			return 0;
		e->w[e->n++] = op;
	}
	if(!jitmem(e, UDST(i->add), i->d.imm, dsz, 2, 1))
		return 0;
	return e->n;
}
