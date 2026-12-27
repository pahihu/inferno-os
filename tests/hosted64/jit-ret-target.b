implement JitRetTarget;
include "jit-ret-target.m";

# Drop the caller's only module reference while this function is active.
# The return itself then owns the last link and may reclaim native code.
drop(h: ref Holder, n: int): int
{
	h.target = nil;
	return n+1;
}

# Local recursive returns, including extended frames and managed roots.
deep(n: int, keep: ref Holder): int
{
	if(n == 0)
		return 1;
	p := ref Holder(keep.target);
	v := deep(n-1, keep);
	if(p.target != keep.target)
		raise "fail: live local frame";
	return v+n;
}
