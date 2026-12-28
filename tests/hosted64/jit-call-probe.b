implement JitCallProbe;
include "sys.m";
JitCallProbe: module { init: fn(); };
Node: adt { n: int; };

# Mutual calls test forward and backward relocated CALL targets.
# Keep roots live across recursive calls, stack extensions and returns.
even(n: int, keep: ref Node): int
{
	if(n == 0)
		return keep.n;
	p := ref Node(n);
	v := odd(n-1, keep);
	if(p.n != n || keep.n != 7)
		raise "fail: even root";
	return v + p.n;
}

odd(n: int, keep: ref Node): int
{
	if(n == 0)
		return keep.n;
	p := ref Node(n);
	v := even(n-1, keep);
	if(p.n != n || keep.n != 7)
		raise "fail: odd root";
	return v + p.n;
}

fail(n: int)
{
	p := ref Node(n);
	if(n == 0)
		raise "fail:local call";
	fail(n-1);
	if(p.n != n)
		raise "fail: unwound root";
}

worker(c: chan of int, p: ref Node)
{
	for(i := 0; i < 3; i++)
		c <-= even(512, p);
}

init()
{
	sys := load Sys Sys->PATH;
	p := ref Node(7);
	c := chan of int;
	spawn worker(c, p);
	for(i := 0; i < 3; i++){
		if(odd(512, p) != 131335 || <-c != 131335 || p.n != 7)
			raise "fail: call, return or scheduling";
	}
	caught := 0;
	{
		fail(512);
	} exception {
		"fail:local call" => caught = 1;
	}
	if(!caught || odd(4, p) != 17)
		raise "fail: call exception recovery";
	sys->print("HOSTED64-JIT-CALL PASS\n");
}
