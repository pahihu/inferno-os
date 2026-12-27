implement JitMframeTarget;
include "jit-mframe-target.m";

# Calls through the module parameter use MFRAME/MCALL rather than
# a direct local FRAME/CALL. Keep live managed roots in every frame.
descend(mod: JitMframeTarget, n: int, keep: ref Node): int
{
	if(n == 0)
		return keep.n;
	p := ref Node(n);
	next := n-1;
	v := mod->descend(mod, next, keep);
	if(p.n != next+1 || keep.n != 7)
		raise "fail: live frame roots";
	return v + p.n;
}

# Module data must remain distinct from the caller's data across MCALL.
total: int;

bump(n: int): int
{
	total += n;
	return total;
}

fail(n: int)
{
	total += n;
	raise "fail:mcall target";
}
