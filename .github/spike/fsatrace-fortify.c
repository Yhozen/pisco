
/* The fortified forms (_FORTIFY_SOURCE): a call of open or openat without a mode goes to these. */
int
__open_2(const char *p, int f)
{
	int r;
	static int (*o__open_2)(const char *, int) = 0;
	DP;
	R(__open_2);
	r = o__open_2(p, f);
	if (r >= 0)
		emit(f & wmode ? 'w' : 'r', p);
	DD;
	return r;
}

int
__open64_2(const char *p, int f)
{
	int r;
	static int (*o__open64_2)(const char *, int) = 0;
	DP;
	R(__open64_2);
	r = o__open64_2(p, f);
	if (r >= 0)
		emit(f & wmode ? 'w' : 'r', p);
	DD;
	return r;
}

int
__openat_2(int fd, const char *p, int f)
{
	int r;
	static int (*o__openat_2)(int, const char *, int) = 0;
	DP;
	R(__openat_2);
	r = o__openat_2(fd, p, f);
	if (r >= 0)
		fdemit(f & wmode ? 'w' : 'r', r);
	DD;
	return r;
}

int
__openat64_2(int fd, const char *p, int f)
{
	int r;
	static int (*o__openat64_2)(int, const char *, int) = 0;
	DP;
	R(__openat64_2);
	r = o__openat64_2(fd, p, f);
	if (r >= 0)
		fdemit(f & wmode ? 'w' : 'r', r);
	DD;
	return r;
}
