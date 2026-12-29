#include "lib9.h"

int
_tas(int *la)
{
	return __atomic_exchange_n(la, 1, __ATOMIC_ACQ_REL);
}
