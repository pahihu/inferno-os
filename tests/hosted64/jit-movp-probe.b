implement JitMovpProbe;
include "sys.m";
JitMovpProbe: module { init: fn(); };

Node: adt {
	n: int;
	next: ref Node;
};
root: ref Node;

# Keep a reference across replacement and clearing of both a global and
# an indirect field. Exercise aliases, nil and recursive destruction.
copy(a: ref Node, b: array of ref Node, i: int): ref Node
{
	b[i] = a;
	root = b[i];
	a.next = root;
	a.next = nil;
	return root;
}

# An earlier scalar side effect is committed exactly once if array
# indexing fails before the managed store. No helper may run on failure.
bounds(a: ref Node, b: array of ref Node, i: int): int
{
	x := 11;
	{
		x += i;
		b[i] = a;
		x += 100;
	} exception {
	"array bounds error" => return x;
	}
	return x;
}

init()
{
	sys := load Sys Sys->PATH;
	b := array[2] of ref Node;
	for(i := 0; i < 10000; i++){
		x := ref Node(i, ref Node(i+1, nil));
		y := x.next;
		z := copy(x, b, i%2);
		if(z != x || y.n != i+1 || z.n != i)
			raise "fail: retained pointer";
		root = nil;
		b[i%2] = nil;
		x = nil;
		if(z.n != i || y.n != i+1)
			raise "fail: released alias";
	}
	keep := ref Node(41, nil);
	change := ref Node(42, nil);
	b[0] = keep;
	if(bounds(change, b, -1) != 10 || bounds(change, b, 2) != 13 ||
	   b[0] != keep || b[1] != nil)
		raise "fail: replay or managed store on guard failure";
	nilarray: array of ref Node;
	if(bounds(change, nilarray, 0) != 11 ||
	   bounds(change, b, 1) != 112 || b[1] != change)
		raise "fail: guarded managed assignment";
	sys->print("HOSTED64-JIT-MOVP PASS\n");
}
