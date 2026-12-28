implement CallBench;
include "sys.m";
include "jit-mframe-target.m";
CallBench: module { init: fn(); };
N: con 500000;
Repeats: con 1;
# Local calls may complete within one Windows GetTickCount tick.
Localrepeats: con 10*Repeats;
sys: Sys;

step(x: int): int
{
	return (x+3)&16rffff;
}

local(n: int): int
{
	x := 0;
	for(i := 0; i < n; i++)
		x = step(x);
	return x;
}

remote(target: JitMframeTarget, n: int): int
{
	base := target->bump(0);
	x := base;
	for(i := 0; i < n; i++)
		x = target->bump(1);
	return x-base;
}

init()
{
	sys = load Sys Sys->PATH;
	target := load JitMframeTarget JitMframeTarget->PATH;
	if(target == nil)
		raise "fail: load benchmark target";
	local(10000);
	remote(target, 10000);
	t := sys->millisec();
	x := 0;
	for(k := 0; k < Localrepeats; k++){
		x = local(N);
		if(x != 58208)
			raise "fail: local call checksum";
	}
	sys->print("BENCH localcall %d %d\n", sys->millisec()-t, x);
	t = sys->millisec();
	for(k = 0; k < Repeats; k++){
		x = remote(target, N);
		if(x != N)
			raise "fail: module call checksum";
	}
	sys->print("BENCH modulecall %d %d\n", sys->millisec()-t, x);
}
