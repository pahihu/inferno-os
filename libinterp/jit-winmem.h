/* Windows code arena, independent of the Dis allocator. */
extern usize winjitpagesize(void);
extern void *winjitreserve(usize);
extern int winjitpublish(void*, usize, void*, usize);
extern int winjitdecommit(void*, usize);
