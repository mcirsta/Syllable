/*
 *  The AtheOS kernel
 *  Copyright (C) 1999 - 2001 Kurt Skauen
 *
 *  This program is free software; you can redistribute it and/or
 *  modify it under the terms of version 2 of the GNU Library
 *  General Public License as published by the Free Software
 *  Foundation.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#ifndef	__F_ATHEOS_FILESYSTEM_H__
#define	__F_ATHEOS_FILESYSTEM_H__

#include <atheos/types.h>
#include <syllable/filesystem.h>
#include <atheos/fs_attribs.h>

#include <posix/types.h>
#include <posix/stat.h>
#include <posix/dirent.h>
#include <posix/fcntl.h>
#include <posix/uio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* NOTE: One less than max int64 to avoid arithmetic overflow in later expressions */
#define MAX_FILE_OFFSET ((uint64)(1LL<<63) - 2)

typedef unsigned int kdev_t;

/* Flags passed to mount() */
#define MNTF_READONLY	0x01	/* Disable write operations */
#define MNTF_DIRECT		0x02	/* Do not use caching device I/O operations */

#define FSINFO_VERSION	1

status_t get_fs_info( int nFile, fs_info* psInfo );
status_t probe_fs( const char* pzDevicePath, fs_info* psInfo );

int 	 watch_node( int nNode, int nPort, uint32 nFlags, void* pDate );
status_t delete_node_monitor( int nMonitor );

/* Misc. FS functions */
status_t get_directory_path( int nFD, char* pzBuffer, int nBufLen );

int get_mount_point_count(void);
int get_mount_point( int nIndex, char* pzBuffer, int nBufLen );

int	get_system_path( char* pzBuffer, int nBufLen );

enum { IMGFILE_BIN_DIR = -2 };
int open_image_file( int nImageID );

int initialize_fs( const char* pzDevPath, const char* pzFsType, const char* pzVolName, void* pArgs, int nArgLen );
int mount( const char* pzDevName, const char* pzDirName, const char* pzFSName, int nFlags, const void* pData );
int unmount( const char* pzPath, bool bForce );

int freadlink( int nFile, char* pzBuffer, size_t nBufSize );

/* Directory relative OPs */
int based_open( int nRootFD, const char *pzPath, int nFlags, ... );
int based_symlink( int nDir, const char* pzSrc, const char* pzDst );
int based_mkdir( int nDir, const char* pzPath, mode_t nMode );
int based_rmdir( int nDir, const char* pzPath );
int based_unlink( int nDir, const char* pzPath );

/* Extended OPs */
ssize_t	read_pos( int nFile, off_t nPos, void* pBuffer, size_t nLength );
ssize_t	write_pos( int nFile, off_t nPos, const void* pBuffer, size_t nLength );

ssize_t	readv_pos( int nFile, off_t nPos, const struct iovec* psVector, int nCount );
ssize_t	writev_pos( int nFile, off_t nPos, const struct iovec* psVector, int nCount );

#ifdef __cplusplus
}
#endif

#endif	/*	__F_ATHEOS_FILESYSTEM_H__	*/
