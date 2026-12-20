implement WinFpEnv;
include "sys.m";
include "math.m";
WinFpEnv: module { init: fn(); };

math: Math;

addhalf(): big
{
	one := math->bits64real(big 16r3ff0000000000000);
	half := math->bits64real(big 16r3ca0000000000000);
	return math->realbits64(one+half);
}

worker(ready, go: chan of int, answer: chan of big)
{
	math->FPcontrol(0, Math->INEX);
	math->FPcontrol(Math->RND_PINF, Math->RND_MASK);
	ready <-= 1;
	<-go;
	answer <-= addhalf();
}

init()
{
	sys := load Sys Sys->PATH;
	math = load Math Math->PATH;
	ready := chan of int;
	go := chan of int;
	answer := chan of big;
	spawn worker(ready, go, answer);
	<-ready;
	math->FPcontrol(0, Math->INEX);
	math->FPcontrol(Math->RND_NINF, Math->RND_MASK);
	go <-= 1;
	up := <-answer;
	down := addhalf();
	math->FPcontrol(Math->RND_NR, Math->RND_MASK);
	if(up != big 16r3ff0000000000001 || down != big 16r3ff0000000000000)
		raise "fail: MXCSR scheduling";
	sys->print("HOSTED64-WIN-FP-ENV PASS\n");
}
