/* Exercise the 64-bit decoder without linking the runtime. */
#include "../../libinterp/das-amd64.c"

void
kwerrstr(char *fmt, ...)
{
    USED(fmt);
    abort();
}

int
main(void)
{
    uchar code[] = {0xef, 0xcd, 0xab, 0x89, 0x67, 0x45, 0x23, 0xf1};
    Instr i;
    uvlong value;

    memset(&i, 0, sizeof i);
    dasdata = code;
    if(igetll(&i, &value) != 1 || value != 0xf123456789abcdefULL || i.n != 8)
        return 1;
    return 0;
}
