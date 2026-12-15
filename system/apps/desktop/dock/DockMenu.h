/*  Syllable Dock
 *  Copyright (C) 2005 Arno Klenke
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
 *
 *  You should have received a copy of the GNU Library General Public
 *  License along with this library; if not, write to the Free
 *  Software Foundation, Inc., 59 Temple Place - Suite 330, Boston,
 *  MA 02111-1307, USA
 */

#ifndef _DOCKMENU_H_
#define _DOCKMENU_H_

#include <gui/menu.h>
#include <storage/registrar.h>

/* What the items of the menu send to the window of the dock */
enum
{
	DOCK_QUIT = 10000,
	DOCK_ABOUT,
	DOCK_OPEN_APP,		/* with "file/path" */
};

/* The menu of the dock: the applications of the registrar, in a submenu for
   each category, and what the dock itself offers. */
class DockMenu : public os::Menu
{
public:
	DockMenu();
	~DockMenu();

	/* Fills the menu; not while it is open. pcManager is NULL if there is no
	   registrar, and has to stay as long as the menu has its items. */
	void Update( os::RegistrarManager* pcManager, os::Handler* pcTarget );
private:
	os::Menu* GetCategory( const os::String& zCategory );
};

#endif
