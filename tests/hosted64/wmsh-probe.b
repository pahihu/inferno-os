# Exercise the graphical Shell console transport without a display.
implement Probe;
include "sys.m";
include "draw.m";
Probe: module { init: fn(ctxt: ref Draw->Context, argv: list of string); };
sys: Sys;

child(ready: chan of ref Sys->FileIO, done: chan of int)
{
    pid := sys->pctl(Sys->NEWFD, nil);
    sh := load Probe "/dis/sh.dis";
    if(sh == nil) raise "fail: load sh";
    tty := "hosted64-cons."+string pid;
    if(sys->bind("#s", "/chan", Sys->MBEFORE) < 0) raise "fail: bind #s";
    fio := sys->file2chan("/chan", tty);
    ready <-= fio;
    if(fio == nil) raise "fail: file2chan";
    if(sys->bind("/chan/"+tty, "/dev/cons", Sys->MREPL) < 0) raise "fail: bind cons";
    fd0 := sys->open("/dev/cons", Sys->OREAD|Sys->ORCLOSE);
    fd1 := sys->open("/dev/cons", Sys->OWRITE);
    fd2 := sys->open("/dev/cons", Sys->OWRITE);
    if(fd0 == nil || fd1 == nil || fd2 == nil) raise "fail: open";
    {
        sh->init(nil, "sh" :: "-n" :: nil);
        done <-= 1;
    } exception {
    "*" =>
        done <-= 0;
    }
}

window(result: chan of string)
{
    sys->pctl(Sys->FORKNS | Sys->NEWPGRP | Sys->FORKENV, nil);
    ready := chan of ref Sys->FileIO;
    done := chan of int;
    spawn child(ready, done);
    fio := <-ready;
    if(fio == nil) raise "fail: file2chan";
    input := array of byte "echo HOSTED64-WMSHELL\n";
    output := "";
    for(;;) alt {
    (nil, n, nil, rc) := <-fio.read =>
        if(rc == nil) continue;
        t := len input;
        if(t > n) t = n;
        rc <-= (input[0:t], nil);
        input = input[t:];
    (nil, data, nil, wc) := <-fio.write =>
        if(wc == nil) continue;
        output += string data;
        wc <-= (len data, nil);
    ok := <-done =>
        if(!ok) result <-= "shell terminated";
        else if(output != "; HOSTED64-WMSHELL\n; ")
            result <-= "unexpected shell output: "+output;
        else result <-= nil;
        return;
    }
}

# Concurrent shells also exercise the shared module cache and scheduler.
init(nil: ref Draw->Context, nil: list of string)
{
    sys = load Sys Sys->PATH;
    result := chan of string;
    spawn window(result);
    spawn window(result);
    for(i := 0; i < 2; i++){
        err := <-result;
        if(err != nil) raise "fail: "+err;
    }
    sys->print("HOSTED64-WMSHELL PASS\n");
}
