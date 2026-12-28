implement JitTransferLinkProbe;
include "sys.m";
JitTransferLinkProbe: module { init: fn(); };

# A void recursive function returns through scalar module-data suffixes,
# without the potentially trapping indirect stores used for result slots.
total: int;
walk(n: int)
{
	if(n == 0){
		total++;
		return;
	}
	walk(n-1);
	total += n;
}

init()
{
	sys := load Sys Sys->PATH;
	for(i := 0; i < 10; i++){
		total = 0;
		walk(128);
		walk(4);
		if(total != 8268)
			raise "fail: transfer successor";
	}
	sys->print("HOSTED64-JIT-TRANSFERLINK PASS\n");
}
