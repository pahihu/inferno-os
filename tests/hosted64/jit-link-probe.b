implement JitLinkProbe;
include "sys.m";
JitLinkProbe: module { init: fn(); };

# Branches, fallthroughs, local scalar calls and cached suffix entries.
calc(n: int): int
{
	v := 0;
	for(i := 0; i < n; i++){
		if(i < n/2)
			v += i;
		else
			v += i*2;
	}
	return v;
}

init()
{
	sys := load Sys Sys->PATH;
	for(i := 0; i < 20; i++){
		if(calc(100) != 8675 || calc(4) != 11)
			raise "fail: successor link";
	}
	sys->print("HOSTED64-JIT-LINK PASS\n");
}
