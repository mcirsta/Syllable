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

#ifndef __F_FS_ATTRIBS_H__
#define __F_FS_ATTRIBS_H__
#include <syllable/filesystem.h>

typedef int fsattr_type;	/* ATTR_TYPE_* */
typedef struct attr_info attr_info_s;

#ifdef __cplusplus
extern "C" {
#endif

/* Parameter block used internally for sys_read_attr() and sys_write_attr(). */
typedef struct
{
    int		wa_nFile;
    const char*	wa_pzName;
    int		wa_nFlags;
    int		wa_nType;
    void*	wa_pBuffer;
    off_t	wa_nPos;
    size_t	wa_nLen;
} WriteAttrParams_s;

#ifndef __KERNEL__

#include <dirent.h>
#include <sys/types.h>

DIR*   open_attrdir( int nFile );
int    close_attrdir( DIR* pDir );
void   rewind_attrdir( DIR* pDir );
struct dirent* read_attrdir( DIR* pDir );

ssize_t write_attr( int nFile, const char *pzAttrName, int nFlags, int nType, const void* pBuffer, off_t nPos, size_t nLen );
ssize_t read_attr( int nFile, const char *pzAttrName, int nType, void* pBuffer, off_t nPos, size_t nLen );

#endif

int remove_attr( int nFile, const char* pzName );
int stat_attr( int nFile, const char* pzName, struct attr_info* psBuffer );

#ifdef __cplusplus
}
#endif

#endif /* __F_FS_ATTRIBS_H__ */
