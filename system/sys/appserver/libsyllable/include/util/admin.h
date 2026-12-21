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

#ifndef __F_UTIL_ADMIN_H__
#define __F_UTIL_ADMIN_H__

#include <syllable/types.h>
#include <util/string.h>

namespace os
{

/** The admin service, which does the tasks that only root may do.
 * \ingroup util
 * \par Description:
 *	A program of a user asks the admin service for a task of the system,
 *	such as setting the clock. Only an administrator may ask: root, or a
 *	user in the group wheel, who first proves with their own password
 *	who they are; only ChangePassword() is for everyone. The proof holds for the connection to the service, which
 *	the object keeps; a copy of it shares the connection, and the
 *	connection is closed when the last copy goes. os::AdminDialog asks for
 *	the password.
 *	The functions wait for the service's answer. They return 0 when it was
 *	done, else -1 with errno set: EPERM when the user is no administrator,
 *	EACCES for a wrong password or a task without the proof, EINVAL for an
 *	argument that is not right, or why the service could not be reached.
 * \sa os::AdminDialog
 *****************************************************************************/
class Admin
{
public:
	Admin();
	Admin( const Admin& cAdmin );
	~Admin();
	Admin& operator=( const Admin& cAdmin );

	static bool IsAdministrator();
	static bool IsAdministrator( const String& cUser );
	bool HasProof() const;
	status_t Prove( const String& cPassword );

	status_t SetTime( bigtime_t nTime );
	status_t SetTimeZone( const String& cZone );

	status_t AddUser( const String& cUser, const String& cName, const String& cPassword, bool bAdministrator );
	status_t EditUser( const String& cUser, const String& cName, bool bAdministrator );
	status_t DeleteUser( const String& cUser );
	status_t SetPassword( const String& cUser, const String& cPassword );
	status_t ChangePassword( const String& cOld, const String& cNew );

	status_t SetNetworkCard( const String& cCard, bool bUsed );
	status_t SetNetworkCard( const String& cCard, bool bUsed, const String& cAddress, const String& cMask, const String& cGateway );
	status_t SetHostName( const String& cName );
	status_t SetNameServers( const String& cServers, const String& cDomain );

private:
	class Private;
	Private* m;
};

}

#endif
