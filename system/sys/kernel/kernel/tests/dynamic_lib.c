/*
 * The shared library that the dynamic linking test (dynamic.c) is linked
 * with.
 */

int g_nLibValue = 7;
__thread int g_nLibThreadValue = 3;

static int g_nConstructed;

static void __attribute__((constructor)) construct( void )
{
	g_nConstructed = 1;
}

int lib_constructed( void )
{
	return( g_nConstructed );
}

int lib_add( int a, int b )
{
	return( g_nLibValue + a + b );
}

int lib_call( int (*pfFunc)( int ), int nArg )
{
	return( pfFunc( nArg ) );
}
