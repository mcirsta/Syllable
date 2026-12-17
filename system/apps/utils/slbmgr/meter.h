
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

#ifndef __F_METER_H__
#define __F_METER_H__

#include <gui/view.h>

/* A graph of what is used, one column for each time, the newest at the right.
 * A column has up to three parts, one above the other. */
class Meter : public os::View
{
public:
	enum { PARTS = 3 };

	Meter( const os::String& cName );

	virtual os::Point GetPreferredSize( bool bLargest ) const;
	virtual void Paint( const os::Rect& cUpdateRect );

	/* The parts of the whole, from 0 to 1 */
	void AddValue( float vFirst, float vSecond = 0.0f, float vThird = 0.0f );

private:
	enum { HISTORY = 1024 };

	os::Rect _GetGraph() const;
	void _DrawColumn( const os::Rect& cGraph, float x, uint nAge );

	uint16_t m_anValues[HISTORY][PARTS];	/* the top of each part, in 1/65535 */
	uint m_nNewest;
};

#endif // __F_METER_H__
