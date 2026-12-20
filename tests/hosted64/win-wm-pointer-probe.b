# Exercise the real wm event routing and Tk button binding, not just /dev/pointer.
implement Probe;
include "sys.m";
include "draw.m";
include "tk.m";
include "tkclient.m";
Probe: module { init: fn(ctxt: ref Draw->Context, argv: list of string); };
sys: Sys;
tk: Tk;
top: ref Tk->Toplevel;

cmd(s: string): string
{
    r := tk->cmd(top, s);
    if(len r && r[0] == '!') raise "fail: "+s+": "+r;
    return r;
}

init(ctxt: ref Draw->Context, nil: list of string)
{
    sys = load Sys Sys->PATH;
    tk = load Tk Tk->PATH;
    client := load Tkclient Tkclient->PATH;
    if(client == nil || ctxt == nil || ctxt.wm == nil)
        raise "fail: wm context";
    client->init();
    (top, nil) = client->toplevel(ctxt, "-x 30 -y 30", "Pointer probe", Tkclient->Plain);
    clicked := chan of string;
    tk->namechan(top, clicked, "clicked");
    cmd("button .b -text Click -width 100 -height 40 -command {send clicked yes}");
    cmd("pack .b");
    cmd("update");
    client->onscreen(top, "onscreen");
    client->startinput(top, "ptr" :: nil);
    spawn client->handler(top, nil);
    cmd("update");
    r := tk->rect(top, ".b", Tk->Border);
    p := ((r.min.x+r.max.x)/2, (r.min.y+r.max.y)/2);
    fd := sys->create("/tmp/hosted64-win-wm-pointer-ready", Sys->OWRITE, 8r600);
    if(fd == nil || sys->fprint(fd, "%d %d\n", p.t0, p.t1) < 0)
        raise "fail: ready file";
    fd = nil;
    if(<-clicked != "yes") raise "fail: button callback";
    fd = sys->create("/tmp/hosted64-win-pointer-pass", Sys->OWRITE, 8r600);
    if(fd == nil) raise "fail: result file";
    sys->print("HOSTED64-WIN-WM-POINTER PASS\n");
}
