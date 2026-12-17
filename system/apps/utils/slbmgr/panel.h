
/*
 *  AtheMgr - System Manager for AtheOS
 *  Copyright (C) 2001 John Hall
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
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

#ifndef __F_PANEL_H__
#define __F_PANEL_H__

#include <gui/layoutview.h>
#include <gui/listview.h>

#include "resources/SysInfo.h"

/* A page of the window */
class Panel : public os::LayoutView
{
public:
	Panel( const os::Rect& cFrame ) : LayoutView( cFrame, "", NULL, os::CF_FOLLOW_NONE ) {}

	/* Shows how things are now: when the page comes up, and then at every
	 * tick while it is up */
	virtual void Update() = 0;

protected:
	static os::ListView* CreateList( const char* pzName );
	static void AddRow( os::ListView* pcList, const os::String& cName, uint nColumns );
	/* Draws the cell again only if it has changed */
	static void SetCell( os::ListView* pcList, uint nRow, uint nColumn, const os::String& cText );
	static os::String Size( double vBytes );
	/* Since the system was started, in microseconds */
	static bigtime_t Now();
};

#endif // __F_PANEL_H__
