/*
 *  The AtheOS kernel
 *  Copyright (C) 1999 - 2000 Kurt Skauen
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

#ifndef __F_SWAP_H__
#define __F_SWAP_H__

#include <kernel/types.h>

#ifdef __cplusplus
extern "C"
{
#if 0
}				/*make emacs indention work */
#endif
#endif

typedef struct
{
	uint32 si_nTotSize;
	uint32 si_nFreeSize;
	int si_nPageIn;
	int si_nPageOut;
} SwapInfo_s;


#define SWAP_RESERVE 512 /* 2 MiB for kernel allocations and disk I/O */
#define SWAP_TAG 0x80000000U
extern bool g_bSwapReady;
extern int g_nSwapIO;
extern int g_nSwapLow;
void shutdown_swapper( void );
void init_swapper( void );
void dup_swap_page( uint32_t nEntry );
void free_swap_page( uint32_t nEntry );
int swap_in( MemArea_s *psArea, uintptr_t nAddress );
int prepare_swap_clone( MemArea_s *psArea );
void wait_for_swap( void );
void request_swap( uintptr_t nAddress );

int get_swap_info( SwapInfo_s * psInfo );

#ifdef __cplusplus
}
#endif

#endif /* __F_SWAP_H__ */
