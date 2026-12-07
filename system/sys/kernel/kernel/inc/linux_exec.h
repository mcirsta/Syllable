/*
 *  The Syllable kernel
 *  Loading of programs that use the Linux-shaped system calls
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

#ifndef __F_INC_LINUX_EXEC_H__
#define __F_INC_LINUX_EXEC_H__

#include <kernel/types.h>

/* A Linux program that load_linux_program() has mapped */
typedef struct
{
	uint32 lp_nEntry;		/* where it starts: in the interpreter, if it has one */
	uint32 lp_nProgramEntry;	/* the entry point of the program itself */
	uint32 lp_nHeaders;		/* its program headers in memory, 0 if they are not mapped */
	uint32 lp_nHeaderSize;
	uint32 lp_nHeaderCount;
	uint32 lp_nInterpreterBase;	/* where the interpreter was mapped, 0 if there is none */
} LinuxProgram_s;

int load_linux_program( const char *pzPath, LinuxProgram_s *psProgram );

#endif /* __F_INC_LINUX_EXEC_H__ */
