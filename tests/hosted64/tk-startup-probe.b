# Exercise the window-manager title bar and logon text paths without
# leaving a persistent window-manager process running.
implement Probe;
include "sys.m";
include "draw.m";
include "tk.m";
include "titlebar.m";
Probe: module { init: fn(); };
sys: Sys;
draw: Draw;
Display, Font, Image: import draw;
tk: Tk;
top: ref Tk->Toplevel;
titlebar: Titlebar;

cmd(s: string): string
{
    r := tk->cmd(top, s);
    if(len r && r[0] == '!')
        raise "fail: "+s+": "+r;
    return r;
}

init()
{
    sys = load Sys Sys->PATH;
    {
        run();
    } exception e {
    "*" =>
        sys->fprint(sys->fildes(2), "HOSTED64-TK-STARTUP: %s\n", e);
        raise e;
    }
}

run()
{
    draw = load Draw Draw->PATH;
    tk = load Tk Tk->PATH;
    titlebar = load Titlebar Titlebar->PATH;
    if(titlebar == nil) raise "fail: titlebar module";
    titlebar->init();

    d := Display.allocate(nil);
    if(d == nil) raise "fail: display";
    f := Font.open(d, "/fonts/pelm/unicode.8.font");
    if(f == nil) raise "fail: font";
    if(f.width("") != 0 || f.width("Wm") <= 0)
        raise "fail: font width";
    text := "Inferno";
    i := d.newimage(((0,0),(160,40)), Draw->XRGB32, 0, Draw->White);
    if(i == nil) raise "fail: image";
    p := i.text((1,1), d.color(Draw->Black), (0,0), f, text);
    if(p.x != 1+f.width(text) || p.y != 1)
        raise "fail: text advance";
    p = i.text((1,1), d.color(Draw->Black), (0,0), f, "");
    if(p.x != 1 || p.y != 1)
        raise "fail: empty text advance";

    top = tk->toplevel(d, nil);
    if(top == nil) raise "fail: toplevel";
    ctl := titlebar->new(top, Titlebar->Appl);
    if(ctl == nil) raise "fail: titlebar";
    titlebar->settitle(top, text);
    if(titlebar->title(top) != text) raise "fail: title text";
    cmd("entry .e");
    if(cmd(".e get 0 end") != nil) raise "fail: empty entry";
    cmd(".e insert 0 Inferno");
    if(cmd(".e get") != text) raise "fail: entry text";
    if(cmd(".e get end end") != nil) raise "fail: empty range";
    cmd(".e delete 0 end");
    if(cmd(".e get 0 end") != nil) raise "fail: cleared entry";
    cmd("pack .e");
    cmd("update");
    sys->print("HOSTED64-TK-STARTUP PASS\n");
}
