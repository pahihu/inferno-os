implement JitArrayProbe;
include "sys.m";
JitArrayProbe: module { init: fn(); };

Rec: adt {
	x: int;
	y: real;
	z: big;
};

checkbounds(a: array of int, n: int): int
{
	{
		a[n] = 99;
	} exception {
	"array bounds error" => return 1;
	}
	return 0;
}

# The preceding increment must not be replayed when a later guard fails.
partial(a: array of int, n: int): int
{
	x := 11;
	{
		x += n;
		a[n] = x;
		x += 100;
	} exception {
	"array bounds error" => return x;
	}
	return x;
}

init()
{
	sys := load Sys Sys->PATH;
	a := array[16] of int;
	b := array[16] of byte;
	r := array[16] of real;
	l := array[16] of big;
	rec := array[16] of Rec;
	for(i := 0; i < len a; i++){
		a[i] = i*3;
		b[i] = byte (i+2);
		r[i] = real i + 0.5;
		l[i] = (big i << 40) + big 9;
		rec[i].x = i;
		rec[i].y = real i;
		rec[i].z = big i;
	}
	for(i = 0; i < len a; i++){
		a[i] += 5;
		b[i] += byte 1;
		r[i] *= 2.0;
		l[i] += big 7;
		rec[i].x += a[i];
		rec[i].y += r[i];
		rec[i].z += l[i];
		if(a[i] != i*3+5 || int b[i] != i+3 ||
		   r[i] != real (i*2+1) || l[i] != (big i << 40)+big 16 ||
		   rec[i].x != i*4+5 || rec[i].y != real (i*3+1) ||
		   rec[i].z != (big i << 40)+big (i+16))
			raise "fail: array value";
	}
	# Runtime conversions from indexed real values, including half ties.
	if(int (r[0]+0.5) != 2 || big (-r[0]-0.5) != big -2)
		raise "fail: real to integer";
	s := a[4:8];
	s[0] += 11;
	if(a[4] != 28 || !checkbounds(a, -1) || !checkbounds(a, len a))
		raise "fail: array guard";
	nilarray: array of int;
	if(!checkbounds(nilarray, 0))
		raise "fail: nil array guard";
	if(partial(a, len a) != 27 || partial(a, 2) != 113 || a[2] != 13 ||
	   partial(nilarray, 0) != 11)
		raise "fail: partial native fallback";
	sys->print("HOSTED64-JIT-ARRAY PASS\n");
}
