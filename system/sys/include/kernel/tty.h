/*
 *  The Syllable kernel
 *  Terminals: the behaviour that pseudo terminals and terminal devices share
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

#ifndef __F_KERNEL_TTY_H__
#define __F_KERNEL_TTY_H__

#include <kernel/types.h>
#include <kernel/filesystem.h>
#include <posix/termios.h>

/*
 * A terminal sits between the programs that use it and the device behind
 * it: the master side of a pseudo terminal, or a serial port.
 *
 *   device  --tty_input()-->  input queue  --tty_read()-->   programs
 *   device  <--to_write()--   output       <--tty_write()--  programs
 *
 * The terminal edits the input line, echoes, sends the signals of the
 * interrupt keys to the foreground process group, and converts line ends,
 * all as the modes (struct termios) say.
 */

typedef struct Tty Tty_s;

typedef struct
{
	/* Takes output for the device. Returns the number of bytes taken or an
	   error. With O_NONBLOCK in nFlags it must not wait. */
	int ( *to_write )( void *pData, const char *pzBuf, size_t nLen, int nFlags );
	/* The start key ended a stop of the output (tty_output_stopped()).
	   May be NULL. */
	void ( *to_start )( void *pData );
	/* The modes are about to change; an error refuses them. May be NULL. */
	int ( *to_set_termios )( void *pData, const struct termios *psTermios );
} TtyOperations_s;

Tty_s *tty_create( const TtyOperations_s *psOps, void *pData );
void tty_delete( Tty_s *psTty );

/* A program opened the file (nDevNum, nInode) of the terminal. */
void tty_open( Tty_s *psTty, kdev_t nDevNum, ino_t nInode, int nMode );
/* The device is gone: readers get what is left, then EIO. */
void tty_hangup( Tty_s *psTty );

/* For the programs */
int tty_read( Tty_s *psTty, char *pzBuf, size_t nLen, int nFlags );
int tty_write( Tty_s *psTty, const char *pzBuf, size_t nLen, int nFlags );
/* Returns -ENOIOCTLCMD for what is not a call of the terminal. */
int tty_ioctl( Tty_s *psTty, int nCmd, void *pBuf, bool bFromKernel );
void tty_add_read_select( Tty_s *psTty, SelectRequest_s *psReq );
void tty_rem_read_select( Tty_s *psTty, SelectRequest_s *psReq );

/* For the device. tty_input() must not be called from an interrupt. */
int tty_input( Tty_s *psTty, const char *pzBuf, size_t nLen, int nFlags );
bool tty_output_stopped( Tty_s *psTty );
/* Select for space in the input queue */
void tty_add_space_select( Tty_s *psTty, SelectRequest_s *psReq );
void tty_rem_space_select( Tty_s *psTty, SelectRequest_s *psReq );

#endif /* __F_KERNEL_TTY_H__ */
