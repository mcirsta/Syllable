/*
 * The shared library that the dynamic linking test (dynamic.c) opens with
 * dlopen(). It uses the program, the program's library and libc.
 */
#include <string.h>

int program_double( int nValue );
int lib_add( int a, int b );

int g_nPluginLoaded;
__thread int g_nPluginThreadValue = 4;

static void __attribute__((constructor)) construct( void )
{
	g_nPluginLoaded = 1;
}

int plugin_run( int nValue )
{
	return( program_double( nValue ) + lib_add( 1, 0 ) + (int)strlen( "ab" ) );
}
