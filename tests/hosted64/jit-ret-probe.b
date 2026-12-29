implement JitRetProbe;
include "sys.m";
include "jit-ret-target.m";
JitRetProbe: module { init: fn(); };

worker(c: chan of int)
{
	c <-= 7;
	# Root RET must still finish this process.
}

init()
{
	sys := load Sys Sys->PATH;
	h := ref JitRetTarget->Holder(nil);
	c := chan of int;
	spawn worker(c);
	if(<-c != 7)
		raise "fail: worker return";
	for(i := 0; i < 16; i++){
		h.target = load JitRetTarget JitRetTarget->PATH;
		if(h.target == nil)
			raise "fail: load target";
		if(h.target->deep(512, h) != 131329)
			raise "fail: deep local returns";
		if(h.target->drop(h, i) != i+1 || h.target != nil)
			raise "fail: last module reference";
	}
	sys->print("HOSTED64-JIT-RET PASS\n");
}
