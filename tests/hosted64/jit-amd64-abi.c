/* Exercise actual AMD64 native macros that call back into C. */
#include <stdio.h>
#include <sys/mman.h>
#include "../../libinterp/comp-amd64.c"

REG R;
volatile int abi_stack;
char exModule[] = "module not loaded";

void
error(char *s)
{
	fprintf(stderr, "%s\n", s);
	abort();
}

void
initmem(Type *t, void *p)
{
	abort(); /* the test must take the extension path */
}

__attribute__((naked)) void
destroy(void *p)
{
	__asm__ volatile(
		"mov %rsp,%rax\n\t"
		"and $15,%eax\n\t"
		"mov %eax,abi_stack(%rip)\n\t"
		"ret");
}

__attribute__((naked)) void
extend(void)
{
	__asm__ volatile(
		"mov %rsp,%rax\n\t"
		"and $15,%eax\n\t"
		"mov %eax,abi_stack(%rip)\n\t"
		"ret");
}

static int
check(int nested)
{
	struct { Heap h; WORD data; } obj;
	uchar *mem, *entry;
	int ok;

	memset(&obj, 0, sizeof obj);
	obj.h.ref = 1;
	mem = mmap(NULL, 4096, PROT_READ|PROT_WRITE,
		MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
	if(mem == MAP_FAILED)
		return 0;

	code = mem;
	macfrp();
	entry = code;
	genb(Opushl+RBX);
	if(nested)
		genb(Opushl+RBP);
	con((uintptr)&obj.data, RAX);
	con((uintptr)mem, RCX);
	gen2(Ocallrm, (3<<6)|(2<<3)|RCX);
	if(nested)
		genb(Opopl+RBP);
	genb(Opopl+RBX);
	genb(Oret);

	if(mprotect(mem, 4096, PROT_READ|PROT_EXEC) != 0){
		munmap(mem, 4096);
		return 0;
	}
	abi_stack = -1;
	((void (*)(void))entry)();
	ok = abi_stack == 8 && R.s == &obj.data;
	if(!ok)
		fprintf(stderr, "AMD64 JIT destructor: nested=%d entry rsp%%16=%d (expected 8)\n",
			nested, abi_stack);
	munmap(mem, 4096);
	return ok;
}

static int
checkframe(int moduleframe)
{
	Type t;
	void *result = nil;
	uchar stack[32], *mem, *entry;
	int ok;

	memset(&t, 0, sizeof t);
	t.size = 8;
	R.SP = R.TS = stack; /* force the slow path without invalid pointers */
	mem = mmap(NULL, 4096, PROT_READ|PROT_WRITE,
		MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
	if(mem == MAP_FAILED)
		return 0;
	code = mem;
	if(moduleframe)
		macmfra();
	else
		macfram();
	entry = code;
	genb(Opushl+RBX);
	if(moduleframe){
		con((uintptr)&t, RAX);
		con((uintptr)&result, RTA);
	}else
		con((uintptr)&t, RTA);
	con((uintptr)mem, RCX);
	gen2(Ocallrm, (3<<6)|(2<<3)|RCX);
	genb(Opopl+RBX);
	genb(Oret);
	if(mprotect(mem, 4096, PROT_READ|PROT_EXEC) != 0){
		munmap(mem, 4096);
		return 0;
	}
	abi_stack = -1;
	((void (*)(void))entry)();
	ok = abi_stack == 8 && R.s == &t && (!moduleframe || result == &t);
	if(!ok)
		fprintf(stderr, "AMD64 JIT frame extension: module=%d entry rsp%%16=%d (expected 8)\n",
			moduleframe, abi_stack);
	munmap(mem, 4096);
	return ok;
}

int
main(void)
{
	int a = check(0), b = check(1), c = checkframe(0), d = checkframe(1);
	if(!a || !b || !c || !d)
		return 1;
	puts("HOSTED64-AMD64-JIT-ABI PASS");
	return 0;
}
