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

	/* What a task is about; what it does not need is empty */
	struct Request
	{
		int nTask;
		bigtime_t nTime = 0;
		String cText;
		String cName;
		String cNew;
		int nValue = 0;
	};

	/* One request at a time on the connection, whichever thread asks */
	status_t Ask( const Request& cRequest )
	{
		pthread_mutex_lock( &m_hLock );
		status_t nResult = DoAsk( cRequest );
		int nError = errno;

		pthread_mutex_unlock( &m_hLock );
		errno = nError;
		return( nResult );
	}

	status_t DoAsk( const Request& cRequest )
	{
		struct admin_request sRequest;
		struct admin_reply sReply;
		int nError = 0;

		if( cRequest.cText.size() >= ADMIN_TEXT || cRequest.cName.size() >= ADMIN_NAME || cRequest.cNew.size() >= ADMIN_TEXT )
		{
			errno = EINVAL;
			return( -1 );
		}
		memset( &sRequest, 0, sizeof( sRequest ) );
		sRequest.ar_nTask = cRequest.nTask;
		sRequest.ar_nValue = cRequest.nValue;
		sRequest.ar_nTime = cRequest.nTime;
		memcpy( sRequest.ar_zText, cRequest.cText.c_str(), cRequest.cText.size() );
		memcpy( sRequest.ar_zName, cRequest.cName.c_str(), cRequest.cName.size() );
		memcpy( sRequest.ar_zNew, cRequest.cNew.c_str(), cRequest.cNew.size() );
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
	status_t Task( const Request& cRequest )
	{
		status_t nResult = Ask( cRequest );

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

	return( getuid() == 0 || ( psUser != NULL && IsAdministrator( psUser->pw_name ) ) );
}

/** Whether another user is an administrator.
 * \param cUser the login name of the user.
 *****************************************************************************/
bool Admin::IsAdministrator( const String& cUser )
{
	struct passwd* psUser = getpwnam( cUser.c_str() );
	struct group* psGroup = getgrnam( ADMIN_GROUP );

	if( psUser != NULL && psUser->pw_uid == 0 )
		return( true );
	if( psUser == NULL || psGroup == NULL )
		return( false );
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
	if( m->Ask( { .nTask = ADMIN_PROVE, .cText = cPassword } ) < 0 )
		return( -1 );
	m->m_bProven = true;
	return( 0 );
}

/** Sets the time of the system and of the battery-backed clock.
 * \param nTime the time in microseconds since 1970-01-01 UTC, before 2070.
 *****************************************************************************/
status_t Admin::SetTime( bigtime_t nTime )
{
	return( m->Task( { .nTask = ADMIN_SET_TIME, .nTime = nTime } ) );
}

/** Sets the time zone of the system.
 * \param cZone the name of a time zone in /usr/share/zoneinfo, such as
 *	"Europe/Berlin".
 *****************************************************************************/
status_t Admin::SetTimeZone( const String& cZone )
{
	return( m->Task( { .nTask = ADMIN_SET_TIME_ZONE, .cText = cZone } ) );
}

/** Adds a user.
 * \par Description:
 *	The home is made when they log in for the first time. It fails with
 *	EEXIST when there is a user or a group of that name.
 * \param cUser the login name: a small letter, then small letters, digits,
 *	"_" and "-", 31 at most.
 * \param cName the full name, without ":".
 * \param cPassword the password, which may not be empty.
 * \param bAdministrator whether they are an administrator.
 *****************************************************************************/
status_t Admin::AddUser( const String& cUser, const String& cName, const String& cPassword, bool bAdministrator )
{
	return( m->Task( { .nTask = ADMIN_ADD_USER, .cText = cName, .cName = cUser, .cNew = cPassword, .nValue = bAdministrator } ) );
}

/** Changes the full name of a user, and whether they are an administrator.
 * \par Description:
 *	It fails with EBUSY when no administrator would be left.
 *****************************************************************************/
status_t Admin::EditUser( const String& cUser, const String& cName, bool bAdministrator )
{
	return( m->Task( { .nTask = ADMIN_EDIT_USER, .cText = cName, .cName = cUser, .nValue = bAdministrator } ) );
}

/** Deletes a user, whose files stay.
 * \par Description:
 *	It fails with EBUSY for the user of the program and for the last
 *	administrator. A new user of the same name gets the files.
 *****************************************************************************/
status_t Admin::DeleteUser( const String& cUser )
{
	return( m->Task( { .nTask = ADMIN_DELETE_USER, .cName = cUser } ) );
}

/** Gives a user, or root, a new password.
 *****************************************************************************/
status_t Admin::SetPassword( const String& cUser, const String& cPassword )
{
	return( m->Task( { .nTask = ADMIN_SET_PASSWORD, .cName = cUser, .cNew = cPassword } ) );
}

/** Changes the password of the user of the program.
 * \par Description:
 *	Everyone may do so, without a proof before it. When cOld is not the
 *	password, it fails with EACCES after two seconds.
 *****************************************************************************/
status_t Admin::ChangePassword( const String& cOld, const String& cNew )
{
	return( m->Ask( { .nTask = ADMIN_CHANGE_PASSWORD, .cText = cOld, .cNew = cNew } ) );
}

/** Has a network card get its address from the network.
 * \par Description:
 *	The card uses the new settings at once, and after each start of the
 *	system. The answer does not wait for the address, which can take a while.
 *	It fails with ENODEV when there is no such card, and with EIO when the
 *	card has the settings but could not use them.
 * \param cCard the name of the card, such as "eth0".
 * \param bUsed whether the card is used at all.
 *****************************************************************************/
status_t Admin::SetNetworkCard( const String& cCard, bool bUsed )
{
	return( m->Task( { .nTask = ADMIN_SET_CARD, .cName = cCard, .nValue = ADMIN_CARD_DHCP | ( bUsed ? ADMIN_CARD_USED : 0 ) } ) );
}

/** Gives a network card a fixed address.
 * \par Description:
 *	It fails as the function above does, and with EINVAL when the address
 *	or the gateway is not one of a computer in the network of the mask.
 * \param cAddress the address, such as "192.168.1.5". It and the mask may be
 *	"" for a card that is not used.
 * \param cMask the mask of its network, such as "255.255.255.0".
 * \param cGateway the way out of that network, or "" when there is none.
 *****************************************************************************/
status_t Admin::SetNetworkCard( const String& cCard, bool bUsed, const String& cAddress, const String& cMask, const String& cGateway )
{
	const String cNone( "0.0.0.0" );

	return( m->Task( { .nTask = ADMIN_SET_CARD,
			   .cText = ( cAddress == "" ? cNone : cAddress ) + " " + ( cMask == "" ? cNone : cMask ) + " " + cGateway, .cName = cCard,
			   .nValue = bUsed ? ADMIN_CARD_USED : 0 } ) );
}

/** Gives the computer another name.
 * \param cName letters, digits and "-", 63 at most.
 *****************************************************************************/
status_t Admin::SetHostName( const String& cName )
{
	return( m->Task( { .nTask = ADMIN_SET_HOST_NAME, .cText = cName } ) );
}

/** Sets which servers are asked for the addresses of names.
 * \param cServers up to 3 addresses, divided by blanks.
 * \param cDomain the domain in which names without a dot are looked for, or
 *	"". When both are "", the servers and the domain are those that the
 *	network says.
 *****************************************************************************/
status_t Admin::SetNameServers( const String& cServers, const String& cDomain )
{
	return( m->Task( { .nTask = ADMIN_SET_NAME_SERVERS, .cText = cServers, .cNew = cDomain } ) );
}
