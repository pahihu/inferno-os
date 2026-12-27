implement JitMcallProbe;
include "sys.m";
include "jit-mframe-target.m";
JitMcallProbe: module { init: fn(); };

total: int;

worker(c: chan of int, target: JitMframeTarget)
{
	c <-= target->bump(3);
}

init()
{
	sys := load Sys Sys->PATH;
	target := load JitMframeTarget JitMframeTarget->PATH;
	if(target == nil)
		raise "fail: load target";
	total = 100;
	if(target->bump(2) != 2 || total != 100)
		raise "fail: module data transfer";
	p := ref JitMframeTarget->Node(7);
	if(target->descend(target, 512, p) != 131335 || p.n != 7)
		raise "fail: recursive module transfers";
	caught := 0;
	{
		target->fail(5);
	} exception {
	"fail:mcall target" => caught = 1;
	}
	if(caught != 1 || target->bump(0) != 7 || total != 100)
		raise "fail: module exception or replay";
	c := chan of int;
	spawn worker(c, target);
	# A blocking builtin may release/reacquire the VM lock.
	sys->sleep(10);
	if(<-c != 10 || total != 100 || target->bump(1) != 11)
		raise "fail: builtin/scheduler return";
	sys->print("HOSTED64-JIT-MCALL PASS\n");
}
