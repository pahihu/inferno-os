implement JitRetLinkProbe;
include "sys.m";
JitRetLinkProbe: module { init: fn(); };

# Repeated scalar returns to several independent call sites.
sum(n: int): int
{
	if(n == 0)
		return 0;
	v := sum(n-1);
	return v+n;
}

check(n: int): int
{
	a := sum(n);
	if(a < n)
		raise "fail: scalar return";
	b := sum(n+1);
	if(b <= a)
		raise "fail: second return";
	return a+b;
}

init()
{
	sys := load Sys Sys->PATH;
	for(i := 0; i < 10; i++){
		if(check(128) != 16641 || check(4) != 25)
			raise "fail: ret successor";
	}
	sys->print("HOSTED64-JIT-RET-LINK PASS\n");
}
