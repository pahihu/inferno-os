#include "lib9.h"
uintptr
getcallerpc(void *unused)
{
	USED(unused);
	return (uintptr)__builtin_return_address(0);
}
