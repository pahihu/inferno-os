implement ExceptionProbe;
include "sys.m";
ExceptionProbe: module { init: fn(); };
Expected: exception(string, int);

# A handler without a wildcard must not intercept an unmatched exception.
leaf()
{
	{
		raise "fail:expected";
	} exception {
	"fail:unrelated" =>
		raise "fail:wrong inner handler";
	}
}

# Also exercise a matching handler and an explicit wildcard.
local(): int
{
	r := 0;
	{
		temp := array[3] of string;
		temp[0] = "fail:local";
		raise temp[0];
	} exception {
	"fail:local" =>
		r = 1;
	}
	{
		raise "fail:wild";
	} exception {
	"fail:local" =>
		r = -1;
	* =>
		r += 2;
	}
	return r;
}

# An unmatched handler in the same frame and a typed exception.
nested(): int
{
	{
		{
			raise "fail:nested";
		} exception {
		"fail:other" =>
			return -1;
		}
	} exception {
	"fail:nested" =>
		return 1;
	}
	return -1;
}

typed(): int
{
	{
		raise Expected("payload", 42);
	} exception e {
	Expected =>
		(s, n) := e;
		if(s == "payload")
			return n;
	}
	return -1;
}

init()
{
	sys := load Sys Sys->PATH;
	caught := 0;
	{
		leaf();
	} exception e {
	"fail:expected" =>
		if(e != "fail:expected")
			raise "fail:wrong exception value";
		caught = 1;
	}
	if(caught != 1 || local() != 3 || nested() != 1 || typed() != 42)
		raise "fail: exception dispatch";
	sys->print("HOSTED64-EXCEPTION PASS\n");
}
