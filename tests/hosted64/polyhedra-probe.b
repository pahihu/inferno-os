# The window manager's Polyhedra app depends on two separately built modules.
# Test the installed modules and data without an X server.
implement Probe;
include "sys.m";
include "draw.m";
    draw: Draw;
    Point, Image: import draw;
include "bufio.m";
include "math/polyhedra.m";
include "math/polyfill.m";

Probe: module { init: fn(); };

# The benchmark script changes this constant in a scratch source copy.
Benchrepeats: con 0;

# Polygon scan conversion depends on signed quotient/remainder and wide
# multiplication. Arguments are loaded at runtime, not constant folded.
checkarith(x, y: int, b: big)
{
    if(x/y != -4 || x%y != -1 || (-x)/y != 4 || (-x)%y != 1)
        raise "fail: signed word divide/remainder";
    if(b*big y != big -7696581394432)
        raise "fail: wide big multiplication";
    if(b/big y != big -157073089682 || b%big y != big -2)
        raise "fail: signed big divide/remainder";
}

init()
{
    sys := load Sys Sys->PATH;
    checkarith(int "-29", int "7", big "-1099511627776");
    poly := load Polyhedra Polyhedra->PATH;
    if(poly == nil)
        raise sys->sprint("fail: load %s: %r", Polyhedra->PATH);
    fill := load Polyfill Polyfill->PATH;
    if(fill == nil)
        raise sys->sprint("fail: load %s: %r", Polyfill->PATH);
    checkpoly(poly, fill);
    if(Benchrepeats > 0) {
        start := sys->millisec();
        for(j := 0; j < Benchrepeats; j++)
            checkpoly(poly, fill);
        sys->print("MOVP-BENCH polyhedra %d\n", sys->millisec()-start);
    }
    sys->print("HOSTED64-POLYHEDRA PASS\n");
}

# Hold the loaded module references across the warmup and timed repetitions,
# so startup and JIT publication are not part of the measured interval.
checkpoly(poly: Polyhedra, fill: Polyfill)
{
    (n, p, b) := poly->scanpolyhedra("/lib/polyhedra.all");
    if(n < 2 || p == nil || b == nil || p.name != "pentagonal prism" ||
       p.V != 10 || p.E != 15 || p.F != 7 || p.prv.nxt != p)
        raise "fail: polyhedra database";
    poly->getpolyhedron(p, b);
    if(len p.v != 10 || len p.f != 7 || len p.fv != 7 ||
       len p.vf != 10 || p.v[0].z != 1.0)
        raise "fail: polyhedron coordinates";
    fill->init();
    z := fill->initzbuf(((0, 0), (4, 3)));
    if(z == nil || z.xlen != 4 || z.ylen != 3 || z.xylen != 12 ||
       len z.zbuf0 != 12 || len z.zbuf1 != 12)
        raise "fail: z buffer";
    fill->setzbuf(z, 23);
    for(i := 0; i < z.xylen; i++)
        if(z.zbuf0[i] != 23 || z.zbuf1[i] != 23)
            raise "fail: z buffer set";
    fill->clearzbuf(z);
    for(i = 0; i < z.xylen; i++)
        if(z.zbuf0[i] != 16r7fffffff || z.zbuf1[i] != 16r7fffffff)
            raise "fail: z buffer clear";
}
