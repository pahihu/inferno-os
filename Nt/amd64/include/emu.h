/*
 * system- and machine-specific declarations for emu on Nt/amd64:
 * floating-point save and restore, signal handling primitive, and
 * implementation of the current-process variable `up'.
 */

typedef	struct	FPU	FPU;
struct FPU
{
	uchar	env[28];
	u32	mxcsr;	/* SSE2 control/status follows the Dis process */
};

extern	void	sleep(int);

/* Set up private thread space */
extern	__thread Proc*	up;
#define Sleep	NTsleep

typedef jmp_buf osjmpbuf;
#define	ossetjmp(buf)	setjmp(buf)
