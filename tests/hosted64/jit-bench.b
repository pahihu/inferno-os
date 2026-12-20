# Steady-state workloads. Timing starts after module loading/compilation and
# the unmeasured warmup, so results do not include emu startup or Limbo.
implement Bench;
include "sys.m";
Bench: module { init: fn(); };
N: con 2000000;
Repeats: con 1;
sys: Sys;

scalar(n: int): int
{
	r := 17;
	for(i := 0; i < n; i++){
		r = ((r*3+i)^16r55aa)&16rffff;
		if(r&1)
			r = (r+7)&16rffff;
	}
	return r;
}

floating(n: int): int
{
	x := 0.0;
	for(i := 0; i < n; i++){
		x = (x+3.0)*2.0-1.0;
		if(x >= 4096.0)
			x -= 4096.0;
	}
	return int x;
}

mixed(n: int): int
{
	a := array[1024] of int;
	for(i := 0; i < len a; i++)
		a[i] = i;
	sum := 0;
	for(i = 0; i < n; i++){
		j := i&1023;
		v := (a[j]+i)&16rffff;
		a[j] = v;
		sum = (sum+v)&16rffffff;
	}
	return sum;
}

init()
{
	sys = load Sys Sys->PATH;
	scalar(10000);
	floating(10000);
	mixed(10000);
	t := sys->millisec();
	x := 0;
	for(k := 0; k < Repeats; k++){
		x = scalar(N);
		if(x != 46638) raise "fail: scalar checksum";
	}
	sys->print("BENCH scalar %d %d\n", sys->millisec()-t, x);
	t = sys->millisec();
	for(k = 0; k < Repeats; k++){
		x = floating(N);
		if(x != 4091) raise "fail: real checksum";
	}
	sys->print("BENCH real %d %d\n", sys->millisec()-t, x);
	t = sys->millisec();
	for(k = 0; k < Repeats; k++){
		x = mixed(N);
		if(x != 152384) raise "fail: mixed checksum";
	}
	sys->print("BENCH mixed %d %d\n", sys->millisec()-t, x);
}
