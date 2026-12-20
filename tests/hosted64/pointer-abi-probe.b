# Exercise pointer transport through the debugger and the allocator monitor.
implement Probe;
include "sys.m";
Probe: module { init: fn(); };
sys: Sys;

check(ok: int, msg: string)
{
	if(!ok){
		sys->fprint(sys->fildes(2), "HOSTED64-POINTER-ABI FAIL: %s\n", msg);
		ctl := sys->open("/prog/"+string sys->pctl(0, nil)+"/ctl", Sys->OWRITE);
		if(ctl != nil)
			sys->fprint(ctl, "killgrp");
		raise "fail:pointer ABI";
	}
}

hex(s: string): big
{
	v := big 0;
	for(i := 0; i < len s; i++){
		c := s[i];
		if(c >= '0' && c <= '9')
			c -= '0';
		else if(c >= 'a' && c <= 'f')
			c -= 'a'-10;
		else check(0, "hex digit");
		v = (v << 4) | big c;
	}
	return v;
}

readint(b: array of byte, o, n: int): big
{
	v := big 0;
	for(i := 0; i < n; i++)
		v = (v << 8) | big int b[o+i];
	return v;
}

worker(ready, stop: chan of int)
{
	ready <-= sys->pctl(0, nil);
	<-stop;
}

heapread(fd: ref Sys->FD, addr: big, fmt: string): string
{
	q := sys->sprint("0x%bux.%s1", addr, fmt);
	check(sys->fprint(fd, "%s", q) == len q, "heap query");
	check(sys->seek(fd, big 0, 0) == big 0, "heap seek");
	b := array[128] of byte;
	n := sys->read(fd, b, len b);
	check(n > 1 && b[n-1] == byte '\n', "heap response");
	return string b[:n-1];
}

init()
{
	sys = load Sys Sys->PATH;
	sys->pctl(Sys->NEWPGRP, nil);
	ready := chan of int;
	stop := chan of int;
	spawn worker(ready, stop);
	pid := <-ready;
	path := "/prog/"+string pid;
	fd := sys->open(path+"/stack", Sys->OREAD);
	check(fd != nil, "stack open");
	b := array[1024] of byte;
	n := sys->read(fd, b, len b);
	check(n >= 70, "stack response");
	fp := hex(string b[:16]);
	check(fp != big 0, "frame address");
	heap := sys->open(path+"/heap", Sys->ORDWR);
	check(heap != nil, "heap open");
	# The first argument is a non-nil channel; hosted64 frames place
	# arguments at offset 64 (NREG*IBY2WD and return/temporary slots).
	a := fp + big 64;
	w := big heapread(heap, a, "W");
	p := hex(heapread(heap, a, "P"));
	stop <-= 1;
	check(w == p && p != big 0, sys->sprint("full pointer print/parse W=%bux P=%bux", w, p));

	# Snapshots contain 3 header/summary records per pool and actual
	# block addresses. Verify both full-width and legacy record framing.
	fd = sys->open("#%/memstate64", Sys->OREAD);
	check(fd != nil, "memstate64 open");
	full := array[64] of byte;
	check(sys->readn(fd, full, len full) == len full, "memstate64 records");
	check(readint(full, 0, 8) == big 0, "pool zero");
	check(readint(full, 8, 8) > big 3, "pool record count");
	addr := readint(full, 48, 8);
	check(addr != big 0 && (addr & big 7) == big 0, "pool address alignment");
	# A second snapshot may differ because of intervening allocations.
	fd = nil;
	fd = sys->open("#%/memstate", Sys->OREAD);
	check(fd != nil, "legacy memstate open");
	legacy := array[32] of byte;
	check(sys->readn(fd, legacy, len legacy) == len legacy, "legacy record width");
	check(readint(legacy, 0, 4) == big 0, "legacy pool zero");
	fd = nil;

	fd = sys->open("#%/memevent64", Sys->OREAD);
	check(fd != nil, "memevent64 open");
	# Allocations after the open generate records.
	data := array[12345] of byte;
	data[0] = byte 42;
	event := array[32] of byte;
	check(sys->readn(fd, event, len event) == len event, "memevent64 record");
	check(readint(event, 16, 8) != big 0, "event address");
	check(readint(event, 24, 8) > big 0, "event size");
	fd = nil;

	fd = sys->open("#%/memprof64", Sys->OREAD);
	check(fd != nil, "memprof64 open");
	data = array[12346] of byte;
	data[0] = byte 43;
	# Force a non-heap allocation as memprof ignores the heap pool.
	cons := sys->open("#c/cons", Sys->OWRITE);
	check(cons != nil, "profile allocation");
	prof := array[32] of byte;
	check(sys->readn(fd, prof, len prof) == len prof, "memprof64 record");
	check(readint(prof, 16, 8) > big 0, "profile count");
	fd = nil;
	sys->print("HOSTED64-POINTER-ABI PASS\n");
}
