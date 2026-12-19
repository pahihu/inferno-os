#include "lib9.h"
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>

int
create(char *f, int mode, int perm)
{
	int m;

	m = 0;
	switch(mode & 3){
	case OREAD:
	case OEXEC:
		m = O_RDONLY;
		break;
	case OWRITE:
		m = O_WRONLY;
		break;
	case ORDWR:
		m = O_RDWR;
		break;
	}
	m |= O_CREAT|O_TRUNC;
#ifdef _WIN32
	m |= O_BINARY;
#endif

	if(perm & DMDIR){
#ifdef _WIN32
		if(mkdir(f) < 0)
			return -1;
#else
		if(mkdir(f, perm&0777) < 0)
			return -1;
#endif
		perm &= ~DMDIR;
		m &= 3;
	}
	return open(f, m, perm);
}
