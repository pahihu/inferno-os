/* Hosted Darwin ARM64 process state. */
#include <fenv.h>
typedef struct FPU FPU;
struct FPU { fenv_t env; };
#define KSTACK (512*1024)
extern Proc *getup(void);
#define up (getup())
typedef sigjmp_buf osjmpbuf;
#define ossetjmp(buf) sigsetjmp(buf, 1)
