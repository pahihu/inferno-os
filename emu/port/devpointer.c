/*
 * mouse or stylus
 */

#include	"dat.h"
#include	"fns.h"
#include	"../port/error.h"

#include <draw.h>
#include <memdraw.h>
#include <cursor.h>

#define	cursorenable()
#define	cursordisable()

enum{
	Qdir,
	Qpointer,
	Qcursor
};

typedef struct Pointer Pointer;

struct Pointer {
	int	x;
	int	y;
	int	b;
	ulong	msec;
};

static struct
{
	Pointer	v;
	Ref	ref;
	QLock	q;
} mouse;

static
Dirtab pointertab[]={
	".",			{Qdir, 0, QTDIR},	0,	0555,
	"pointer",		{Qpointer},	0,	0666,
	"cursor",		{Qcursor},		0,	0222,
};

enum {
	Nevent = 16	/* enough for some */
};

static struct {
	Lock	l;
	int	rd;
	int	wr;
	int	count;
	int	motion;
	Pointer	clicks[Nevent];
	Rendez r;
} ptrq;

/*
 * called by any source of pointer data
 */
void
mousetrack(int b, int x, int y, int isdelta)
{
	int lastb;
	ulong msec;
#ifdef NT_AMD64
	int woke;
#endif

	msec = osmillisec();
	lock(&ptrq.l);
	if(isdelta){
		x += mouse.v.x;
		y += mouse.v.y;
	}
	lastb = mouse.v.b;
	mouse.v.x = x;
	mouse.v.y = y;
	mouse.v.b = b;
	mouse.v.msec = msec;
	if(lastb != b){
		/* Preserve button transitions, even if a reader is slow.
		 * On overflow drop the oldest event, not the latest release. */
		if(ptrq.count == Nevent){
			if(++ptrq.rd == Nevent)
				ptrq.rd = 0;
			ptrq.count--;
		}
		ptrq.clicks[ptrq.wr] = mouse.v;
		if(++ptrq.wr == Nevent)
			ptrq.wr = 0;
		ptrq.count++;
		ptrq.motion = 0;
	}else
		ptrq.motion = 1;
	unlock(&ptrq.l);
	/* Sleep evaluates its predicate with the rendezvous lock held.
	 * Do not hold the queue lock when waking the reader. */
#ifdef NT_AMD64
	woke = Wakeup(&ptrq.r);
	if(lastb != b && getenv("INFERNO_WIN_INPUT_TRACE") != nil)
		fprint(2, "win-input: pointer queued buttons=%d previous=%d reader-woken=%d\n",
			b, lastb, woke);
#else
	Wakeup(&ptrq.r);
#endif
}

static int
ptrqnotempty(void *x)
{
	int ready;

	USED(x);
	lock(&ptrq.l);
	ready = ptrq.count != 0 || ptrq.motion;
	unlock(&ptrq.l);
	return ready;
}

static Pointer
mouseconsume(void)
{
	Pointer e;

	for(;;){
		Sleep(&ptrq.r, ptrqnotempty, 0);
		lock(&ptrq.l);
		if(ptrq.count != 0){
			e = ptrq.clicks[ptrq.rd];
			if(++ptrq.rd == Nevent)
				ptrq.rd = 0;
			ptrq.count--;
			break;
		}
		if(ptrq.motion){
			e = mouse.v;
			ptrq.motion = 0;
			break;
		}
		unlock(&ptrq.l);
	}
	unlock(&ptrq.l);
	return e;
}

Point
mousexy(void)
{
	Point p;

	lock(&ptrq.l);
	p = Pt(mouse.v.x, mouse.v.y);
	unlock(&ptrq.l);
	return p;
}


static Chan*
pointerattach(char* spec)
{
	return devattach('m', spec);
}

static Walkqid*
pointerwalk(Chan *c, Chan *nc, char **name, int nname)
{
	Walkqid *wq;

	wq = devwalk(c, nc, name, nname, pointertab, nelem(pointertab), devgen);
	if(wq != nil && wq->clone != c && wq->clone != nil && (ulong)c->qid.path == Qpointer)
		incref(&mouse.ref);	/* can this happen? */
	return wq;
}

static int
pointerstat(Chan* c, uchar *db, int n)
{
	return devstat(c, db, n, pointertab, nelem(pointertab), devgen);
}

