/* Separate Win32 headers from Inferno's WORD/LONG typedefs. */
#include <windows.h>
#include "lib9.h"
#include "jit-winmem.h"

usize
winjitpagesize(void)
{
	SYSTEM_INFO si;
	GetSystemInfo(&si);
	return si.dwPageSize;
}

void*
winjitreserve(usize size)
{
	return VirtualAlloc(nil, size, MEM_RESERVE, PAGE_NOACCESS);
}

/* No RWX mappings: commit RW, copy, protect RX, then flush before publication. */
int
winjitpublish(void *page, usize span, void *src, usize size)
{
	DWORD oldprotect;

	if(size > span || VirtualAlloc(page, span, MEM_COMMIT, PAGE_READWRITE) != page)
		return 0;
	memmove(page, src, size);
	return VirtualProtect(page, span, PAGE_EXECUTE_READ, &oldprotect) &&
		FlushInstructionCache(GetCurrentProcess(), page, size);
}

int
winjitdecommit(void *page, usize span)
{
	return VirtualFree(page, span, MEM_DECOMMIT) != 0;
}
