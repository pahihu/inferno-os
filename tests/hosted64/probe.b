implement Probe64;
include "sys.m";
Probe64: module { init: fn(); };

Rec: adt {
	value: int;
	text: string;
	next: ref Rec;
};

sender(c: chan of ref Rec, r: ref Rec)
{
	c <-= r;
}

init()
{
	sys := load Sys Sys->PATH;
	a := array[16] of ref Rec;
	for(i := 0; i < len a; i++)
		a[i] = ref Rec(i*i, "test", nil);
	a[1].next = a[7];
	c := chan of ref Rec;
	spawn sender(c, a[1]);
	r := <-c;
	if(r.next.value != 49 || r.text != "test")
		raise "fail: record/channel";
	sum := 0;
	for(i = 0; i < len a; i++)
		sum += a[i].value;
	if(sum != 1240)
		raise "fail: array";
	b := big 1 << 40;
	if(b / big 1024 != big 1073741824)
		raise "fail: big arithmetic";
	fd := sys->create("/tmp/hosted64-test", Sys->OWRITE, 8r600);
	if(fd == nil)
		raise "fail: create";
	if(sys->fprint(fd, "abc") != 3)
		raise "fail: write";
	fd = nil;
	fd = sys->open("/tmp/hosted64-test", Sys->OREAD);
	buf := array[3] of byte;
	if(fd == nil || sys->read(fd, buf, 3) != 3 || string buf != "abc")
		raise "fail: read";
	fd = nil;
	sys->remove("/tmp/hosted64-test");
	sys->print("HOSTED64 PASS\n");
}
