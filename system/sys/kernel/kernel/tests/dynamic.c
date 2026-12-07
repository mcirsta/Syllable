/*
 * Dynamic linking test: a program that musl's loader starts, a shared
 * library it is linked with and a second one it opens with dlopen().
 * dynamic_test.sh runs it; the output must contain dynamic_test.expect.
 */
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <string.h>

/* dynamic_lib.c */
extern int g_nLibValue;
extern __thread int g_nLibThreadValue;
int lib_constructed( void );
int lib_add( int a, int b );
int lib_call( int (*pfFunc)( int ), int nArg );

static int g_nConstructed;

static void __attribute__((constructor)) construct( void )
{
	g_nConstructed = lib_constructed() + 1;
}

/* The plugin calls this one: it is exported with -rdynamic. */
int program_double( int nValue )
{
	return( nValue * 2 );
}

static int triple( int nValue )
{
	return( nValue * 3 );
}

static void *thread_entry( void *pData )
{
	int nBefore = g_nLibThreadValue;

	g_nLibThreadValue = 99;
	return( (void *)(long)nBefore );
}

static void library( void )
{
	printf( "library value %d\n", g_nLibValue );
	g_nLibValue = 8;
	printf( "library value after a write %d\n", lib_add( 0, 0 ) );
	printf( "library function %d\n", lib_add( 20, 22 ) );
	printf( "library calls back %d\n", lib_call( triple, 5 ) );
	printf( "constructors ran in order %d\n", g_nConstructed );
	printf( "strlen through libc.so %d\n", (int)strlen( "dynamic" ) );
}

static void thread_values( void )
{
	pthread_t hThread;
	void *pResult = NULL;

	printf( "library thread value %d\n", g_nLibThreadValue );
	g_nLibThreadValue = 5;
	if ( pthread_create( &hThread, NULL, thread_entry, NULL ) != 0 )
	{
		printf( "pthread_create failed\n" );
		return;
	}
	pthread_join( hThread, &pResult );
	printf( "library thread value in a thread %d\n", (int)(long)pResult );
	printf( "library thread value kept %d\n", g_nLibThreadValue );
}

static sem_t g_sWait;

static void *waiting_thread( void *pData )
{
	sem_wait( &g_sWait );
	return( NULL );
}

/* A second thread is alive while the plugin, which has thread-local data,
 * is loaded: the loader then has to reach every thread.
 */
static void plugin( void )
{
	pthread_t hThread;
	void *pPlugin;
	int (*pfRun)( int );
	int *pnLoaded;
	int *pnThreadValue;

	sem_init( &g_sWait, 0, 0 );
	if ( pthread_create( &hThread, NULL, waiting_thread, NULL ) != 0 )
	{
		printf( "pthread_create failed\n" );
		return;
	}
	pPlugin = dlopen( "/test/dynamic_plugin.so", RTLD_NOW );
	if ( pPlugin == NULL )
	{
		printf( "dlopen failed: %s\n", dlerror() );
		return;
	}
	pfRun = (int (*)( int ))dlsym( pPlugin, "plugin_run" );
	pnLoaded = (int *)dlsym( pPlugin, "g_nPluginLoaded" );
	if ( pfRun == NULL || pnLoaded == NULL )
	{
		printf( "dlsym failed: %s\n", dlerror() );
		return;
	}
	printf( "plugin constructor ran %d\n", *pnLoaded );
	printf( "plugin function %d\n", pfRun( 10 ) );
	pnThreadValue = (int *)dlsym( pPlugin, "g_nPluginThreadValue" );
	printf( "plugin thread value %d\n", pnThreadValue != NULL ? *pnThreadValue : -1 );
	printf( "missing symbol %s\n", dlsym( pPlugin, "no_such_symbol" ) == NULL ? "not found" : "found" );
	printf( "dlclose %d\n", dlclose( pPlugin ) );
	sem_post( &g_sWait );
	printf( "waiting thread joined %d\n", pthread_join( hThread, NULL ) );
	printf( "missing library %s\n", dlopen( "/test/no_such_library.so", RTLD_NOW ) == NULL ? "not opened" : "opened" );
}

int main( int argc, char **argv )
{
	library();
	thread_values();
	plugin();
	printf( "done\n" );
	return( 0 );
}
