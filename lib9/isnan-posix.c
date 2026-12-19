#include <lib9.h>

int
isNaN(double d)
{
	return isnan(d);
}

int
isInf(double d, int sign)
{
	if(sign < 0)
		return isinf(d) && d < 0;
	if(sign > 0)
		return isinf(d) && d > 0;
	return isinf(d);
}
