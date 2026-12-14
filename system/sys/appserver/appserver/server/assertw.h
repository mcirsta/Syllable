/* A check that only warns: the condition, where it is and the function on
 * stderr, and the server goes on, as <macros.h> had it */
#ifndef __F_APPSERVER_ASSERTW_H__
#define __F_APPSERVER_ASSERTW_H__

#include <stdio.h>

#define __assertw( expr ) do { if( !( expr ) ) \
	fprintf( stderr, "Assertion failure (" #expr ")\nfile: " __FILE__ " function: %s() line: %d\n", \
		__func__, __LINE__ ); } while( 0 )

#endif
