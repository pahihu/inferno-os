implement Probe;
include "sys.m";
include "loader.m";

Probe: module { init: fn(); };
Test: module { init: fn(); };

init()
{
	sys := load Sys Sys->PATH;
	loader := load Loader Loader->PATH;
	path := "/tmp/hosted64-jit-nocompile.dis";
	m := load Nilmod path;
	if(m == nil || loader == nil)
		raise "fail: load JIT module";
	# Explicit compilation overrides the automatic DONTCOMPILE hint.
	if(loader->compile(m, 1) != 0)
		raise "fail: Loader.compile";
	t := load Test path;
	if(t == nil)
		raise "fail: load compiled test";
	t->init();
	sys->print("HOSTED64-ARM64-LOADER PASS\n");
}
