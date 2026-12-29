JitMframeTarget: module {
	PATH: con "/tmp/hosted64-jit-mframe-target.dis";
	Node: adt { n: int; };
	descend: fn(mod: JitMframeTarget, n: int, keep: ref Node): int;
	bump: fn(n: int): int;
	fail: fn(n: int);
};
