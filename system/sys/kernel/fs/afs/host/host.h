/* The afs driver in a program on the build host: what the two halves of such
 * a program say to each other.
 *
 * One half is the driver itself with kernel_shim.c, built as kernel code
 * with the kernel's headers. The other is the program, built with the C
 * library. Their headers do not go together, so only C's own types are
 * used here. Errors are negative numbers of the kernel's errno.
 */
#ifndef __F_AFS_HOST_H__
#define __F_AFS_HOST_H__

/* From the program (host_io.c), for the shim. */
int host_open( const char *pzPath, int bWrite );
void host_close( int nFile );
long long host_size( int nFile );
int host_pread( int nFile, void *pBuffer, unsigned nSize, long long nPos );
int host_pwrite( int nFile, const void *pBuffer, unsigned nSize, long long nPos );
void *host_alloc( unsigned nSize );	/* zeroed */
void host_free( void *pBlock );
long long host_time( void );	/* microseconds since 1970 */
void host_message( const char *pzText );	/* a line the driver logs */
void host_report( const char *pzText );	/* a line of what fsck.afs found */
void host_exit( int nCode );

/* From the shim, for the program. One volume and, of each kind, one open
 * file and one open directory at a time. Paths start at the volume's root
 * and links in them are not followed.
 */
struct afsh_stat
{
	int nMode;
	int nUid;
	int nGid;
	long long nSize;
	long long nMTime;	/* seconds since 1970 */
};

int afsh_format( const char *pzImage, const char *pzName );
int afsh_mount( const char *pzImage, int bReadOnly );
int afsh_unmount( void );
void afsh_owner( int nUid, int nGid );	/* of what is made from here on */
int afsh_mkdir( const char *pzPath, int nMode );
int afsh_symlink( const char *pzPath, const char *pzTarget );
int afsh_create( const char *pzPath, int nMode );
int afsh_open( const char *pzPath );
int afsh_write( const void *pBuffer, unsigned nSize );
int afsh_read( void *pBuffer, unsigned nSize );
int afsh_close( void );
int afsh_stat( const char *pzPath, struct afsh_stat *psStat );
int afsh_set( const char *pzPath, int nMode, long long nMTime );
int afsh_readlink( const char *pzPath, char *pzBuffer, unsigned nSize );
/* Attributes, as bytes: one that is written has no type, and the type of
 * one that is read is not given. */
int afsh_set_attr( const char *pzPath, const char *pzName, const void *pValue, unsigned nSize );
int afsh_list_attrs( const char *pzPath, char *pzNames, unsigned nSize );	/* names with their zeros: their size */
int afsh_get_attr( const char *pzPath, const char *pzName, void *pValue, unsigned nSize );	/* the size */
int afsh_opendir( const char *pzPath );
int afsh_readdir( char *pzName, unsigned nSize );	/* 1: a name, 0: no more */
int afsh_closedir( void );
const char *afsh_error( int nError );

/* The check of a volume, which is not the driver's code (check.c). */
int afsh_check( const char *pzImage, long long nBase, int bRepair, int *pbUnnamed, int *pbIndexes );
/* On the mounted volume: gives each file that is without it its name in the
 * inode, and with bIndexes puts into the indexes the values that files
 * have and the indexes do not. Counts what it added. */
int afsh_fill( int bIndexes, long long *pnNames, long long *pnValues );

#endif
