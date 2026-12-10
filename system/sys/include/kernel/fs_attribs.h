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

#ifndef __F_KERNEL_ATTRIBS_H__
#define __F_KERNEL_ATTRIBS_H__

#include <kernel/types.h>
#include <syllable/fs_attribs.h>
#include <posix/dirent.h>

struct index_info
{
    int	   ii_type;		/* Data type */
    off_t  ii_size;		/* Bytes used by index directory */
    time_t ii_mtime;	/* Modification time */
    time_t ii_ctime;	/* Creation time */
    uid_t  ii_uid;		/* User id of index owner */
    gid_t  ii_gid;		/* Group id of index owner */
};

/* A query finds the files of a volume by their attributes. It is a list of
 * terms, each an attribute compared with a value. The terms up to the next
 * one with qt_or set are a group, and a file is found when every term of
 * one group holds. Each group needs a term, not QUERY_NE, whose attribute
 * has an index of the value's type: the files are taken from that index.
 * The C library has the same structures in <syllable/filesystem.h>.
 */
enum { QUERY_EQ, QUERY_NE, QUERY_LT, QUERY_LE, QUERY_GT, QUERY_GE };

#define QUERY_MAX_TERMS	16

struct query_term
{
    const char* qt_name;	/* The attribute */
    const void* qt_value;	/* What it is compared with */
    int		qt_size;	/* Size of qt_value */
    int		qt_type;	/* ATTR_TYPE_*: the term holds for attributes of this type only, but for int32 and int64 */
    int		qt_op;		/* QUERY_* */
    int		qt_or;		/* Not 0: the first term of a group */
};

/* Where a query is: all zero before the first call, and the file system's
 * to change. */
struct query_cursor
{
    int		qc_group;
    int		qc_key_size;
    char	qc_key[256];
};

int write_attr( WriteAttrParams_s* psParams );
int read_attr( WriteAttrParams_s* psParams );

/* Kernel attributes API */
int open_attrdir( int nFile );
int close_attrdir( int nFile );
int rewind_attrdir( int nFile );
int read_attrdir( int nFile, struct kernel_dirent* psBuffer, int nCount );

#endif /* __F_KERNEL_ATTRIBS_H__ */
