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
	sys->print("HOSTED64-JIT-MOVP PASS\n");
}
