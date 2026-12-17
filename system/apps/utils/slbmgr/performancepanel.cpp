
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

#include <unistd.h>

#include <algorithm>

#include "performancepanel.h"

using namespace os;

StringView* PerformancePanel::_AddText( LayoutNode* pcParent, const String& cText, alignment eAlign )
{
	StringView* pcView = new StringView( Rect(), cText, cText, eAlign );

	pcParent->AddChild( pcView, 1.0f );
	return ( pcView );
}

StringView* PerformancePanel::_AddValue( LayoutNode* pcParent, const String& cName )
{
	HLayoutNode* pcRow = new HLayoutNode( cName, 1.0f, pcParent );

	_AddText( pcRow, cName, ALIGN_LEFT );

	StringView* pcValue = _AddText( pcRow, "", ALIGN_RIGHT );

	pcValue->SetMinPreferredSize( 9 );
	return ( pcValue );
}

PerformancePanel::PerformancePanel( const Rect& cFrame ) : Panel( cFrame )
{
	const Rect cBorders( 10.0f, 5.0f, 10.0f, 5.0f );
	system_info sInfo;

	get_system_info( &sInfo );
	m_nCPUCount = sInfo.nCPUCount;
	m_nLastTime = Now();

	VLayoutNode* pcRoot = new VLayoutNode( "root" );
	HLayoutNode* pcMemory = new HLayoutNode( "mem", 1.0f, pcRoot );

	m_pcMemory = new Meter( "mem_usage" );
	pcMemory->AddChild( m_pcMemory, 2.0f );

	VLayoutNode* pcTexts = new VLayoutNode( "mem_texts", 1.0f, pcMemory );

	_AddText( pcTexts, MSG_TAB_PERFORMANCE_MEMORYUSAGE, ALIGN_CENTER );
	m_pcTotal = _AddValue( pcTexts, MSG_TAB_PERFORMANCE_MEMTOTAL );
	m_pcFree = _AddValue( pcTexts, MSG_TAB_PERFORMANCE_MEMFREE );
	m_pcCache = _AddValue( pcTexts, MSG_TAB_PERFORMANCE_MEMCACHE );
	pcTexts->SetBorders( cBorders );
	pcMemory->SetBorders( cBorders, "mem_usage", NULL );

	HLayoutNode* pcCPU = new HLayoutNode( "cpu", 1.0f, pcRoot );
	VLayoutNode* pcMeters = new VLayoutNode( "cpu_meters", 2.0f, pcCPU );

	pcTexts = new VLayoutNode( "cpu_texts", 1.0f, pcCPU );
	_AddText( pcTexts, MSG_TAB_PERFORMANCE_PROCESSORUSAGE, ALIGN_CENTER );
	for( int i = 0; i < m_nCPUCount; ++i )
	{
		String cName = String().Format( "cpu_%d", i );

		m_anActiveTime[i] = sInfo.asCPUInfo[i].nActiveTime;
		m_apcCPU[i] = new Meter( cName );
		pcMeters->AddChild( m_apcCPU[i], 1.0f );
		pcMeters->SetBorders( cBorders, cName.c_str(), NULL );
		m_apcLoad[i] = _AddValue( pcTexts, MSG_TAB_SYSINFO_CPU_CPU + String().Format( " %d", i ) );
	}
	pcTexts->SetBorders( cBorders );
	pcRoot->SameWidth( "mem_texts", "cpu_texts", NULL );
	SetRoot( pcRoot );
}

void PerformancePanel::Sample()
{
	system_info sInfo;
	bigtime_t nTime = Now();

	get_system_info( &sInfo );

	const double vPageSize = sysconf( _SC_PAGESIZE );
	double vTotal = sInfo.nMaxPages * vPageSize;
	double vFree = sInfo.nFreePages * vPageSize;
	double vCache = sInfo.nBlockCacheSize;
	double vDirty = sInfo.nDirtyCacheSize;

	m_pcMemory->AddValue( ( vTotal - vFree - vCache ) / vTotal, ( vCache - vDirty ) / vTotal, vDirty / vTotal );
	m_pcTotal->SetString( Size( vTotal ) );
	m_pcFree->SetString( Size( vFree ) );
	m_pcCache->SetString( Size( vCache ) );

	for( int i = 0; i < m_nCPUCount; ++i )
	{
		bigtime_t nActive = sInfo.asCPUInfo[i].nActiveTime;
		float vLoad = std::clamp( float( nActive - m_anActiveTime[i] ) / std::max( nTime - m_nLastTime, bigtime_t( 1 ) ), 0.0f, 1.0f );

		m_anActiveTime[i] = nActive;
		m_apcCPU[i]->AddValue( vLoad );
		m_apcLoad[i]->SetString( String().Format( "%.1f%%", vLoad * 100.0f ) );
	}
	m_nLastTime = nTime;
}
