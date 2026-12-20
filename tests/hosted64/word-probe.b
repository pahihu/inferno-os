# The hosted64 Limbo ABI uses 8-byte integer slots even under LLP64.
implement Wordprobe;
include "sys.m";
Wordprobe: module { init: fn(); };

init()
{
    sys := load Sys Sys->PATH;
    # Use runtime values: the Limbo compiler folds int constants to 32 bits.
    b := big 1 << 40;
    s := string b;
    w := int s;
    if(big w != b || string w != s)
        raise "fail: 64-bit word conversion";
    n := sys->millisec();
    k := n % 17;
    w += k;
    if(big w != b + big k)
        raise "fail: 64-bit word addition";
    w = int sys->sprint("%d", -17-k);
    if(big w != big (-17-k) || string w != sys->sprint("%d", -17-k))
        raise "fail: signed word conversion";
    w = int b;
    if(big w != b)
        raise "fail: big to word";
    # Exercise channel transport and alt with a wide word.
    c := chan[1] of int;
    c <-= w;
    alt {
    v := <-c =>
        if(big v != b) raise "fail: alt word";
    * =>
        raise "fail: alt selection";
    }
    sys->print("HOSTED64-WORD PASS\n");
}
