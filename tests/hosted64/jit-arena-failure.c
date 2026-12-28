/* Linux AMD64 Microsoft-ABI verification only. Reject the 64 MiB JIT
 * reservation while allowing all ordinary VM allocations. */
#define _GNU_SOURCE
#include <errno.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

void*
mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off)
{
    if(addr == NULL && len == 64UL*1024*1024 && prot == PROT_NONE &&
       flags == (MAP_PRIVATE|MAP_ANONYMOUS) && fd == -1 && off == 0){
        errno = ENOMEM;
        return MAP_FAILED;
    }
    return (void*)syscall(SYS_mmap, addr, len, prot, flags, fd, off);
}
