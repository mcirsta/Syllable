/*
 *  The Syllable kernel
 *  Calls of the kernel that need the registers of their caller saved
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

#ifndef __F_INC_FRAME_CALL_H__
#define __F_INC_FRAME_CALL_H__

/* For inline assembly: calls one of the entries below (syscall.s), which
 * saves the registers as an interrupt does, SysCallRegs_s, and gives the
 * function behind it a pointer to them. The arguments go in the registers
 * a system call has them in, the result comes in eax.
 *	_frame_fork	ebx: the name of the new process
 *	_frame_execve	ebx: the path, ecx: the arguments, edx: the environment
 *	_frame_call_v86	ebx: the registers for virtual 8086 mode
 */
#define FRAME_CALL( entry )	"pushfl\n\t" "pushl %%cs\n\t" "call " #entry "\n\t"

#endif /* __F_INC_FRAME_CALL_H__ */
