/* Time in the guest, milliseconds per batch. Round zero warms up. */
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/wait.h>

static double now( void )
{
	struct timespec t;
	clock_gettime( CLOCK_MONOTONIC, &t );
	return t.tv_sec * 1000.0 + t.tv_nsec / 1000000.0;
}

int main( void )
{
	const int n = 8 * 1024 * 1024;
	setvbuf( stdout, NULL, _IOLBF, 0 );
	for ( int k = 0; k < 8; ++k )
	{
		double a = now();
		volatile unsigned char *p = mmap( 0, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );
		if ( p == MAP_FAILED )
			return 1;
		for ( int j = 0; j < n; j += 4096 )
			p[j] = j / 4096;
		double b = now();
		for ( int r = 0; r < 1000; ++r )
			for ( int j = 0; j < n; j += 4096 )
				p[j]++;
		double c = now();
		for ( int r = 0; r < 20; ++r )
		{
			if ( mprotect( ( void * )p, n, PROT_READ ) || mprotect( ( void * )p, n, PROT_READ | PROT_WRITE ) )
				return 1;
			for ( int j = 0; j < n; j += 16384 )
				p[j]++;
		}
		double d = now();
		int pid = fork(), status;
		if ( pid < 0 )
			return 1;
		if ( !pid )
		{
			for ( int j = 0; j < n; j += 4096 )
				p[j]++;
			_exit( 0 );
		}
		if ( waitpid( pid, &status, 0 ) < 0 || status || p[0] != ( unsigned char )1020 )
			return 1;
		double e = now();
		if ( munmap( ( void * )p, n ) )
			return 1;
		printf( "vm %d %.3f %.3f %.3f %.3f\n", k, b - a, c - b, d - c, e - d );
	}
	puts( "vm completed" );
}
