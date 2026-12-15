/*
 *  aterm - x-term like terminal emulator for AtheOS
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>

#include <algorithm>

#include <gui/window.h>
#include <util/locker.h>

#include "pty.h"
#include "tview.h"

/**
 * The time, for the distance between two drawings or clicks
 */
int64_t get_milliseconds()
{
	struct timespec sTime;

	clock_gettime( CLOCK_MONOTONIC, &sTime );
	return ( sTime.tv_sec * 1000LL + sTime.tv_nsec / 1000000 );
}

Pty::Pty():Thread( "pty", NORMAL_PRIORITY ), m_cLock( "pty_lock" )
{
	m_nMaster = -1;
	m_nSlave = -1;
	m_anWake[0] = m_anWake[1] = -1;
	m_bStop = false;
}

Pty::~Pty()
{
	Stop();
	if( m_nSlave >= 0 )
	{
		close( m_nSlave );
	}
	if( m_nMaster >= 0 )
	{
		close( m_nMaster );
	}
	if( m_anWake[0] >= 0 )
	{
		close( m_anWake[0] );
		close( m_anWake[1] );
	}
}

/**
 * Takes the first pseudo terminal that is free
 *
 * The slave stays open here too: the master cannot be read while no program
 * has the slave open, as before the shell has started.
 */
bool Pty::Open()
{
	char zName[64];
	int i;

	if( pipe2( m_anWake, O_CLOEXEC | O_NONBLOCK ) < 0 )
	{
		return ( false );
	}
	for( i = 0; m_nMaster < 0; ++i )
	{
		snprintf( zName, sizeof( zName ), "/dev/pty/mst/pty%d", i );
		m_nMaster = open( zName, O_RDWR | O_CREAT | O_EXCL | O_NONBLOCK | O_CLOEXEC, 0600 );
		if( m_nMaster < 0 && errno != EEXIST )
		{
			return ( false );
		}
	}
	snprintf( zName, sizeof( zName ), "/dev/pty/slv/pty%d", i - 1 );
	m_nSlave = open( zName, O_RDWR | O_NOCTTY | O_CLOEXEC );
	return ( m_nSlave >= 0 );
}

/**
 * Runs a program on the terminal, which becomes its controlling terminal
 */
pid_t Pty::StartShell( char **apzArgv )
{
	static const int anSignals[] = { SIGHUP, SIGINT, SIGQUIT, SIGALRM, SIGCHLD, SIGTTIN, SIGTTOU, SIGTSTP, SIGPIPE };
	pid_t hShell = fork();

	if( hShell != 0 )
	{
		return ( hShell );
	}

	/* Who started the terminal may ignore some of them, as the loopers do */
	for( int nSignal:anSignals )
	{
		signal( nSignal, SIG_DFL );
	}
	setsid();
	ioctl( m_nSlave, TIOCSCTTY, 0 );

	struct termios sTerm;

	tcgetattr( m_nSlave, &sTerm );
	sTerm.c_oflag |= ONLCR;
	tcsetattr( m_nSlave, TCSANOW, &sTerm );

	dup2( m_nSlave, 0 );
	dup2( m_nSlave, 1 );
	dup2( m_nSlave, 2 );
	for( int i = 3; i < 256; ++i )
	{
		close( i );
	}
	setenv( "TERM", "xterm", true );
	execvp( apzArgv[0], apzArgv );

	/* The window closes when this process ends */
	char nKey;

	printf( "Failed to execute %s: %s\nPress Enter to close the window.\n", apzArgv[0], strerror( errno ) );
	fflush( stdout );
	while( read( 0, &nKey, 1 ) < 0 && errno == EINTR )
		;
	_exit( 1 );
}

void Pty::SetSize( const os::IPoint & cChars, const os::IPoint & cPixels )
{
	struct winsize sWinSize;

	sWinSize.ws_col = cChars.x;
	sWinSize.ws_row = cChars.y;
	sWinSize.ws_xpixel = cPixels.x;
	sWinSize.ws_ypixel = cPixels.y;
	ioctl( m_nMaster, TIOCSWINSZ, &sWinSize );
}

/**
 * Input for the shell
 *
 * Never waits: the caller holds the lock of the window, which the thread needs
 * before it can read on, and the shell may wait for that. What the terminal
 * has no space for is written by the thread.
 */
void Pty::Write( const char *pBuffer, size_t nSize )
{
	os::AutoLocker cLock( &m_cLock );
	bool bWaiting = !m_cPending.empty();

	m_cPending.append( pBuffer, nSize );
	if( !bWaiting )
	{
		WritePending();
		if( !m_cPending.empty() )
		{
			Wake();
		}
	}
}

void Pty::Write( const char *pzString )
{
	Write( pzString, strlen( pzString ) );
}

/**
 * Writes as much as the terminal takes now; m_cLock is held
 */
void Pty::WritePending()
{
	ssize_t nWritten = write( m_nMaster, m_cPending.data(), m_cPending.size() );

	if( nWritten > 0 )
	{
		m_cPending.erase( 0, nWritten );
	}
	else if( nWritten < 0 && errno != EAGAIN && errno != EINTR )
	{
		m_cPending.clear();
	}
}

void Pty::Wake()
{
	char nByte = 0;

	/* A full pipe wakes the thread as well */
	if( write( m_anWake[1], &nByte, 1 ) < 0 )
	{
		return;
	}
}

/**
 * Ends the thread and waits for it. The caller must not hold the lock of the
 * window.
 */
void Pty::Stop()
{
	m_cLock.Lock();
	m_bStop = true;
	m_cLock.Unlock();
	Wake();
	WaitFor();
}

int32_t Pty::Run()
{
	char zBuffer[4096];
	int64_t nNextDraw = 0;
	bool bDraw = false;	/* the view has something that is not drawn */

	for( ;; )
	{
		struct pollfd asFiles[2] = { {m_anWake[0], POLLIN, 0}, {m_nMaster, POLLIN, 0} };
		int nTimeout = -1;

		m_cLock.Lock();
		if( m_bStop )
		{
			m_cLock.Unlock();
			return ( 0 );
		}
		if( !m_cPending.empty() )
		{
			asFiles[1].events |= POLLOUT;
		}
		m_cLock.Unlock();

		if( bDraw )
		{
			nTimeout = std::max( nNextDraw - get_milliseconds(), ( int64_t )0 );
		}
		if( poll( asFiles, 2, nTimeout ) < 0 && errno != EINTR )
		{
			fprintf( stderr, "aterm: poll: %s\n", strerror( errno ) );
			return ( 1 );
		}
		if( asFiles[0].revents != 0 )
		{
			while( read( m_anWake[0], zBuffer, sizeof( zBuffer ) ) > 0 )
				;
		}
		if( asFiles[1].revents & POLLOUT )
		{
			os::AutoLocker cLock( &m_cLock );

			WritePending();
		}

		ssize_t nBytes = 0;

		if( asFiles[1].revents & ( POLLIN | POLLHUP | POLLERR ) )
		{
			nBytes = read( m_nMaster, zBuffer, sizeof( zBuffer ) );
		}
		if( nBytes > 0 || ( bDraw && get_milliseconds() >= nNextDraw ) )
		{
			g_pcWindow->Lock();
			if( nBytes > 0 )
			{
				g_pcTermView->Write( zBuffer, nBytes );
				bDraw = true;
			}
			if( get_milliseconds() >= nNextDraw )
			{
				g_pcTermView->RefreshDisplay();
				bDraw = false;
				nNextDraw = get_milliseconds() + DRAW_INTERVAL;
			}
			g_pcWindow->Unlock();
		}
	}
}
