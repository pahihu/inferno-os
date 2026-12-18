/* Console host: no display server or window-system dependencies. */
#include "dat.h"
#include "fns.h"
#include "draw.h"
#include "memdraw.h"
#include "cursor.h"

uchar*
attachscreen(Rectangle *r, ulong *chan, int *d, int *width, int *softscreen)
{
	USED(r); USED(chan); USED(d); USED(width); USED(softscreen);
	return nil;
}
void flushmemscreen(Rectangle r) { (void)r; }
void setpointer(int x, int y) { USED(x); USED(y); }
void drawcursor(Drawcursor *c) { USED(c); }
char *clipread(void) { return nil; }
int clipwrite(char *s) { USED(s); return -1; }
