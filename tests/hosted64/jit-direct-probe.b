implement JitDirectProbe;
include "sys.m";
JitDirectProbe: module { init: fn(); };

# Scalar-only frame: ordinary returns can skip cleanup, but returns
# through stack extensions must still use the shared return routine.
sum(n: int): int
{
	if(n == 0)
		return 0;
	v := sum(n-1);
	return v+n;
}

init()
{
	sys := load Sys Sys->PATH;
	for(i := 0; i < 10; i++)
		if(sum(1024) != 524800 || sum(4) != 10)
			raise "fail: direct local call/return";
	sys->print("HOSTED64-JIT-DIRECT PASS\n");
}
