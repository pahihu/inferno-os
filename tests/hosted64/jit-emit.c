/* Host-independent encoder check: known A64 words and unsupported forms. */
#include <stdio.h>
#include "lib9.h"
#include "isa.h"
#include "interp.h"
#include "jit-arm64-emit.h"

static int fails;
static void
check(int ok, char *what)
{
	if(!ok){
		fprintf(stderr, "JIT encoder: %s\n", what);
		fails++;
	}
}

int
main(void)
{
	Inst i;
	JitEmit e;
	uint arith[] = { IADDW, ISUBW, IMULW, IANDW, IORW, IXORW };
	uint encoding[] = { 0x8b020062U, 0xcb020062U, 0x9b027c62U,
		0x8a020062U, 0xaa020062U, 0xca020062U };
	int k;

	memset(&i, 0, sizeof i);
	i.op = IMOVW;
	i.add = SRC(AIMM)|DST(AFP);
	i.s.imm = -1;
	i.d.ind = 64;
	check(jitemit(&i, &e) == 5 && e.fp == 72 && e.mp == 0,
		"signed LP64 immediate and frame bound");
	check(e.w[0] == 0xd29fffe2U && e.w[1] == 0xf2bfffe2U &&
		e.w[2] == 0xf2dfffe2U && e.w[3] == 0xf2ffffe2U &&
		e.w[4] == 0xf9002002U, "mov -1; str x2,[x0,#64]");

	i.s.imm = 0x123456789abcdef0UL;
	check(jitemit(&i, &e) == 5 && e.w[0] == 0xd29bde02U &&
		e.w[1] == 0xf2b35782U && e.w[2] == 0xf2cacf02U &&
		e.w[3] == 0xf2e24682U, "four halfwords of a 64-bit constant");

	i.add = SRC(AMP)|DST(AFP)|AXINF;
	i.s.ind = 16;
	i.d.ind = 64;
	i.reg = 72;
	for(k = 0; k < nelem(arith); k++){
		i.op = arith[k];
		check(jitemit(&i, &e) == 4 && e.fp == 80 && e.mp == 24,
			"three-operand direct arithmetic bounds");
		check(e.w[0] == 0xf9400822U && e.w[1] == 0xf9402403U &&
			e.w[2] == encoding[k] && e.w[3] == 0xf9002002U,
			"three-operand direct A64 encoding");
	}

	i.op = IADDB;
	i.add = SRC(AIMM)|DST(AMP)|AXNON;
	i.s.imm = 257;
	i.d.ind = 3;
	check(jitemit(&i, &e) == 4 && e.fp == 0 && e.mp == 4 &&
		e.w[0] == 0xd2800022U && e.w[1] == 0x39400c23U &&
		e.w[2] == encoding[0] && e.w[3] == 0x39000c22U,
		"byte truncation and two-operand module access");
	i.op = IDIVB;
	check(jitemit(&i, &e) && e.kind == JitGuard,
		"division uses standalone guard");
	check(e.w[2] == 0xb5000062U && e.w[3] == 0xd2800000U &&
		e.w[4] == 0xd65f03c0U, "zero divisor returns to Dis");
	i.op = ISHLB;
	check(jitemit(&i, &e) && e.kind == JitGuard &&
		e.w[1] == 0x39400c23U && e.w[2] == 0xf100805fU,
		"byte shift count is a word, not a byte");
	i.op = IBEQW;
	i.add = SRC(AMP)|DST(AIMM)|AXINF;
	i.s.ind = 16;
	i.reg = 72;
	check(jitemit(&i, &e) == 4 && e.kind == JitBranch &&
		e.w[2] == 0xeb03005fU && e.w[3] == 0x9a9f17e0U,
		"branch returns comparison outcome");
	i.op = IBLEF;
	check(jitemit(&i, &e) == 6 && e.kind == JitBranch &&
		e.w[4] == 0x1e612000U && e.w[5] == 0x9a9f87e0U,
		"real less-or-equal is false for unordered operands");
	i.op = IJMP;
	i.add = SRC(AXXX)|DST(AIMM);
	check(jitemit(&i, &e) == 1 && e.kind == JitBranch &&
		e.w[0] == 0xd2800020U, "unconditional immediate jump");
	i.op = IADDF;
	i.add = SRC(AMP)|DST(AFP)|AXINF;
	i.d.ind = 64;
	check(jitemit(&i, &e) == 7 && e.kind == JitSingle &&
		e.w[4] == 0x1e602820U, "direct double addition");
	i.op = ICVTRF;
	check(jitemit(&i, &e) == 5 && e.kind == JitSingle &&
		e.w[0] == 0xb9401022U && e.w[2] == 0x1e22c000U,
		"single to double conversion");
	i.op = ICVTFR;
	check(jitemit(&i, &e) == 5 && e.kind == JitSingle &&
		e.w[2] == 0x1e624000U && e.w[4] == 0xb9004002U,
		"double to single conversion");

	i.op = IMOVP;
	check(!jitemit(&i, &e), "pointer ownership stays interpreted");
	i.op = IADDW;
	i.add = SRC(AIND|AFP)|DST(AFP);
	check(!jitemit(&i, &e), "indirect operand stays interpreted");
	i.op = IMOVW;
	i.add = SRC(AIMM)|DST(AFP);
	i.d.ind = 0;
	check(!jitemit(&i, &e), "frame header cannot be written");
	i.d.ind = 32768;
	check(!jitemit(&i, &e), "out-of-range scaled offset rejected");
	i.d.ind = 65;
	check(!jitemit(&i, &e), "unaligned word stays interpreted");

	if(fails)
		return 1;
	printf("HOSTED64-ARM64-ENCODER PASS\n");
	return 0;
}
