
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

#ifndef __F_PERFORMANCEPANEL_H__
#define __F_PERFORMANCEPANEL_H__

#include <syllable/sysinfo.h>

#include <gui/stringview.h>

#include "meter.h"
#include "panel.h"

class PerformancePanel : public Panel
{
public:
	PerformancePanel( const os::Rect& cFrame );

	/* At every tick: the graphs go on while another page is up */
	void Sample();
	virtual void Update() {}

private:
	os::StringView* _AddText( os::LayoutNode* pcParent, const os::String& cText, os::alignment eAlign );
	os::StringView* _AddValue( os::LayoutNode* pcParent, const os::String& cName );

	Meter* m_pcMemory;
	os::StringView* m_pcTotal;
	os::StringView* m_pcFree;
	os::StringView* m_pcCache;

	int m_nCPUCount;
	Meter* m_apcCPU[MAX_CPU_COUNT];
	os::StringView* m_apcLoad[MAX_CPU_COUNT];
	bigtime_t m_anActiveTime[MAX_CPU_COUNT];
	bigtime_t m_nLastTime;
};

#endif // __F_PERFORMANCEPANEL_H__
