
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

#include <errno.h>
#include <signal.h>
#include <string.h>

#include <algorithm>

#include <syllable/threads.h>

#include <gui/requesters.h>
#include <util/invoker.h>
#include <util/message.h>

#include "processpanel.h"

using namespace os;

enum
{
	ID_END_PROCESS = 1,
	ID_SELECTION
};

enum
{
	COLUMN_PID,
	COLUMN_PROCESS,
	COLUMN_TID,
	COLUMN_THREAD,
	COLUMN_CPU,
	COLUMN_STATE
};

class ProcessPanel::ThreadRow : public ListViewStringRow
{
public:
	ThreadRow( const thread_info& sInfo )
	{
		m_nThread = sInfo.ti_thread_id;
		m_nProcess = sInfo.ti_pid;
		m_bKernel = sInfo.ti_process_id == 0;
		m_nTime = 0;
		m_nLoad = 0;
		AppendString( String().Format( "%d", m_nProcess ) );
		AppendString( sInfo.ti_process_name );
		AppendString( String().Format( "%d", m_nThread ) );
		AppendString( sInfo.ti_thread_name );
		AppendString( "" );
		AppendString( "" );
	}

	bool IsOf( const thread_info& sInfo ) const
	{
		return ( sInfo.ti_thread_id == m_nThread && sInfo.ti_pid == m_nProcess );
	}

	// Numbers by their value, the busiest first, and threads that are equal by their number
	virtual bool IsLessThan( const ListViewRow* pcOther, uint nColumn ) const
	{
		const ThreadRow* pcRow = static_cast<const ThreadRow*>( pcOther );

		if( nColumn == COLUMN_PID && m_nProcess != pcRow->m_nProcess )
			return ( m_nProcess < pcRow->m_nProcess );
		if( nColumn == COLUMN_CPU && m_nLoad != pcRow->m_nLoad )
			return ( m_nLoad > pcRow->m_nLoad );
		if( ( nColumn == COLUMN_PROCESS || nColumn == COLUMN_THREAD || nColumn == COLUMN_STATE ) && GetString( nColumn ) != pcRow->GetString( nColumn ) )
			return ( GetString( nColumn ) < pcRow->GetString( nColumn ) );
		return ( m_nThread < pcRow->m_nThread );
	}

	thread_id m_nThread;
	int m_nProcess;
	bool m_bKernel;
	bigtime_t m_nTime;	// it has run
	int m_nLoad;	// of one processor since the last look, in 1/1000
};

/* Knows by what column it is sorted */
class ProcessPanel::ThreadList : public ListView
{
public:
	ThreadList() : ListView( Rect(), "proc_list", F_RENDER_BORDER | F_NO_AUTO_SORT )
	{
		m_nColumn = COLUMN_PID;
	}

	virtual void SortRows( std::vector<ListViewRow*>* pcRows, int nColumn )
	{
		m_nColumn = nColumn;
		ListView::SortRows( pcRows, nColumn );
	}

	ThreadRow* Row( uint nIndex ) const
	{
		return ( static_cast<ThreadRow*>( GetRow( nIndex ) ) );
	}

	void SortIfNeeded()
	{
		for( uint i = 1; i < GetRowCount(); ++i )
		{
			if( Row( i )->IsLessThan( Row( i - 1 ), m_nColumn ) )
			{
				Sort();
				Flush();
				return;
			}
		}
	}

private:
	int m_nColumn;
};

ProcessPanel::ProcessPanel( const Rect& cFrame ) : Panel( cFrame )
{
	m_nLastTime = 0;

	m_pcEndProcess = new Button( Rect(), "endproc_but", MSG_TAB_PROCESSES_BUTTON_ENDPROCESS, new Message( ID_END_PROCESS ), CF_FOLLOW_NONE );
	m_pcEndProcess->SetEnable( false );
	m_pcList = new ThreadList();
	m_pcList->InsertColumn( MSG_TAB_PROCESSES_LIST_PID.c_str(), 40 );
	m_pcList->InsertColumn( MSG_TAB_PROCESSES_LIST_PROCESSNAME.c_str(), 110 );
	m_pcList->InsertColumn( MSG_TAB_PROCESSES_LIST_TID.c_str(), 40 );
	m_pcList->InsertColumn( MSG_TAB_PROCESSES_LIST_THREADNAME.c_str(), 130 );
	m_pcList->InsertColumn( MSG_TAB_SYSINFO_CPU_CPU.c_str(), 55 );
	m_pcList->InsertColumn( MSG_TAB_PROCESSES_LIST_STATE.c_str(), 60 );
	m_pcList->SetSelChangeMsg( new Message( ID_SELECTION ) );
	m_pcList->SetTabOrder();
	m_pcEndProcess->SetTabOrder();

	VLayoutNode* pcRoot = new VLayoutNode( "root" );

	pcRoot->AddChild( m_pcList, 1.0f );
	pcRoot->AddChild( m_pcEndProcess, 0.0f );
	pcRoot->SetBorders( Rect( 10.0f, 10.0f, 10.0f, 10.0f ), "proc_list", NULL );
	pcRoot->SetBorders( Rect( 10.0f, 5.0f, 10.0f, 5.0f ), "endproc_but", NULL );
	SetRoot( pcRoot );
}

