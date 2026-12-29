/* Console host: no display server or window-system dependencies. */
#include "dat.h"
#include "fns.h"
#include "draw.h"
#include "memdraw.h"
#include "cursor.h"

uchar*
attachscreen(Rectangle *r, ulong *chan, int *d, int *width, int *softscreen)
{
	static uchar *fb;
	char *test;

	/* Opt-in memory display for automated Draw/Tk tests; no host window. */
	test = getenv("INFERNO_HEADLESS_DRAW");
	if(test == nil || strcmp(test, "1") != 0)
		return nil;
	if(fb == nil)
		fb = mallocz(640*480*4, 1);
	*r = Rect(0, 0, 640, 480);
	*chan = XRGB32;
	*d = 32;
	*width = 640;
	*softscreen = 1;
	return fb;
}
void flushmemscreen(Rectangle r) { (void)r; }
void setpointer(int x, int y) { USED(x); USED(y); }
void drawcursor(Drawcursor *c) { USED(c); }
char *clipread(void) { return nil; }
int clipwrite(char *s) { USED(s); return -1; }
