/*
 *  The Syllable kernel
 *  Syllable's own system calls, for the programs that have Linux's calls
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

/*
 * The calls that Linux does not have: message ports, areas, the types of
 * attributes, indexes, node monitors, volumes and the like. A program that has Linux's calls
 * (linux_calls.c) has these too. Their numbers start at 4096, where Linux's
 * own will not come: the number of a call is its place in the table below
 * plus 4096, and once given it is never changed. The C library has their
 * functions in src/syllable, with the names Syllable has always had, and
 * their numbers as SYS_syllable_* in src/syllable/syscall_syllable.h, apart
 * from Linux's. docs/system-calls.md tells the two kinds apart.
 */

#include <kernel/types.h>
#include <posix/errno.h>
#include <kernel/areas.h>
#include <kernel/msgport.h>
#include <kernel/filesystem.h>
#include <kernel/fs_attribs.h>
#include <atheos/fs_attribs.h>
#include <posix/fcntl.h>
#include <kernel/sysinfo.h>
#include <kernel/threads.h>
#include <kernel/pci.h>

#include <inc/syllable_calls.h>

int sys_initialize_fs( const char *pzDevPath, const char *pzFsType, const char *pzVolName, void *pArgs, int nArgLen );
int sys_stat_attr( int nFile, const char *pzName, struct attr_info *psBuffer );
int sys_write_attr( WriteAttrParams_s * psParams );
int sys_remove_attr( int nFile, const char *pzName );
int sys_create_index( const char *pzVolume, const char *pzName, int nType, int nFlags );
int sys_remove_index( const char *pzVolume, const char *pzName );
int sys_stat_index( const char *pzVolume, const char *pzName, struct index_info *psBuffer );
int sys_list_indexes( const char *pzVolume, char *pzList, size_t nSize );
int sys_query( const char *pzVolume, const struct query_term *pasTerms, int nCount, struct query_cursor *psCursor, char *pBuffer, size_t nSize );
int sys_watch_node( int nNode, int nPort, uint32 nFlags, void *pData );
status_t sys_delete_node_monitor( int nMonitor );
int sys_get_mount_point_count( void );
int sys_get_mount_point( int nIndex, char *pzBuffer, int nBufLen );
status_t sys_get_fs_info( int nVersion, int nFile, fs_info * psInfo );
status_t sys_get_system_info( system_info * psInfo, int nVersion );
status_t sys_get_thread_info( const thread_id hThread, thread_info * const psInfo );
status_t sys_get_next_thread_info( thread_info * const psInfo );
status_t sys_get_pci_info( PCI_Info_s * psInfo, int nIndex );
status_t sys_get_directory_path( int nFD, char *pzBuffer, int nBufLen );

/* write_attr(): the whole value of an attribute, with a type. One that is
 * there with another type is removed first: the file system keeps the type
 * of an attribute it has.
 */
static int sys_syllable_write_attr( int nFile, const char *pzName, int nType, const void *pBuffer, size_t nLen )
{
	WriteAttrParams_s sParams;
	struct attr_info sInfo;
	int nError;

	if ( sys_stat_attr( nFile, pzName, &sInfo ) >= 0 && sInfo.ai_type != nType )
	{
		nError = sys_remove_attr( nFile, pzName );
		if ( nError < 0 )
		{
			return ( nError );
		}
	}
	sParams.wa_nFile = nFile;
	sParams.wa_pzName = pzName;
	sParams.wa_nFlags = O_TRUNC;
	sParams.wa_nType = nType;
	sParams.wa_pBuffer = ( void * )pBuffer;
	sParams.wa_nPos = 0;
	sParams.wa_nLen = nLen;
	nError = sys_write_attr( &sParams );
	return ( ( nError < 0 ) ? nError : 0 );
}

/* create_index(): the index of the attributes of a name and a type on the
 * volume that a path is on.
 */
static int sys_syllable_create_index( const char *pzVolume, const char *pzName, int nType )
{
	return ( sys_create_index( pzVolume, pzName, nType, 0 ) );
}

/* stat_index(): the type of the attributes an index is of, and its size */
static int sys_syllable_stat_index( const char *pzVolume, const char *pzName, struct attr_info *psInfo )
{
	struct index_info sInfo;
	int nError = sys_stat_index( pzVolume, pzName, &sInfo );

	if ( nError < 0 )
	{
		return ( nError );
	}
	psInfo->ai_size = sInfo.ii_size;
	psInfo->ai_type = sInfo.ii_type;
	return ( 0 );
}

#ifdef SYLLABLE_SWAP_TEST
extern int sys_swap_test( uintptr_t nAddress, int nOperation );
#endif

const void *const g_apSyllableCalls[SYLLABLE_CALL_COUNT] = {
	/* file systems, attributes and indexes */
	[0] = sys_initialize_fs,	/* 4096 */
	[1] = sys_stat_attr,
	[2] = sys_syllable_write_attr,
	[3] = sys_syllable_create_index,
	[4] = sys_remove_index,
	[5] = sys_syllable_stat_index,
	[6] = sys_list_indexes,
	[7] = sys_query,
	/* message ports */
	[8] = sys_create_port,		/* 4104 */
	[9] = sys_delete_port,
	[10] = sys_send_msg,
	[11] = sys_get_msg,
	[12] = sys_raw_send_msg_x,
	[13] = sys_raw_get_msg_x,
	[14] = sys_get_msg_size,
	[15] = sys_get_port_info,
	[16] = sys_get_next_port_info,
	[17] = sys_make_port_public,
	[18] = sys_make_port_private,
	[19] = sys_find_port,
	[20] = sys_get_app_server_port,
	[21] = sys_set_app_server_port,
	/* areas */
	[22] = sys_create_area,		/* 4118 */
	[23] = sys_clone_area,
	[24] = sys_delete_area,
	[25] = sys_remap_area,
	[26] = sys_get_area_info,
	/* node monitors, volumes, the system, threads and PCI */
	[27] = sys_watch_node,		/* 4123 */
	[28] = sys_delete_node_monitor,
	[29] = sys_get_mount_point_count,
	[30] = sys_get_mount_point,
	[31] = sys_get_fs_info,
	[32] = sys_get_system_info,
	[33] = sys_get_thread_info,
	[34] = sys_get_pci_info,
	[35] = sys_get_directory_path,	/* 4131 */
	[36] = sys_get_next_thread_info,
	/* 4133 was grant_area without an access mask. */
	[38] = sys_grant_area,		/* 4134 */
#ifdef SYLLABLE_SWAP_TEST
	[39] = sys_swap_test,
#endif
};
