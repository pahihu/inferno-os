implement JitMframeProbe;
include "sys.m";
include "jit-mframe-target.m";
JitMframeProbe: module { init: fn(); };

# A missing module must raise at the MFRAME instruction, and earlier
# scalar side effects must not replay during fallback.
missing(m: JitMframeTarget, k: int, p: ref JitMframeTarget->Node): int
{
	x := 11;
	{
		x += k;
		x += m->descend(m, 0, p);
	} exception {
	"mframe: module not loaded" => return x;
	}
	return x;
}

init()
{
	sys := load Sys Sys->PATH;
	target := load JitMframeTarget JitMframeTarget->PATH;
	if(target == nil)
		raise "fail: load target";
	p := ref JitMframeTarget->Node(7);
	for(i := 0; i < 3; i++){
		if(target->descend(target, 512, p) != 131335 || p.n != 7)
			raise "fail: stack extension or return";
	}
	m: JitMframeTarget;
	if(missing(m, 3, p) != 14 || missing(target, 3, p) != 21 ||
	   target->descend(target, 4, p) != 17)
		raise "fail: module exception recovery";
	sys->print("HOSTED64-JIT-MFRAME PASS\n");
}
