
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
#include <sys/utsname.h>

#include <algorithm>

#include <syllable/sysinfo.h>

#include "sysinfopanel.h"

using namespace os;

SysInfoPanel::SysInfoPanel( const Rect& cFrame ) : Panel( cFrame )
{
	static const struct
	{
		int nFlag;
		const char* pzName;
	} asFeatures[] = {
		{ CPU_FEATURE_MMX, "MMX " },
		{ CPU_FEATURE_MMX2, "MMX2 " },
		{ CPU_FEATURE_3DNOW, "3DNow " },
		{ CPU_FEATURE_3DNOWEX, "3DNowEx " },
		{ CPU_FEATURE_SSE, "SSE " },
		{ CPU_FEATURE_SSE2, "SSE2 " },
	};
	const String acMemory[] = {
		MSG_TAB_SYSINFO_MEM_MAXMEM, MSG_TAB_SYSINFO_MEM_FREEMEM, MSG_TAB_SYSINFO_MEM_KERNELMEM,
		MSG_TAB_SYSINFO_MEM_BLOCKCACHE, MSG_TAB_SYSINFO_MEM_DIRTYCACHE
	};
	const String acAdditional[] = {
		MSG_TAB_SYSINFO_ADD_PAGEFAULTS, MSG_TAB_SYSINFO_ADD_USEDSEMAPHORES, MSG_TAB_SYSINFO_ADD_USEDPORTS,
		MSG_TAB_SYSINFO_ADD_USEDTHREADS, MSG_TAB_SYSINFO_ADD_USEDPROCESSES, MSG_TAB_SYSINFO_ADD_OPENFILECOUNT,
		MSG_TAB_SYSINFO_ADD_ALLOCATEDINODES, MSG_TAB_SYSINFO_ADD_LOADEDINODES, MSG_TAB_SYSINFO_ADD_USEDINODES
	};
	system_info sInfo;
	utsname sName;

	get_system_info( &sInfo );
	uname( &sName );

	ListView* pcVersion = CreateList( "version_info" );

	pcVersion->InsertColumn( MSG_TAB_SYSINFO_VER_NAME.c_str(), 100 );
	pcVersion->InsertColumn( MSG_TAB_SYSINFO_VER_VERSION.c_str(), 80 );
	pcVersion->InsertColumn( MSG_TAB_SYSINFO_VER_BUILDDATE.c_str(), 80 );
	AddRow( pcVersion, MSG_TAB_SYSINFO_VER_SYLLABLE, 3 );
	SetCell( pcVersion, 0, 1, sName.release );
	SetCell( pcVersion, 0, 2, sInfo.zKernelBuildDate );

	ListView* pcCPU = CreateList( "cpu_info" );
	String cFeatures;

	for( const auto& sFeature : asFeatures )
	{
		if( sInfo.nCPUType & sFeature.nFlag )
			cFeatures += sFeature.pzName;
	}
	pcCPU->InsertColumn( MSG_TAB_SYSINFO_CPU_CPU.c_str(), 40 );
	pcCPU->InsertColumn( MSG_TAB_SYSINFO_CPU_CORESPEED.c_str(), 90 );
	pcCPU->InsertColumn( MSG_TAB_SYSINFO_CPU_BUSSPEED.c_str(), 80 );
	pcCPU->InsertColumn( MSG_TAB_SYSINFO_CPU_FEATURES.c_str(), 100 );
	for( int i = 0; i < sInfo.nCPUCount; ++i )
	{
		const CPUInfo_s& sCPU = sInfo.asCPUInfo[i];

		AddRow( pcCPU, String().Format( "%d", i ), 4 );
		SetCell( pcCPU, i, 1, String().Format( MSG_TAB_SYSINFO_MHZ.c_str(), ( sCPU.nCoreSpeed + 500000 ) / 1000000 ) );
		if( sCPU.nBusSpeed != 0 )
			SetCell( pcCPU, i, 2, String().Format( MSG_TAB_SYSINFO_MHZ.c_str(), ( sCPU.nBusSpeed + 500000 ) / 1000000 ) );
		SetCell( pcCPU, i, 3, cFeatures );
	}

	m_pcMemory = CreateList( "mem_info" );
	m_pcMemory->InsertColumn( MSG_TAB_SYSINFO_MEM_MEMTYPE.c_str(), 150 );
	m_pcMemory->InsertColumn( MSG_TAB_SYSINFO_MEM_AMOUNT.c_str(), 100 );
	for( const String& cName : acMemory )
		AddRow( m_pcMemory, cName, 2 );

	m_pcAdditional = CreateList( "add_info" );
	m_pcAdditional->InsertColumn( MSG_TAB_SYSINFO_ADD_ADDINFO.c_str(), 150 );
	m_pcAdditional->InsertColumn( MSG_TAB_SYSINFO_ADD_AMOUNT.c_str(), 100 );
	for( const String& cName : acAdditional )
		AddRow( m_pcAdditional, cName, 2 );

	m_pcUptime = new StringView( Rect(), "uptime", "", ALIGN_CENTER );

	// As high as their rows and the header
	VLayoutNode* pcRoot = new VLayoutNode( "root" );

	pcRoot->ExtendMaxSize( Point( 0.0f, MAX_SIZE ) );
	pcRoot->AddChild( pcVersion, 2.4f );
	pcRoot->AddChild( pcCPU, std::min( sInfo.nCPUCount, 4 ) + 1.4f );
	pcRoot->AddChild( m_pcMemory, 6.4f );
	pcRoot->AddChild( m_pcAdditional, 6.4f );
	pcRoot->AddChild( m_pcUptime, 0.0f );
	pcRoot->SetBorders( Rect( 5.0f, 5.0f, 5.0f, 5.0f ), "version_info", "cpu_info", "mem_info", "add_info", NULL );
	SetRoot( pcRoot );
}

void SysInfoPanel::Update()
{
	system_info sInfo;

	get_system_info( &sInfo );

	const double vPageSize = sysconf( _SC_PAGESIZE );
	const double avMemory[] = {
		sInfo.nMaxPages * vPageSize, sInfo.nFreePages * vPageSize, double( sInfo.nKernelMemSize ),
		double( sInfo.nBlockCacheSize ), double( sInfo.nDirtyCacheSize )
	};
	const int anAdditional[] = {
		sInfo.nPageFaults, sInfo.nUsedSemaphores, sInfo.nUsedPorts,
		sInfo.nUsedThreads, sInfo.nUsedProcesses, sInfo.nOpenFileCount,
		sInfo.nAllocatedInodes, sInfo.nLoadedInodes, sInfo.nUsedInodes
	};
	uint nRow = 0;

	for( double vMemory : avMemory )
		SetCell( m_pcMemory, nRow++, 1, Size( vMemory ) );
	nRow = 0;
	for( int nCount : anAdditional )
		SetCell( m_pcAdditional, nRow++, 1, String().Format( "%d", nCount ) );

	int nSeconds = Now() / 1000000;

	m_pcUptime->SetString( String().Format( MSG_TAB_SYSINFO_UPTIME_UPTIME.c_str(), nSeconds / 86400,
		nSeconds / 3600 % 24, nSeconds / 60 % 60, nSeconds % 60 ) );
}
