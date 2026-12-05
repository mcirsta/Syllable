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

#include <kernel/types.h>
#include <kernel/time.h>
#include <macros.h>

#include <inc/sysbase.h>

/** Converts seconds since 1970-01-01 00:00:00 to a Gregorian date and time.
 * The inverse of ClockToSec(): tm_mday and tm_mon start at 0.
 */
void SecToClock( uint32 lSecs, ClockTime_s * psTime )
{
	uint32 nTime = lSecs % 86400;
	/* Count days from 0000-03-01, so the leap day is the last day of a year,
	   then split them into 400-year eras of 146097 days. */
	uint32 nDays = lSecs / 86400 + 719468;
	uint32 nEra = nDays / 146097;
	uint32 nDayOfEra = nDays % 146097;
	uint32 nYearOfEra = ( nDayOfEra - nDayOfEra / 1460 + nDayOfEra / 36524 - nDayOfEra / 146096 ) / 365;
	uint32 nDayOfYear = nDayOfEra - ( 365 * nYearOfEra + nYearOfEra / 4 - nYearOfEra / 100 );
	uint32 nMonth = ( 5 * nDayOfYear + 2 ) / 153;	/* 0 = March */
	uint32 nYear = nEra * 400 + nYearOfEra;

	psTime->tm_sec = nTime % 60;
	psTime->tm_min = nTime / 60 % 60;
	psTime->tm_hour = nTime / 3600;
	psTime->tm_mday = nDayOfYear - ( 153 * nMonth + 2 ) / 5;
	if ( nMonth < 10 )
	{
		psTime->tm_mon = nMonth + 2;
	}
	else
	{
		psTime->tm_mon = nMonth - 10;
		nYear++;
	}
	psTime->tm_year = nYear - 1900;
}

/** Converts Gregorian date to seconds since 1970-01-01 00:00:00.
 * Assumes input in normal date format, i.e. 1980-12-31 23:59:59
 * => year=1980, mon=12, day=31, hour=23, min=59, sec=59.
 *
 * \par [For the Julian calendar (which was used in Russia before 1917,
 * Britain & colonies before 1752, anywhere else before 1582,
 * and is still in use by some communities) leave out the
 * -year/100+year/400 terms, and add 10.]
 *
 * \par This algorithm was first published by Gauss (I think).
 *
 * \par WARNING: this function will overflow on 2106-02-07 06:28:16 on
 * machines were long is 32-bit! (However, as time_t is signed, we
 * will already get problems at other places on 2038-01-19 03:14:08)
 */
uint32 ClockToSec( ClockTime_s * psTime )
{
	uint32 year = psTime->tm_year + 1900;
	uint32 mon = psTime->tm_mon + 1;
	uint32 day = psTime->tm_mday + 1;
	uint32 hour = psTime->tm_hour;
	uint32 min = psTime->tm_min;
	uint32 sec = psTime->tm_sec;

	if ( 0 >= ( int )( mon -= 2 ) )	/* 1..12 -> 11,12,1..10 */
	{
		mon += 12;	/* Puts Feb last since it has leap day */
		year -= 1;
	}

	return ( ( ( ( uint32 )( year / 4 - year / 100 + year / 400 + 367 * mon / 12 + day ) + year * 365 - 719499 ) * 24 + hour	/* now have hours               */
		 ) * 60 + min	/* now have minutes     */
		 ) * 60 + sec;	/* finally seconds      */
}

uint32 sys_GetTime( ClockTime_s * psTime )
{
	if ( NULL != psTime )
	{
		SecToClock( ( uint32 )( g_sSysBase.ex_nRealTime / 1000000 ), psTime );
	}

/*	SecToClock( ClockToSec( psTime ), psTime );	*/
	return ( ( uint32 )( g_sSysBase.ex_nRealTime / 1000000 ) );
}

uint32 sys_SetTime( ClockTime_s * psTime )
{
	g_sSysBase.ex_nRealTime = ( ( uint64 )ClockToSec( psTime ) ) * 1000000;
	return ( 0 );
}
