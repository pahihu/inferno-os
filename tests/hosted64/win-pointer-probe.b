# The native launcher posts a press/release to our own GDI window.
implement Probe;
include "sys.m";
include "draw.m";
Probe: module { init: fn(); };
sys: Sys;
draw: Draw;
Display: import draw;

init()
{
    sys = load Sys Sys->PATH;
    draw = load Draw Draw->PATH;
    d := Display.allocate(nil);
    if(d == nil) raise "fail: display";
    fd := sys->open("/dev/pointer", Sys->OREAD);
    if(fd == nil) raise "fail: pointer";
    buf := array[49] of byte;
    down := 0;
    while(sys->read(fd, buf, len buf) == len buf){
        if(int buf[0] != 'm') continue;
        x := int string buf[1:13];
        y := int string buf[13:25];
        b := int string buf[25:37];
        if(x != 32 || y != 40) continue;
        if(b == 1) down = 1;
        if(b == 0 && down){
            done := sys->create("/tmp/hosted64-win-pointer-pass", Sys->OWRITE, 8r600);
            if(done == nil) raise "fail: result file";
            sys->print("HOSTED64-WIN-POINTER PASS\n");
            return;
        }
    }
    raise "fail: short pointer read";
}
