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

#ifndef __F_NET_SIOCTL_H__
#define __F_NET_SIOCTL_H__

/* Socket I/O control calls, with Linux's numbers */

/* Routing table calls */
#define SIOCADDRT			0x890B		/* add routing table entry	*/
#define SIOCDELRT			0x890C		/* delete routing table entry	*/

/* Network interface calls */
#define SIOC_FIRST_IF		0x8910
#define SIOC_LAST_IF		0x894F

#define SIOCGIFNAME			0x8910		/* get iface name		*/
#define SIOCGIFCONF			0x8912		/* get iface list		*/
#define SIOCGIFFLAGS		0x8913		/* get flags			*/
#define SIOCSIFFLAGS		0x8914		/* set flags			*/
#define SIOCGIFADDR			0x8915		/* get PA address		*/
#define SIOCSIFADDR			0x8916		/* set PA address		*/
#define SIOCGIFDSTADDR		0x8917		/* get remote PA address	*/
#define SIOCSIFDSTADDR		0x8918		/* set remote PA address	*/
#define SIOCGIFBRDADDR		0x8919		/* get broadcast PA address	*/
#define SIOCSIFBRDADDR		0x891A		/* set broadcast PA address	*/
#define SIOCGIFNETMASK		0x891B		/* get network PA mask		*/
#define SIOCSIFNETMASK		0x891C		/* set network PA mask		*/
#define SIOCGIFMTU			0x8921		/* get MTU size			*/
#define SIOCSIFMTU			0x8922		/* set MTU size			*/
#define SIOCSIFHWADDR		0x8924		/* set hardware address 	*/
#define SIOCGIFHWADDR		0x8927		/* Get hardware address		*/
#define SIOCGIFINDEX		0x8933		/* name -> if_index mapping	*/

/* Device private ioctl calls: 16 that each driver uses as it likes */
#define SIOCDEVPRIVATE 		0x89F0	/* to 89FF */

/* Not for programs: from the kernel to the driver of an ethernet card */
#define SIOC_ETH_START		0x89370000
#define SIOC_ETH_STOP		0x89370001

#endif /* __F_NET_SIOCTL_H__ */
