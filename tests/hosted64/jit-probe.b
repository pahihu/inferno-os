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

# Exercise branches in both directions, including loop backedges and
# signed/unsigned conditions; inputs are not compile-time constants.
branches(v: int, b: byte, l: big): int
{
	r := 0;
	for(i := -v; i < v; i++){
		if(i < 0) r += 1;
		else if(i == 0) r += 10;
		else r += 2;
	}
	if(b > byte 127 && b >= byte 200 && b != byte 255)
		r += 100;
	if(l < big 0 && l <= big 0 && l != big 0)
		r += 1000;
	return r;
}

shifts(v, n: int, b: byte, l: big): int
{
	if((v << n) != 232 || (v >> n) != 3)
		return 0;
	if(((-v) >> n) != -4)
		return 0;
	if((b << n) != byte 64 || (b >> n) != byte 25)
		return 0;
	if((l << n) != big 8796093022208 || (l >> n) != big 137438953472)
		return 0;
	return 1;
}

quotients(v, d: int, b: byte, l: big): int
{
	if(v/d != -4 || v%d != 1 || (-v)/d != 4 || (-v)%d != -1)
		return 0;
	if(b / byte 7 != byte 28 || b % byte 7 != byte 4)
		return 0;
	if(l / big d != big -157073089682 || l % big d != big 2)
		return 0;
	return 1;
}

reals(a, b: real, n: int, l: big): int
{
	x := ((a+b)*b-a)/b;
	if(x != 3.0 || -a >= 0.0 || x <= a || a > b)
		return 0;
	if(real n != 29.0 || real l != 1099511627776.0)
		return 0;
	return 1;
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
	if(branches(v, byte 200, -(big v)) != 1195)
		raise "fail: branch conditions";
	if(!shifts(v, int "3", byte 200, big 1 << 40))
		raise "fail: shifts";
	if(!quotients(v, int "-7", byte 200, big 1 << 40))
		raise "fail: division";
	if(!reals(real "2.0", real "2.0", v, big 1 << 40))
		raise "fail: real arithmetic";
	sys->print("HOSTED64-ARM64-JIT PASS\n");
}
