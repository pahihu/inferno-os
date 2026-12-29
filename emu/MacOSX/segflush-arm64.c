#include "dat.h"
#include <libkern/OSCacheControl.h>
int
segflush(void *p, ulong n)
{
	sys_icache_invalidate(p, n);
	return 0;
}
