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

#ifndef __F_GUI_ADMINDIALOG_H__
#define __F_GUI_ADMINDIALOG_H__

#include <gui/window.h>
#include <util/admin.h>
#include <util/message.h>
#include <util/messenger.h>

namespace os
{

/** Asks the user for their password for the admin service.
 * \ingroup gui
 * \par Description:
 *	The dialog says that the change needs an administrator, and asks for
 *	the user's own password, which it gives to os::Admin::Prove(). When
 *	the proof is accepted, it closes; a wrong password is told, and asked
 *	for again. A user who is no administrator is told that only an
 *	administrator may make the change. When the dialog closes, however
 *	that is, it sends the message to the target with the boolean
 *	"proven". It keeps a copy of the os::Admin, so the connection stays
 *	while it is open.
 * \sa os::Admin
 *****************************************************************************/
class AdminDialog : public Window
{
public:
	AdminDialog( const Admin& cAdmin, const Messenger& cTarget, Message* pcDone );
	~AdminDialog();

	virtual void HandleMessage( Message* pcMessage );

private:
	class Private;
	Private* m;
};

}

#endif
