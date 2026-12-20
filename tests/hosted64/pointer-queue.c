/* Exercise the actual pointer producer/consumer without a live GUI. */
#include <stdio.h>
#include "../../emu/port/devpointer.c"

static long now;
static int sleeps;

long
osmillisec(void)
{
	return ++now;
}

void
lock(Lock *l)
{
	if(l->val != 0)
		abort();
	l->val = 1;
}

void
unlock(Lock *l)
{
	if(l->val != 1)
		abort();
	l->val = 0;
}

void
Sleep(Rendez *r, int (*ready)(void*), void *arg)
{
	USED(r);
	sleeps++;
	if(!ready(arg)){
		fprintf(stderr, "pointer reader would block with queued events\n");
		exit(1);
	}
}

int
Wakeup(Rendez *r)
{
	USED(r);
	return 0;
}

static void
expect(int b, int x, int y)
{
	Pointer p = mouseconsume();
	if(p.b != b || p.x != x || p.y != y){
		fprintf(stderr, "expected %d %d %d, got %d %d %d\n",
			b, x, y, p.b, p.x, p.y);
		exit(1);
	}
}

int
main(void)
{
	int i;

	/* Two clicks are queued before any reader wakes. */
	mousetrack(1, 10, 20, 0);
	mousetrack(0, 10, 20, 0);
	mousetrack(4, 11, 21, 0);
	mousetrack(0, 11, 21, 0);
	expect(1, 10, 20);
	expect(0, 10, 20);
	expect(4, 11, 21);
	expect(0, 11, 21);
	if(ptrqnotempty(nil)) return 1;

	/* Motion following a button release must not disappear. */
	mousetrack(1, 12, 22, 0);
	mousetrack(0, 13, 23, 0);
	mousetrack(0, 14, 24, 0);
	mousetrack(0, 15, 25, 0);
	expect(1, 12, 22);
	expect(0, 13, 23);
	expect(0, 15, 25);
	if(ptrqnotempty(nil)) return 1;

	/* A full ring must still be readable and retain the final release. */
	for(i = 0; i < Nevent+2; i++)
		mousetrack((i & 1) == 0, i, 50, 0);
	for(i = 2; i < Nevent+2; i++)
		expect((i & 1) == 0, i, 50);
	if(ptrqnotempty(nil)) return 1;

	puts("HOSTED64-POINTER-QUEUE PASS");
	return 0;
}