void ProcessPanel::AllAttached()
{
	m_pcList->SetTarget( this );
	m_pcEndProcess->SetTarget( this );
}

void ProcessPanel::HandleMessage( Message* pcMessage )
{
	switch( pcMessage->GetCode() )
	{
		case ID_END_PROCESS:
			_EndProcess();
			break;
		case ID_SELECTION:
			_SelectionChanged();
			break;
		default:
			Panel::HandleMessage( pcMessage );
			break;
	}
}

// The kernel's own threads cannot be ended
void ProcessPanel::_SelectionChanged()
{
	int nRow = m_pcList->GetFirstSelected();

	m_pcEndProcess->SetEnable( nRow >= 0 && !m_pcList->Row( nRow )->m_bKernel );
}

void ProcessPanel::_EndProcess()
{
	int nRow = m_pcList->GetFirstSelected();
	thread_info sInfo;

	if( nRow < 0 )
		return;

	// The thread may have ended since, and another one may have got its number
	const ThreadRow* pcRow = m_pcList->Row( nRow );

	if( get_thread_info( pcRow->m_nThread, &sInfo ) == 0 && pcRow->IsOf( sInfo ) && kill( pcRow->m_nThread, SIGKILL ) < 0 )
	{
		Alert* pcAlert = new Alert( MSG_MAINWND_TITLE, String( sInfo.ti_process_name ) + ": " + strerror( errno ),
			Alert::ALERT_WARNING, 0, MSG_ABOUTWND_OK.c_str(), NULL );

		pcAlert->Go( new Invoker() );
	}
	Update();
}

void ProcessPanel::Update()
{
	const String acStates[] = {
		MSG_TAB_PROCESSES_STATES_STOPPED, MSG_TAB_PROCESSES_STATES_RUN, MSG_TAB_PROCESSES_STATES_READY,
		MSG_TAB_PROCESSES_STATES_WAIT, MSG_TAB_PROCESSES_STATES_SLEEP, MSG_TAB_PROCESSES_STATES_ZOMBIE
	};
	const uint nStateCount = sizeof( acStates ) / sizeof( acStates[0] );
	auto cIsBefore = []( const thread_info& sThread, thread_id nThread ) { return ( sThread.ti_thread_id < nThread ); };
	std::vector<thread_info> asThreads;
	std::vector<thread_id> anKnown;
	thread_info sInfo;
	bigtime_t nTime = Now();
	bigtime_t nPeriod = std::max( nTime - m_nLastTime, bigtime_t( 1 ) );

	// They come in the order of their numbers. Those that run when there is nothing to do use nothing.
	sInfo.ti_thread_id = 0;
	while( get_next_thread_info( &sInfo ) == 1 )
	{
		if( sInfo.ti_process_id != 0 || sInfo.ti_priority > IDLE_PRIORITY )
			asThreads.push_back( sInfo );
	}

	// The rows of the threads that have ended go, and those of the new ones come in
	for( uint i = m_pcList->GetRowCount(); i-- > 0; )
	{
		ThreadRow* pcRow = m_pcList->Row( i );
		auto psThread = std::lower_bound( asThreads.begin(), asThreads.end(), pcRow->m_nThread, cIsBefore );

		if( psThread != asThreads.end() && pcRow->IsOf( *psThread ) )
			anKnown.push_back( pcRow->m_nThread );
		else
			delete m_pcList->RemoveRow( i );
	}
	std::sort( anKnown.begin(), anKnown.end() );
	for( const thread_info& sThread : asThreads )
	{
		if( !std::binary_search( anKnown.begin(), anKnown.end(), sThread.ti_thread_id ) )
			m_pcList->InsertRow( new ThreadRow( sThread ) );
	}

	for( uint i = 0; i < m_pcList->GetRowCount(); ++i )
	{
		ThreadRow* pcRow = m_pcList->Row( i );
		const thread_info& sThread = *std::lower_bound( asThreads.begin(), asThreads.end(), pcRow->m_nThread, cIsBefore );

		// For a thread that is new here there is nothing to compare with
		pcRow->m_nLoad = ( pcRow->m_nTime == 0 ) ? 0 : ( sThread.ti_real_time - pcRow->m_nTime ) * 1000 / nPeriod;
		pcRow->m_nTime = sThread.ti_real_time;
		SetCell( m_pcList, i, COLUMN_PROCESS, sThread.ti_process_name );
		SetCell( m_pcList, i, COLUMN_THREAD, sThread.ti_thread_name );
		SetCell( m_pcList, i, COLUMN_CPU, String().Format( "%d.%d%%", pcRow->m_nLoad / 10, pcRow->m_nLoad % 10 ) );
		SetCell( m_pcList, i, COLUMN_STATE, uint( sThread.ti_state ) < nStateCount ? acStates[sThread.ti_state] : String( MSG_TAB_PROCESSES_STATES_INVALID ) );
	}
	m_nLastTime = nTime;
	m_pcList->SortIfNeeded();
	_SelectionChanged();
}
