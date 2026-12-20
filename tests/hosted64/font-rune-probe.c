/* A minimal empty-text test for 16-bit wchar_t hosts. The drawing and
 * font-loading stubs deliberately abort if the empty input reaches them. */
#include "lib9.h"
#include "draw.h"
#include <stdio.h>
#undef malloc
#undef free
void *kmalloc(size_t n) { return malloc(n); }
void kfree(void *p) { free(p); }
Point ZP;
Point Pt(s32 x, s32 y) { return (Point){x,y}; }
Rectangle Rect(s32 a,s32 b,s32 c,s32 d) { return (Rectangle){{a,b},{c,d}}; }
Point addpt(Point a,Point b) { return Pt(a.x+b.x,a.y+b.y); }
#define FAIL() abort()
Image *allocimage(Display *d,Rectangle r,u32 c,int p,u32 v) { FAIL(); }
uchar *bufimage(Display *d,int n) { FAIL(); }
int _drawprint(int fd,char *s,...) { FAIL(); }
int flushimage(Display *d,int n) { FAIL(); }
int freeimage(Image *i) { FAIL(); }
void draw(Image *a,Rectangle r,Image *b,Image *c,Point p) { FAIL(); }
Subfont *lookupsubfont(Display *d,char *n) { FAIL(); }
void freesubfont(Subfont *s) { FAIL(); }
char *subfontname(char *a,char*b,int n) { FAIL(); }
Subfont *_getsubfont(Display *d,char *n) { FAIL(); }
void _setdrawop(Display *d,Drawop o) { FAIL(); }
int chartorune(Rune *r,char *s) { FAIL(); }
int main(void) {
    char *s = "";
    Font f = {0};
    ushort cp[1];
    int width;
    char *subfont;
    Point p;
    if(cachechars(&f,&s,nil,cp,1,&width,&subfont) != 0 || width != 0) return 1;
    p = _string(nil, Pt(1,2), nil, ZP, &f, "", nil, 1, Rect(0,0,3,3), nil, ZP, SoverD);
    if(p.x != 1 || p.y != 2) return 2;
    puts("SHORT-WCHAR FONT PASS");
    return 0;
}
