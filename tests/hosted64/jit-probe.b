implement Arm64JitProbe;
include "sys.m";
Arm64JitProbe: module { init: fn(); };

# Operands cross frames and module data, with both byte and LP64 operations.
global: int = 17;

arithmetic(v: int): int
{
	r := global;
	for(i := 0; i < 10; i++){
		r = (r + v) * 3;
		r = (r ^ 4) - 7;
		r = (r & 16rffff) | 16r10000;
	}
	return r;
}

bigcalc(v: big): big
{
	return (v + big 17) * big 3 - big 5;
}

bytecalc(v: byte): byte
{
	return (v + byte 250) ^ byte 7;
}

init()
{
	sys := load Sys Sys->PATH;
	v := int "29";
	if(arithmetic(v) != 82465)
		raise "fail: word arithmetic";
	if(bigcalc(big 1 << 40) != big 3298534883374)
		raise "fail: big arithmetic";
	if(bytecalc(byte v) != byte 16)
		raise "fail: byte arithmetic";
	sys->print("HOSTED64-ARM64-JIT PASS\n");
}