static Chan*
pointeropen(Chan* c, int omode)
{
	c = devopen(c, omode, pointertab, nelem(pointertab), devgen);
	if((ulong)c->qid.path == Qpointer){
		if(waserror()){
			c->flag &= ~COPEN;
			nexterror();
		}
		if(!canqlock(&mouse.q))
			error(Einuse);
		if(incref(&mouse.ref) != 1){
			qunlock(&mouse.q);
			error(Einuse);
		}
		cursorenable();
#ifdef NT_AMD64
		if(getenv("INFERNO_WIN_INPUT_TRACE") != nil)
			fprint(2, "win-input: /dev/pointer opened mode=%d\n", omode);
#endif
		qunlock(&mouse.q);
		poperror();
	}
	return c;
}

static void
pointerclose(Chan* c)
{
	if((c->flag & COPEN) == 0)
		return;
	switch((ulong)c->qid.path){
	case Qpointer:
		qlock(&mouse.q);
		if(decref(&mouse.ref) == 0){
			cursordisable();
		}
		qunlock(&mouse.q);
		break;
	}
}

static long
pointerread(Chan* c, void* a, long n, vlong off)
{
	Pointer mt;
	char buf[1+4*12+1];
	int l;
#ifdef NT_AMD64
	static int traceb = -1;
#endif

	USED(&off);
	switch((ulong)c->qid.path){
	case Qdir:
		return devdirread(c, a, n, pointertab, nelem(pointertab), devgen);
	case Qpointer:
		qlock(&mouse.q);
		if(waserror()) {
			qunlock(&mouse.q);
			nexterror();
		}
		mt = mouseconsume();
		poperror();
		qunlock(&mouse.q);
		l = snprint(buf, sizeof(buf), "m%11d %11d %11d %11lud ", mt.x, mt.y, mt.b, mt.msec);
		#ifdef NT_AMD64
		if(getenv("INFERNO_WIN_INPUT_TRACE") != nil && mt.b != traceb){
			traceb = mt.b;
			fprint(2, "win-input: pointer read buttons=%d x=%d y=%d len=%d requested=%ld\n",
				mt.b, mt.x, mt.y, l, n);
		}
#endif
		if(l < n)
			n = l;
		memmove(a, buf, n);
		break;
	default:
		n=0;
		break;
	}
	return n;
}

static long
pointerwrite(Chan* c, void* va, long n, vlong off)
{
	char *a = va;
	char buf[128];
	int x, y;
	Drawcursor cur;

	USED(&off);
	switch((ulong)c->qid.path){
	case Qpointer:
		if(n > sizeof buf-1)
			n = sizeof buf -1;
		memmove(buf, va, n);
		buf[n] = 0;
		x = strtoul(buf+1, &a, 0);
		if(*a == 0)
			error(Eshort);
		y = strtoul(a, &a, 0);
		/* A write warps the pointer; it does not inject button events. */
		setpointer(x, y);
		break;
	case Qcursor:
		/* TO DO: perhaps interpret data as an Image */
		/*
		 *  hotx[4] hoty[4] dx[4] dy[4] clr[dx/8 * dy/2] set[dx/8 * dy/2]
		 *  dx must be a multiple of 8; dy must be a multiple of 2.
		 */
		if(n == 0){
			cur.data = nil;
			drawcursor(&cur);
			break;
		}
		if(n < 8)
			error(Eshort);
		cur.hotx = BG32INT((uchar*)va+0*4);
		cur.hoty = BG32INT((uchar*)va+1*4);
		cur.minx = 0;
		cur.miny = 0;
		cur.maxx = BG32INT((uchar*)va+2*4);
		cur.maxy = BG32INT((uchar*)va+3*4);
		if(cur.maxx%8 != 0 || cur.maxy%2 != 0 || n-4*4 != (cur.maxx/8 * cur.maxy))
			error(Ebadarg);
		cur.data = (uchar*)va + 4*4;
		drawcursor(&cur);
		break;
	default:
		error(Ebadusefd);
	}
	return n;
}

Dev pointerdevtab = {
	'm',
	"pointer",

	devinit,
	pointerattach,
	pointerwalk,
	pointerstat,
	pointeropen,
	devcreate,
	pointerclose,
	pointerread,
	devbread,
	pointerwrite,
	devbwrite,
	devremove,
	devwstat,
};
