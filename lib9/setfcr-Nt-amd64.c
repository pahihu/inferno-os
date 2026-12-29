#include "lib9.h"

void
setfcr(u32 fcr)
{
	ushort cw;

	cw = (ushort)(fcr ^ 0x3f);
	__asm__ __volatile__("fwait; fldcw %0" : : "m"(cw));
}

u32
getfcr(void)
{
	ushort cw;

	__asm__ __volatile__("fwait; fstcw %0" : "=m"(cw));
	return ((u32)cw ^ 0x3f) & 0xffffffU;
}

u32
getfsr(void)
{
	ushort sw;

	__asm__ __volatile__("fwait; fstsw %0" : "=m"(sw));
	return (u32)sw & 0xffffffU;
}

void
setfsr(u32 fsr)
{
	USED(fsr);
	__asm__ __volatile__("fclex");
}
