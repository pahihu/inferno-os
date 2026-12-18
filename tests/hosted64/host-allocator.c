/* A native shared library must use libc's strdup/free pair, even when
 * loaded into an emulator whose Inferno strdup uses a private pool.
 * Do not include lib9.h: this intentionally represents foreign code.
 */
#include <stdlib.h>
#include <string.h>

__attribute__((constructor)) static void
check(void)
{
    char *p = strdup("host library allocation");
    if (!p || strcmp(p, "host library allocation"))
        abort();
    free(p);
}
