#include "lib9.h"

void setfcr(u32 x)
{
	uvlong r;
	__asm__ volatile("mrs %0, fpcr" : "=r"(r));
	r &= ~((3ULL<<22) | (31ULL<<8));
	/* Inferno uses x87 rounding order: nearest, down, up, zero. */
	static const unsigned rounding[] = {0, 2, 1, 3};
	r |= (uvlong)rounding[(x & FPRMASK)>>10] << 22;
	if(x & FPINVAL) r |= 1ULL<<8;
	if(x & FPZDIV) r |= 1ULL<<9;
	if(x & FPOVFL) r |= 1ULL<<10;
	if(x & FPUNFL) r |= 1ULL<<11;
	if(x & FPINEX) r |= 1ULL<<12;
	__asm__ volatile("msr fpcr, %0" :: "r"(r));
}
u32 getfcr(void)
{
	uvlong r;
	u32 x = FPPDBL;
	static const unsigned rounding[] = {0, 2, 1, 3};
	__asm__ volatile("mrs %0, fpcr" : "=r"(r));
	x |= rounding[(r>>22)&3]<<10;
	if(r & (1ULL<<8)) x |= FPINVAL;
	if(r & (1ULL<<9)) x |= FPZDIV;
	if(r & (1ULL<<10)) x |= FPOVFL;
	if(r & (1ULL<<11)) x |= FPUNFL;
	if(r & (1ULL<<12)) x |= FPINEX;
	return x;
}
void setfsr(u32 x)
{
	uvlong r;
	__asm__ volatile("mrs %0, fpsr" : "=r"(r));
	r &= ~31ULL;
	if(x & FPAINVAL) r |= 1;
	if(x & FPAZDIV) r |= 2;
	if(x & FPAOVFL) r |= 4;
	if(x & FPAUNFL) r |= 8;
	if(x & FPAINEX) r |= 16;
	__asm__ volatile("msr fpsr, %0" :: "r"(r));
}
u32 getfsr(void)
{
	uvlong r;
	u32 x = 0;
	__asm__ volatile("mrs %0, fpsr" : "=r"(r));
	if(r&1) x |= FPAINVAL;
	if(r&2) x |= FPAZDIV;
	if(r&4) x |= FPAOVFL;
	if(r&8) x |= FPAUNFL;
	if(r&16) x |= FPAINEX;
	return x;
}
