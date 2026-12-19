# Files (wm/ftree) renames its root canvas tag with "dtag / /".
implement Probe;
include "sys.m";
include "draw.m";
include "tk.m";
Probe: module { init: fn(); };
sys: Sys;
draw: Draw;
Display: import draw;
tk: Tk;
top: ref Tk->Toplevel;

cmd(s: string): string
{
    r := tk->cmd(top, s);
    if(len r && r[0] == '!')
        raise "fail: "+s+": "+r;
    return r;
}

expect(s, want: string)
{
    r := cmd(s);
    if(r != want)
        raise "fail: "+s+": got '"+r+"', expected '"+want+"'";
}

count(tag: string, n: int)
{
    (k, nil) := sys->tokenize(cmd(".c find withtag "+tag), " ");
    if(k != n)
        raise "fail: wrong item count for "+tag;
}

init()
{
    sys = load Sys Sys->PATH;
    draw = load Draw Draw->PATH;
    tk = load Tk Tk->PATH;
    d := Display.allocate(nil);
    if(d == nil) raise "fail: display";
    top = tk->toplevel(d, nil);
    if(top == nil) raise "fail: toplevel";
    cmd("canvas .c");
    cmd("pack .c");
    a := cmd(".c create text 0 0 -anchor nw -tags / -text '/");
    expect(".c find withtag /", a);
    cmd(".c dtag / /");
    count("/", 0);
    expect(".c type "+a, "text");
    # Re-add the tag as Files does, then exercise multiple matching items.
    cmd(".c addtag !!./ withtag "+a);
    cmd(".c addtag / withtag !!./");
    b := cmd(".c create line 0 0 10 10 -tags /");
    c := cmd(".c create oval 0 0 10 10 -tags /");
    cmd(".c addtag keep withtag /");
    count("/", 3);
    cmd(".c dtag / /");
    count("/", 0);
    count("keep", 3);
    # An omitted second tag means removal of the first tag itself.
    cmd(".c dtag keep");
    count("keep", 0);
    count("all", 3);
    # Removing a different tag must leave nonmatching items alone.
    cmd(".c addtag common withtag all");
    cmd(".c addtag selected withtag "+a);
    cmd(".c addtag selected withtag "+c);
    cmd(".c dtag selected common");
    expect(".c find withtag common", b);
    count("selected", 2);
    cmd(".c delete all");
    count("all", 0);
    cmd("update");
    sys->print("HOSTED64-TK-CANVAS PASS\n");
}
