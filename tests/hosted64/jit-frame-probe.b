implement JitFrameProbe;
include "sys.m";
JitFrameProbe: module { init: fn(); };
Node: adt { n: int; };

# Direct local recursion exercises FRAME/CALL, stack extension and
# pointer-map initialization. Keep managed references across each call.
descend(n: int, keep: ref Node): int
{
	if(n == 0)
		return keep.n;
	p := ref Node(n);
	next := n-1;
	v := descend(next, keep);
	if(p.n != next+1 || keep.n != 7)
		raise "fail: live local frame roots";
	return v + p.n;
}

fail(n: int)
{
	p := ref Node(n);
	if(n == 0)
		raise "fail:local frame";
	fail(n-1);
	if(p.n != n)
		raise "fail: local root";
}

init()
{
	sys := load Sys Sys->PATH;
	p := ref Node(7);
	for(i := 0; i < 3; i++){
		if(descend(512, p) != 131335 || p.n != 7)
			raise "fail: stack extension or return";
	}
	caught := 0;
	{
		fail(512);
	} exception {
		"fail:local frame" => caught = 1;
	}
	if(!caught || descend(4, p) != 17)
		raise "fail: local frame exception recovery";
	sys->print("HOSTED64-JIT-FRAME PASS\n");
}
