/*
 * The first program for the Linux-shaped system calls: linked statically
 * against our musl and run by hello_test. It shows that the arguments, the
 * environment, the output and the exit status arrive.
 */
#include <stdio.h>
#include <stdlib.h>

int main( int argc, char **argv )
{
	const char *pzTerm = getenv( "TERM" );

	printf( "hello from musl, argc=%d argv=%s %s %s TERM=%s\n", argc, argv[0], argv[1], argv[2], pzTerm ? pzTerm : "(none)" );
	return 7;
}
