/*  libsyllable.so - the highlevel API library for Syllable
 *
 *  This library is free software; you can redistribute it and/or
 *  modify it under the terms of version 2 of the GNU Library
 *  General Public License as published by the Free Software
 *  Foundation.
 *
 *  This library is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *  Library General Public License for more details.
 */

#include <errno.h>
#include <grp.h>
#include <pthread.h>
#include <pwd.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <util/admin.h>

/* the requests and answers, which the service in init/ reads too */
#include <admin.h>

using namespace os;

class Admin::Private
{
public:
	Private()
	{
		m_nFile = -1;
		m_bProven = false;
		m_nCopies = 1;
		pthread_mutex_init( &m_hLock, NULL );
	}

	~Private()
	{
		if( m_nFile >= 0 )
			close( m_nFile );
		pthread_mutex_destroy( &m_hLock );
	}

	Private* Share()
	{
		__atomic_add_fetch( &m_nCopies, 1, __ATOMIC_RELAXED );
		return( this );
	}

	void Leave()
	{
		if( __atomic_sub_fetch( &m_nCopies, 1, __ATOMIC_ACQ_REL ) == 0 )
			delete this;
	}

	int Connect()
	{
		struct sockaddr_un sAddress;

		memset( &sAddress, 0, sizeof( sAddress ) );
		sAddress.sun_family = AF_UNIX;
		strcpy( sAddress.sun_path, ADMIN_SOCKET );
		m_nFile = socket( AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0 );
		if( m_nFile < 0 )
			return( -1 );
		if( connect( m_nFile, ( struct sockaddr* )&sAddress, sizeof( sAddress ) ) < 0 )
		{
			int nError = errno;

			close( m_nFile );
			m_nFile = -1;
			errno = nError;
			return( -1 );
		}
		return( 0 );
	}

	int Transfer( void* pData, size_t nSize, bool bSend )
	{
		char* p = ( char* )pData;

		while( nSize > 0 )
		{
			ssize_t nDone = bSend ? send( m_nFile, p, nSize, MSG_NOSIGNAL ) : recv( m_nFile, p, nSize, 0 );

			if( nDone == 0 )
				errno = EPIPE;
			if( nDone <= 0 )
			{
				if( nDone < 0 && errno == EINTR )
					continue;
				return( -1 );
			}
			p += nDone;
			nSize -= nDone;
		}
		return( 0 );
	}

	/* One request at a time on the connection, whichever thread asks */
	status_t Ask( int nTask, bigtime_t nTime, const String& cText )
	{
		pthread_mutex_lock( &m_hLock );
		status_t nResult = DoAsk( nTask, nTime, cText );
		int nError = errno;

		pthread_mutex_unlock( &m_hLock );
		errno = nError;
		return( nResult );
	}

	status_t DoAsk( int nTask, bigtime_t nTime, const String& cText )
	{
		struct admin_request sRequest;
		struct admin_reply sReply;
		int nError = 0;

		if( cText.size() >= ADMIN_TEXT )
		{
			errno = EINVAL;
			return( -1 );
		}
		memset( &sRequest, 0, sizeof( sRequest ) );
		sRequest.ar_nTask = nTask;
		sRequest.ar_nTime = nTime;
		memcpy( sRequest.ar_zText, cText.c_str(), cText.size() );
		/* on a new connection once more, should the service have ended
		   with the old one: a task then asks for the proof again */
		for( int nTry = 0; nTry < 2; ++nTry )
		{
			if( m_nFile < 0 && Connect() < 0 )
			{
				nError = errno;
				break;
			}
			if( Transfer( &sRequest, sizeof( sRequest ), true ) == 0 &&
			    Transfer( &sReply, sizeof( sReply ), false ) == 0 )
			{
				nError = sReply.ar_nError;
				break;
			}
			nError = errno;
			close( m_nFile );
			m_nFile = -1;
			m_bProven = false;
		}
		explicit_bzero( &sRequest, sizeof( sRequest ) );
		if( nError != 0 )
		{
			errno = nError;
			return( -1 );
		}
		return( 0 );
	}

	/* A task: when the service asks for the proof, it has none, as after a
	   new start */
	status_t Task( int nTask, bigtime_t nTime, const String& cText )
	{
		status_t nResult = Ask( nTask, nTime, cText );

		if( nResult < 0 && errno == EACCES )
			m_bProven = false;
		return( nResult );
	}

	int m_nFile;
	bool m_bProven;
	int m_nCopies;
	pthread_mutex_t m_hLock;
};

Admin::Admin()
{
	m = new Private;
}

/** A copy that shares the connection, and the proof, with cAdmin.
 *****************************************************************************/
Admin::Admin( const Admin& cAdmin )
{
	m = cAdmin.m->Share();
}

Admin::~Admin()
{
	m->Leave();
}

Admin& Admin::operator=( const Admin& cAdmin )
{
	Private* pcOld = m;

	m = cAdmin.m->Share();
	pcOld->Leave();
	return( *this );
}

/** Whether the user of the program is an administrator.
 * \par Description:
 *	Root is one, and so is a user in the group wheel, as the service
 *	decides it.
 *****************************************************************************/
bool Admin::IsAdministrator()
{
	struct passwd* psUser = getpwuid( getuid() );
	struct group* psGroup = getgrnam( ADMIN_GROUP );

	if( getuid() == 0 )
		return( true );
	if( psUser == NULL || psGroup == NULL )
		return( false );
	if( psUser->pw_gid == psGroup->gr_gid )
		return( true );
	for( char** ppzMember = psGroup->gr_mem; *ppzMember != NULL; ++ppzMember )
	{
		if( strcmp( *ppzMember, psUser->pw_name ) == 0 )
			return( true );
	}
	return( false );
}

/** Whether the user has proven who they are, or is root, who needs no proof.
 *****************************************************************************/
bool Admin::HasProof() const
{
	return( m->m_bProven || getuid() == 0 );
}

/** Proves who the user is, with their own password.
 * \par Description:
 *	A wrong password is answered after two seconds, with EACCES.
 *****************************************************************************/
status_t Admin::Prove( const String& cPassword )
{
	if( m->Ask( ADMIN_PROVE, 0, cPassword ) < 0 )
		return( -1 );
	m->m_bProven = true;
	return( 0 );
}

/** Sets the time of the system and of the battery-backed clock.
 * \param nTime the time in microseconds since 1970-01-01 UTC, before 2070.
 *****************************************************************************/
status_t Admin::SetTime( bigtime_t nTime )
{
	return( m->Task( ADMIN_SET_TIME, nTime, "" ) );
}

/** Sets the time zone of the system.
 * \param cZone the name of a time zone in /usr/share/zoneinfo, such as
 *	"Europe/Berlin".
 *****************************************************************************/
status_t Admin::SetTimeZone( const String& cZone )
{
	return( m->Task( ADMIN_SET_TIME_ZONE, 0, cZone ) );
}
