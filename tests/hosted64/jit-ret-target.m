JitRetTarget: module {
	PATH: con "/tmp/hosted64-jit-ret-target.dis";
	Holder: adt { target: JitRetTarget; };
	drop: fn(h: ref Holder, n: int): int;
	deep: fn(n: int, keep: ref Holder): int;
};
