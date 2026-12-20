implement JitAddressProbe;
include "sys.m";
JitAddressProbe: module { init: fn(); };

Rec: adt {
	b: byte;
	n: int;
	l: big;
	r: real;
};

# Calls produce LEA of frame-local results and indirect return slots.
# The comparisons use an indexed ADT field, with nonconstant operands.
compare(a: array of Rec, i, limit: int, wide: big, v: real): int
{
	r := 0;
	if(a[i].n >= limit)
		r |= 1;
	if(a[i].n != limit)
		r |= 2;
	if(a[i].b > byte 127)
		r |= 4;
	if(a[i].l < wide)
		r |= 8;
	if(a[i].r <= v)
		r |= 16;
	return r;
}

# Preserve a side effect before an out-of-bounds index/branch.
bounds(a: array of Rec, i: int): int
{
	x := 5;
	{
		x += i;
		if(a[i].n >= 0)
			x += 100;
	} exception {
	"array bounds error" => return x;
	}
	return x;
}

init()
{
	sys := load Sys Sys->PATH;
	a := array[2] of Rec;
	a[0] = (byte 200, -7, -(big 1 << 40), 1.5);
	a[1] = (byte 2, 9, big 1 << 40, 4.0);
	if(compare(a,0,-7,big 0,1.5) != 29 ||
	   compare(a,0,9,big 0,1.0) != 14 ||
	   compare(a,1,7,big 0,1.0) != 3 ||
	   compare(a,1,9,big 1 << 40,4.0) != 17)
		raise "fail: conditional branch";
	if(bounds(a,1) != 106 || bounds(a,2) != 7 || bounds(a,-1) != 4)
		raise "fail: branch bounds";
	nilarray: array of Rec;
	if(bounds(nilarray,0) != 5)
		raise "fail: nil branch array";
	sys->print("HOSTED64-JIT-ADDRESS PASS\n");
}
