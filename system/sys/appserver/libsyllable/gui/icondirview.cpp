/*  libsyllable.so - the highlevel API library for Syllable
 *  Copyright (C) 1999 - 2001 Kurt Skauen
 *  Copyright (C) 2003 The Syllable Team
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

#include "../util/monotonic_time.h"
#include <sys/resource.h>
#include <limits.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <cassert>
#include <sys/stat.h>

#include <time.h>

#include <gui/window.h>
#include <gui/bitmap.h>
#include <gui/image.h>
#include <gui/stringview.h>
#include <gui/button.h>
#include <gui/iconview.h>
#include <gui/icondirview.h>
#include <gui/menu.h>
#include <gui/font.h>
#include <gui/requesters.h>
#include <util/application.h>
#include <util/looper.h>
#include <util/message.h>
#include <util/event.h>
#include <util/clipboard.h>
#include <storage/registrar.h>
#include <storage/directory.h>
#include <storage/nodemonitor.h>
#include <storage/symlink.h>
#include <storage/filereference.h>
#include <storage/operations.h>
#include <storage/memfile.h>
#include <storage/file.h>

#include "catalogs/libsyllable.h"

#include <map>
#include <memory>
#include <set>
#include <utility>

#define LAYOUT_TIME 800000
/* and how long until the first icons of a directory are seen */
#define FIRST_LAYOUT_TIME 100000
#define CHANGE_TIME 500000

uint8_t g_aFileImage[] = {
#include "pixmaps/file.h"
};

uint8_t g_aFolderImage[] = {
#include "pixmaps/folder.h"
};

using namespace os;

namespace os_priv
{
	/* Reads a directory and watches it, and tells the view what is there.
	 * What an event of the kernel says is only a hint to look at a name: more
	 * may have happened since. No more than a few messages are on their way
	 * to the view, so that neither waits for room in the other's port.
	 */
	class DirKeeper:public Looper
	{
	    public:
		enum
		{ M_CHANGE_DIR = 1, M_ENTRY_DONE, M_LAYOUT_DONE };
		  DirKeeper( const Messenger & cTarget );
		 ~DirKeeper();
		virtual void HandleMessage( Message * pcMessage );
		virtual void TimerTick( int nID );
		virtual bool Idle();
	   private:
		struct Entry
		{
			struct stat m_sNode;	/* what has the name: for a link, the link */
			struct stat m_sStat;	/* what it leads to */
			bool m_bBrokenLink;
			std::unique_ptr<NodeMonitor> m_pcMonitor;	/* of what it leads to */
		};
		typedef std::map<String, Entry> EntryMap;

		void ChangeDir( Message * pcMessage );
		void NodeEvent( Message * pcMessage );
		void Look( const String& cName );
		EntryMap::iterator FindMoved( const struct stat& sNode );
		void Watch( const String& cName, Entry* psEntry );
		void SendEntry( int nCode, const String& cName, const Entry* psEntry, const String& cOldName = "" );

		Messenger m_cTarget;
		int32_t m_nGeneration;	/* of the view's ReRead() that this directory is for */
		std::unique_ptr<Directory> m_pcCurrentDir;
		NodeMonitor m_cMonitor;
		EntryMap m_cEntries;
		std::set<String> m_cToLook;	/* names to look at now */
		std::set<String> m_cChanged;	/* and at the next TimerTick() */
		bool m_bReading;
		bool m_bTimer;
		int m_nPendingReplies;
		bool m_bLayoutNecessary;
		bool m_bWaitForLayoutReply;
		bigtime_t m_nLastLayout;
	};
}

using namespace os_priv;


DirKeeper::DirKeeper( const Messenger & cTarget ):Looper( "dir_worker" ), m_cTarget( cTarget )
{
	m_nGeneration = 0;
	m_bReading = false;
	m_bTimer = false;
	m_nPendingReplies = 0;
	m_bLayoutNecessary = false;
	m_bWaitForLayoutReply = false;
	m_nLastLayout = 0;
}

DirKeeper::~DirKeeper()
{
}

void DirKeeper::HandleMessage( Message * pcMessage )
{
	int32_t nGeneration = -1;

	switch ( pcMessage->GetCode() )
	{
	case M_CHANGE_DIR:
		ChangeDir( pcMessage );
		break;
	case M_ENTRY_DONE:
		pcMessage->FindInt32( "generation", &nGeneration );
		if( nGeneration == m_nGeneration )
		{
			m_nPendingReplies--;
		}
		break;
	case M_LAYOUT_DONE:
		pcMessage->FindInt32( "generation", &nGeneration );
		if( nGeneration == m_nGeneration )
		{
			m_bWaitForLayoutReply = false;
			m_nLastLayout = monotonic_time();
		}
		break;
	case M_NODE_MONITOR:
		NodeEvent( pcMessage );
		break;
	default:
		Looper::HandleMessage( pcMessage );
		break;
	}
}

void DirKeeper::ChangeDir( Message * pcMessage )
{
	String cPath;

	pcMessage->FindString( "path", &cPath );
	pcMessage->FindInt32( "generation", &m_nGeneration );

	m_cMonitor.Unset();
	m_cEntries.clear();
	m_cToLook.clear();
	m_cChanged.clear();
	m_pcCurrentDir.reset( new Directory );
	m_nPendingReplies = 0;
	m_bWaitForLayoutReply = false;
	m_nLastLayout = monotonic_time() - LAYOUT_TIME + FIRST_LAYOUT_TIME;

	m_bReading = m_pcCurrentDir->SetPath( cPath ) >= 0;
	m_bLayoutNecessary = false;
	if( !m_bReading )
	{
		Message cMsg( IconDirectoryView::M_DIR_ERROR );

		cMsg.AddInt32( "error", errno );
		cMsg.AddInt32( "generation", m_nGeneration );
		m_cTarget.SendMessage( &cMsg );
		return;
	}
	/* before it is read, so that nothing is missed in between */
	m_cMonitor.SetTo( m_pcCurrentDir.get(), NWATCH_DIR | NWATCH_NAME, this, this );
}

void DirKeeper::NodeEvent( Message * pcMessage )
{
	int32_t nEvent = -1;
	int64_t nInode = 0;
	String cName;

	pcMessage->FindInt32( "event", &nEvent );
	pcMessage->FindInt64( "node", &nInode );
	pcMessage->FindString( "name", &cName );

	switch ( nEvent )
	{
	case NWEVENT_CREATED:
	case NWEVENT_DELETED:
		m_cToLook.insert( cName );
		break;
	case NWEVENT_MOVED:
		{
			int64_t nOldDir = -1;
			int64_t nNewDir = -1;

			pcMessage->FindInt64( "old_dir", &nOldDir );
			pcMessage->FindInt64( "new_dir", &nNewDir );
			/* Only the new name is told. With a new name in this directory
			 * Look() finds the icon of the old one; else it came or went, or
			 * the new name was there or was read before this message. */
			bool bLookAtOld = nOldDir != nNewDir || m_bReading || m_cEntries.count( cName ) != 0;

			m_cToLook.insert( cName );
			for( auto & cEntry : m_cEntries )
			{
				if( bLookAtOld && int64_t( cEntry.second.m_sNode.st_ino ) == nInode )
				{
					m_cToLook.insert( cEntry.first );
				}
			}
			break;
		}
	case NWEVENT_STAT_CHANGED:
	case NWEVENT_ATTR_WRITTEN:
	case NWEVENT_ATTR_DELETED:
		/* A file that is being written changes with each write(): it is
		 * looked at now and then. */
		for( auto & cEntry : m_cEntries )
		{
			if( int64_t( cEntry.second.m_sStat.st_ino ) == nInode )
			{
				m_cChanged.insert( cEntry.first );
				if( nEvent != NWEVENT_STAT_CHANGED )
				{
					/* a type or an icon of its own */
					cEntry.second.m_sStat.st_mtime = 0;
				}
			}
		}
		if( !m_cChanged.empty() && !m_bTimer )
		{
			m_bTimer = true;
			AddTimer( this, 0, CHANGE_TIME );
		}
		break;
	}
}

void DirKeeper::TimerTick( int nID )
{
	m_bTimer = false;
	m_cToLook.insert( m_cChanged.begin(), m_cChanged.end() );
	m_cChanged.clear();
}

/* Returns the entry of a node that has lost the name it had. */
DirKeeper::EntryMap::iterator DirKeeper::FindMoved( const struct stat& sNode )
{
	EntryMap::iterator i;

	for( i = m_cEntries.begin(); i != m_cEntries.end(); ++i )
	{
		struct stat sStat;

		if( i->second.m_sNode.st_ino == sNode.st_ino && i->second.m_sNode.st_dev == sNode.st_dev &&
			fstatat( m_pcCurrentDir->GetFileDescriptor(), i->first.c_str(), &sStat, AT_SYMLINK_NOFOLLOW ) < 0 )
		{
			break;
		}
	}
	return ( i );
}

/* Only files and directories are opened: a device may do something then.
 * What the user may not read is not watched (open item 81). */
void DirKeeper::Watch( const String& cName, Entry* psEntry )
{
	FSNode cNode;

	psEntry->m_pcMonitor.reset();
	if( ( S_ISREG( psEntry->m_sStat.st_mode ) || S_ISDIR( psEntry->m_sStat.st_mode ) ) &&
		cNode.SetTo( *m_pcCurrentDir, cName, O_PATH ) >= 0 )
	{
		psEntry->m_pcMonitor.reset( new NodeMonitor );
		psEntry->m_pcMonitor->SetTo( &cNode, NWATCH_STAT | NWATCH_ATTR, this, this );
	}
}

/* Tells the view what has this name now. */
void DirKeeper::Look( const String& cName )
{
	int nDir = m_pcCurrentDir->GetFileDescriptor();
	EntryMap::iterator i = m_cEntries.find( cName );
	struct stat sNode;
	struct stat sStat;

	if( fstatat( nDir, cName.c_str(), &sNode, AT_SYMLINK_NOFOLLOW ) < 0 )
	{
		if( i != m_cEntries.end() )
		{
			m_cEntries.erase( i );
			SendEntry( IconDirectoryView::M_REMOVE_ENTRY, cName, NULL );
			m_bLayoutNecessary = true;
		}
		return;
	}
	bool bBrokenLink = fstatat( nDir, cName.c_str(), &sStat, 0 ) < 0;

	if( bBrokenLink )
	{
		sStat = sNode;
	}

	if( i != m_cEntries.end() )
	{
		Entry & sEntry = i->second;
		bool bOther = sEntry.m_sNode.st_ino != sNode.st_ino || sEntry.m_sNode.st_dev != sNode.st_dev;
		bool bNewTarget = sEntry.m_sStat.st_ino != sStat.st_ino || sEntry.m_sStat.st_dev != sStat.st_dev ||
			sEntry.m_bBrokenLink != bBrokenLink;

		if( bOther )
		{
			/* something else was moved here: its old name is gone */
			EntryMap::iterator j = FindMoved( sNode );

			if( j != m_cEntries.end() )
			{
				m_cToLook.insert( j->first );
			}
		}
		else if( !bNewTarget && sEntry.m_sStat.st_mode == sStat.st_mode && sEntry.m_sStat.st_size == sStat.st_size &&
			sEntry.m_sStat.st_mtime == sStat.st_mtime )
		{
			return;
		}
		sEntry.m_sNode = sNode;
		sEntry.m_sStat = sStat;
		sEntry.m_bBrokenLink = bBrokenLink;
		if( bOther || bNewTarget )
		{
			Watch( cName, &sEntry );
		}
		SendEntry( IconDirectoryView::M_UPDATE_ENTRY, cName, &sEntry );
		return;
	}

	EntryMap::iterator cMoved = m_bReading ? m_cEntries.end() : FindMoved( sNode );
	String cOldName;
	Entry & sEntry = m_cEntries[cName];

	m_bLayoutNecessary = true;
	if( cMoved != m_cEntries.end() )
	{
		cOldName = cMoved->first;
		sEntry.m_pcMonitor = std::move( cMoved->second.m_pcMonitor );
		m_cEntries.erase( cMoved );
	}
	sEntry.m_sNode = sNode;
	sEntry.m_sStat = sStat;
	sEntry.m_bBrokenLink = bBrokenLink;
	if( !sEntry.m_pcMonitor )
	{
		Watch( cName, &sEntry );
	}
	SendEntry( cOldName == "" ? IconDirectoryView::M_ADD_ENTRY : IconDirectoryView::M_UPDATE_ENTRY, cName, &sEntry, cOldName );
}

void DirKeeper::SendEntry( int nCode, const String& cName, const Entry* psEntry, const String& cOldName )
{
	Message cMsg( nCode );

	cMsg.AddInt32( "generation", m_nGeneration );
	cMsg.AddString( "name", cName );
	cMsg.AddString( "old_name", cOldName == "" ? cName : cOldName );
	if( psEntry != NULL )
	{
		cMsg.AddData( "stat", T_ANY_TYPE, &psEntry->m_sStat, sizeof( psEntry->m_sStat ) );
		cMsg.AddBool( "broken_link", psEntry->m_bBrokenLink );
	}
	m_nPendingReplies++;
	m_cTarget.SendMessage( &cMsg );
}

bool DirKeeper::Idle()
{
	bool bDone = !m_bReading && m_cToLook.empty();

	/* when all is there, and now and then before that */
	if( m_bLayoutNecessary && !m_bWaitForLayoutReply &&
		( bDone ? m_nPendingReplies == 0 : monotonic_time() - m_nLastLayout > LAYOUT_TIME ) )
	{
		Message cMsg( IconDirectoryView::M_LAYOUT );

		cMsg.AddInt32( "generation", m_nGeneration );
		m_bWaitForLayoutReply = true;
		m_bLayoutNecessary = false;
		m_cTarget.SendMessage( &cMsg );
	}

	if( bDone || m_nPendingReplies > 5 )
	{
		return ( false );
	}

	if( !m_cToLook.empty() )
	{
		String cName = *m_cToLook.begin();

		m_cToLook.erase( m_cToLook.begin() );
		Look( cName );
	}
	else
	{
		String cName;

		if( m_pcCurrentDir->GetNextEntry( &cName ) != 1 )
		{
			m_bReading = false;
		}
		else if( !( cName == "." ) && !( cName == ".." ) )
		{
			Look( cName );
		}
	}
	return ( true );
}

/* What cannot be searched shows nothing of what is in it. */
static int open_directory( Directory* pcDir, const Path& cPath )
{
	if( pcDir->SetPath( cPath.GetPath() ) < 0 )
		return( -1 );
	return( access( cPath.GetPath().c_str(), X_OK ) );
}

static bool get_trash_path( Path* pcPath )
{
	const char* pzHome = getenv( "HOME" );

	if( pzHome == NULL )
	{
		errno = ENOENT;
		return( false );
	}
	pcPath->SetTo( pzHome );
	pcPath->Append( "Trash" );
	return( true );
}

class IconDirectoryView::Private
{
public:
	typedef enum {
		FILE_OP_MOVE,
		FILE_OP_COPY,
		FILE_OP_LINK,
		FILE_OP_DUMMY
	} file_op;

	void FindRegistrar();
	void ProcessFileOps( os::Message* pcData, const os::Path& cDestDir, file_op eAction, os::View* pcTarget );
	void KeeperMessage( IconDirectoryView* pcView, os::Message* pcMessage );
	int FindIcon( IconDirectoryView* pcView, const os::String& cName ) const;
	void SetEntry( IconDirectoryView* pcView, int nIcon, const os::String& cName, os::Message* pcMessage );
	std::vector < os::String > GetSelected( IconDirectoryView* pcView ) const;
	os::Image* GetIcon( const os::String& cPath, bool bDirectory, const os::Point& cSize, os::String* pcType ) const;
	void ShowDialog( IconDirectoryView* pcView, os::Window* pcDialog ) const;
	void ShowError( int nText, const char* pzText, const os::String& cPath ) const;

	Message*	        m_pcDirChangeMsg;
	Path	        	m_cPath;
	os_priv::DirKeeper* m_pcDirKeeper;
	int32_t				m_nGeneration;	/* counts the ReRead()s, see KeeperMessage() */
	bool				m_bLocked;
	bool				m_bAutoLaunch;
	os::Menu*			m_pcDirMenu;
    os::Menu*			m_pcFileMenu;
    os::Menu*			m_pcTrashMenu;
    os::RegistrarManager* m_pcManager;
    int					m_nJobsPending;
    os::Catalog*		m_pcCatalog;
};

/* It may come after the view */
void IconDirectoryView::Private::FindRegistrar()
{
	if( m_pcManager == NULL )
	{
		try
		{
			m_pcManager = RegistrarManager::Get();
		} catch( ... ) {}
	}
}

/* The icon of a file or directory, and its type if the registrar knows it. */
os::Image* IconDirectoryView::Private::GetIcon( const os::String& cPath, bool bDirectory, const os::Point& cSize, os::String* pcType ) const
{
	os::Image* pcImage = NULL;

	if( m_pcManager && m_pcManager->GetTypeAndIcon( cPath, cSize, pcType, &pcImage ) == 0 && pcImage != NULL )
		return( pcImage );

	os::BitmapImage* pcBitmap = new os::BitmapImage();
	MemFile cSource( bDirectory ? g_aFolderImage : g_aFileImage, bDirectory ? sizeof( g_aFolderImage ) : sizeof( g_aFileImage ) );

	pcBitmap->Load( &cSource );
	if( pcBitmap->GetSize() != cSize )
		pcBitmap->SetSize( cSize );
	return( pcBitmap );
}

int IconDirectoryView::Private::FindIcon( IconDirectoryView* pcView, const os::String& cName ) const
{
	for( uint i = 0; i < pcView->GetIconCount(); i++ )
	{
		if( static_cast < DirectoryIconData * >( pcView->GetIconData( i ) )->m_zPath == cName )
			return( i );
	}
	return( -1 );
}

std::vector < os::String > IconDirectoryView::Private::GetSelected( IconDirectoryView* pcView ) const
{
	std::vector < os::String > cPaths;

	for( uint i = 0; i < pcView->GetIconCount(); i++ )
	{
		if( pcView->GetIconSelected( i ) )
		{
			Path cPath = m_cPath;

			cPath.Append( static_cast < DirectoryIconData * >( pcView->GetIconData( i ) )->m_zPath );
			cPaths.push_back( cPath.GetPath() );
		}
	}
	return( cPaths );
}

void IconDirectoryView::Private::ShowDialog( IconDirectoryView* pcView, os::Window* pcDialog ) const
{
	if( pcView->GetWindow() )
		pcDialog->CenterInWindow( pcView->GetWindow() );
	pcDialog->Show();
	pcDialog->MakeFocus();
}

/* pzText has a %s for the path and one for what errno says. */
void IconDirectoryView::Private::ShowError( int nText, const char* pzText, const os::String& cPath ) const
{
	int nError = errno;
	os::String cText;

	cText.Format( m_pcCatalog->GetString( nText, pzText ).c_str(), cPath.c_str(), strerror( nError ) );
	os::Alert* pcAlert = new os::Alert( m_pcCatalog->GetString( ID_MSG_ICONDIRVIEW_ERROR_TITLE, "Error" ), cText, os::Alert::ALERT_WARNING, 0,
		m_pcCatalog->GetString( ID_MSG_ICONDIRVIEW_ERROR_CLOSE, "OK" ).c_str(), NULL );
	pcAlert->Go( new os::Invoker( 0 ) );
}

/* Shows an entry of the directory as the message has it: with a new icon if
 * nIcon is -1. */
void IconDirectoryView::Private::SetEntry( IconDirectoryView* pcView, int nIcon, const os::String& cName, os::Message* pcMessage )
{
	const void* pStat;
	struct stat sStat;
	size_t nSize;
	bool bBrokenLink = false;

	if( pcMessage->FindData( "stat", T_ANY_TYPE, &pStat, &nSize ) != 0 || nSize != sizeof( sStat ) )
		return;
	memcpy( &sStat, pStat, sizeof( sStat ) );
	pcMessage->FindBool( "broken_link", &bBrokenLink );

	bool bLarge = pcView->GetView() == VIEW_ICONS || pcView->GetView() == VIEW_ICONS_DESKTOP;
	os::Path cPath = m_cPath;
	cPath.Append( cName );
	os::String cType;
	os::Image* pcImage = GetIcon( cPath.GetPath(), S_ISDIR( sStat.st_mode ), bLarge ? os::Point( 48, 48 ) : os::Point( 24, 24 ), &cType );
	os::String cSize;

	if( !S_ISDIR( sStat.st_mode ) )
	{
		if( sStat.st_size >= 1000000 )
			cSize.Format( "%i Mb", ( int )( sStat.st_size / 1000000 + 1 ) );
		else
			cSize.Format( "%i Kb", ( int )( sStat.st_size / 1000 + 1 ) );
	}

	if( nIcon < 0 )
	{
		nIcon = pcView->AddIcon( pcImage, new DirectoryIconData );
		pcView->AddIconString( nIcon, cName );
		pcView->AddIconString( nIcon, cSize );
		pcView->AddIconString( nIcon, cType );
	} else {
		bool bWider = cSize.Length() > pcView->GetIconString( nIcon, 1 ).Length();

		pcView->SetIconImage( nIcon, pcImage );
		pcView->SetIconString( nIcon, 0, cName );
		pcView->SetIconString( nIcon, 1, cSize );
		pcView->SetIconString( nIcon, 2, cType );
		/* A new digit needs a wider column */
		if( bWider && pcView->GetView() == VIEW_DETAILS )
			pcView->Layout();
	}

	DirectoryIconData* pcData = static_cast < DirectoryIconData * >( pcView->GetIconData( nIcon ) );
	pcData->m_zPath = cName;
	pcData->m_sStat = sStat;
	pcData->m_bBrokenLink = bBrokenLink;
}

/* What the dirkeeper thread has found. Each message is answered, so that it
 * goes on; what it sent before the last ReRead() is for other icons. */
void IconDirectoryView::Private::KeeperMessage( IconDirectoryView* pcView, os::Message* pcMessage )
{
	os::Message cReply( DirKeeper::M_ENTRY_DONE );
	int32_t nGeneration = -1;
	int32_t nError = 0;
	os::String cName;
	os::String cOldName;

	pcMessage->FindInt32( "generation", &nGeneration );
	if( nGeneration != m_nGeneration )
		return;
	pcMessage->FindString( "name", &cName );
	pcMessage->FindString( "old_name", &cOldName );

	switch( pcMessage->GetCode() )
	{
	case M_ADD_ENTRY:
		SetEntry( pcView, -1, cName, pcMessage );
		break;
	case M_UPDATE_ENTRY:
		SetEntry( pcView, FindIcon( pcView, cOldName ), cName, pcMessage );
		break;
	case M_REMOVE_ENTRY:
		pcView->RemoveIcon( FindIcon( pcView, cName ) );
		break;
	case M_LAYOUT:
		pcView->Layout();
		cReply.SetCode( DirKeeper::M_LAYOUT_DONE );
		break;
	case M_DIR_ERROR:
		pcMessage->FindInt32( "error", &nError );
		errno = nError;
		ShowError( ID_MSG_ICONDIRVIEW_ERROR_OPEN_DIR, "The directory %s cannot be opened: %s", m_cPath );
		return;
	}
	if( m_pcDirKeeper )
	{
		cReply.AddInt32( "generation", nGeneration );
		m_pcDirKeeper->PostMessage( &cReply, m_pcDirKeeper );
	}
}

void IconDirectoryView::Private::ProcessFileOps( os::Message* pcData, const os::Path& cDstDir, file_op eAction, os::View* pcTarget )
{
	std::vector < os::String > cSrcPaths;
	std::vector < os::String > cDstPaths;
	const char* pzPath;

	for( int i = 0; pcData->FindString( "file/path", &pzPath, i ) == 0; ++i )
	{
		Path cSrcPath( pzPath );
		Path cDstPath = cDstDir;

		/* A directory cannot go into itself */
		if( cSrcPath == cDstDir )
			continue;
		cDstPath.Append( cSrcPath.GetLeaf() );
		cSrcPaths.push_back( pzPath );
		cDstPaths.push_back( cDstPath.GetPath() );
	}
	if( !cSrcPaths.size() )
		return;
	if( eAction == FILE_OP_LINK )
	{
		/* Create links */
		for( uint i = 0; i < cSrcPaths.size(); i++ )
		{
			if( symlink( cSrcPaths[i].c_str(), cDstPaths[i].c_str() ) < 0 )
			{
				ShowError( ID_MSG_ICONDIRVIEW_ERROR_LINK, "The link %s cannot be created: %s", cDstPaths[i] );
				break;
			}
		}
	} else if( eAction == FILE_OP_COPY )
	{
		/* Start file copy */
		m_nJobsPending++;
		copy_files( cDstPaths, cSrcPaths, Messenger( pcTarget ), new os::Message( M_JOB_END ) );
	}
	else {
		/* Start file move */
		m_nJobsPending++;
		move_files( cDstPaths, cSrcPaths, Messenger( pcTarget ), new os::Message( M_JOB_END ) );
	}
}


/** Creates a new directory view.
 * \par Description:
 * Creates a new directory view.
 * \param cFrame - Frame.
 * \param cPath - The start path. Can be set afterwards with SetPath().
 * \param nResizeMask - ResizeMask.
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
IconDirectoryView::IconDirectoryView( const Rect & cFrame, const String& cPath, uint32_t nResizeMask ):IconView( cFrame, "_icon_view", nResizeMask )
{
	m = new IconDirectoryView::Private();
	
	m->m_pcCatalog = Application::GetInstance()->GetApplicationLocale()->GetLocalizedSystemCatalog( "libsyllable.catalog" );
	if( !m->m_pcCatalog ) {
		m->m_pcCatalog = new Catalog();
	}
	
	m->m_cPath = cPath;
	m->m_pcDirChangeMsg = NULL;
	m->m_pcDirKeeper = NULL;
	m->m_bLocked = false;
	m->m_bAutoLaunch = true;
	m->m_nGeneration = 0;
	m->m_pcDirMenu = m->m_pcFileMenu = m->m_pcTrashMenu = NULL;
	m->m_pcManager = NULL;
	m->FindRegistrar();
	
	/* Get default single-click state */
	os::Event cEvent;
	if( cEvent.SetToRemote( "os/Desktop/SetSingleClickInterface" ) == 0 )
	{
		os::Message cMsg;
		if( cEvent.GetLastEventMessage( &cMsg ) == 0 )
		{
			bool bSingleClick = false;
			cMsg.FindBool( "single_click", &bSingleClick );
			SetSingleClick( bSingleClick );
		}
	}
	
	m->m_nJobsPending = 0;
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

IconDirectoryView::~IconDirectoryView()
{
	delete( m->m_pcDirMenu );
	delete( m->m_pcFileMenu );
	delete( m->m_pcTrashMenu );
	delete( m->m_pcDirChangeMsg );
	if( m->m_pcManager )
		m->m_pcManager->Put();
	if( m->m_pcCatalog )
		m->m_pcCatalog->Release();
	delete( m );
}

void IconDirectoryView::AttachedToWindow()
{
	
	m->m_pcDirKeeper = new DirKeeper( Messenger( this ) );
	m->m_pcDirKeeper->Run();
	IconView::AttachedToWindow();
}

void IconDirectoryView::DetachedFromWindow()
{
	m->m_pcDirKeeper->PostMessage( os::M_QUIT );
	m->m_pcDirKeeper = NULL;
	IconView::DetachedFromWindow();
}


/** Returns whether there are still pending jobs.
 * \par Description:
 * Returns whether there are still pending jobs like copying, deleting, etc...
 * The view should not be deleted before false is returned.
 * \return Whether there are pending jobs.
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
bool IconDirectoryView::JobsPending() const
{
	//std::cout<<m_nJobsPending<<" pending"<<std::endl;
	return( m->m_nJobsPending > 0 );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void IconDirectoryView::KeyDown( const char *pzString, const char *pzRawString, uint32_t nQualifiers )
{
	switch ( pzString[0] )
	{
		case VK_DELETE:
		{
			if( GetWindow() )
				GetWindow()->PostMessage( M_DELETE, this );
			break;
		}
		case VK_BACKSPACE:
			if( m->m_bLocked )
			return( IconView::KeyDown( pzString, pzRawString, nQualifiers ) );
			m->m_cPath.Append( ".." );
			ReRead();
			DirChanged( m->m_cPath.GetPath() );
		break;
		case VK_FUNCTION_KEY:
		{
			Looper *pcLooper = GetLooper();

			assert( pcLooper != NULL );
			Message *pcMsg = pcLooper->GetCurrentMessage();

			assert( pcMsg != NULL );
			int32_t nKeyCode;

			if( pcMsg->FindInt32( "_raw_key", &nKeyCode ) != 0 )
			{
				return;
			}
			switch ( nKeyCode )
			{
			case 6:	// F5
				ReRead();
				break;
			}
			break;
		}
		default:
			IconView::KeyDown( pzString, pzRawString, nQualifiers );
		break;
	}
}


/** Rereads the directory content.
 * \par Description:
 * Rereads the directory content. Necessary after adding the view to a window
 * or after a SetPath() call.
 * \par Note:
 * Changes in the directory will automatically cause an update.
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
void IconDirectoryView::ReRead()
{
	m->FindRegistrar();

	/* what the dirkeeper thread has sent until now is for the old icons */
	m->m_nGeneration++;
	Clear();

	if( m->m_pcDirKeeper )
	{
		Message cMsg( DirKeeper::M_CHANGE_DIR );

		cMsg.AddString( "path", m->m_cPath.GetPath() );
		cMsg.AddInt32( "generation", m->m_nGeneration );
		m->m_pcDirKeeper->PostMessage( &cMsg, m->m_pcDirKeeper );
	}
}


/** Returns the current path.
 * \par Description:
 * Returns the current path.
 * \return The current path.
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
os::String IconDirectoryView::GetPath() const
{
	return ( m->m_cPath.GetPath() );
}


/** Sets the current path.
 * \par Description:
 * Sets the current path. After this call you have to call the ReRead() method.
 * \param cPath - The new path. Please make sure that is is valid.
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
void IconDirectoryView::SetPath( const String& cPath )
{
	m->m_cPath.SetTo( cPath.c_str() );
	DirChanged( m->m_cPath.GetPath() );
}


/** Returns the icon of the current directory.
 * \par Description:
 * Returns the icon of the current directory. The iconsize is 24x24 pixels.
 * \return The icon.
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
os::Image* IconDirectoryView::GetDirIcon() const
{
	os::String cType;

	return( m->GetIcon( m->m_cPath.GetPath(), true, os::Point( 24, 24 ), &cType ) );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void IconDirectoryView::Invoked( uint nIcon, os::IconData* pcIconData )
{
	//std::cout<<"Invoked "<<GetIconString( nIcon, 0 ).c_str()<<std::endl;
	
	if( nIcon >= GetIconCount() )
	{
		IconView::Invoked( nIcon, pcIconData );
		return;
	}
	
	DirectoryIconData *pcData = static_cast < DirectoryIconData * >( pcIconData );
	
	if( pcData->m_bBrokenLink )
	{
		IconView::Invoked( nIcon, pcIconData );
		return;
	}
	
	//std::cout<<pcData->m_sStat.st_mode<<std::endl;
	
	if( S_ISDIR( pcData->m_sStat.st_mode ) == false )
	{
		/* Check if it is a executable */
		if( m->m_pcManager && m->m_bAutoLaunch )
		{
			os::Path cPath( m->m_cPath );
			cPath.Append( pcData->m_zPath );
			m->m_pcManager->Launch( GetWindow(), cPath, true, m->m_pcCatalog->GetString( ID_MSG_ICONDIRVIEW_WINDOW_OPEN_WITH, "Open with..." ) );
		} else if( m->m_bAutoLaunch ) {
			if( pcData->m_sStat.st_mode & ( S_IXUSR|S_IXGRP|S_IXOTH ) ) {
				if( fork() == 0 )
				{
					os::Path cPath( m->m_cPath );
					cPath.Append( pcData->m_zPath.c_str() );
					setpriority( PRIO_PROCESS, 0, 0 );
					execlp( cPath.GetPath().c_str(), cPath.GetPath().c_str(), NULL );
					_exit( 1 );	/* not the rest of this program in the child */
				}
			}
		}
		
		
		IconView::Invoked( nIcon, pcIconData );
		return;
	}
	
	/* A link leads to another path */
	os::Path cPath = m->m_cPath;
	cPath.Append( pcData->m_zPath );
	struct stat sStat;

	if( lstat( cPath.GetPath().c_str(), &sStat ) == 0 && S_ISLNK( sStat.st_mode ) )
	{
		os::SymLink cLink;

		if( cLink.SetTo( cPath.GetPath(), O_RDONLY ) >= 0 )
		{
			cLink.ConstructPath( m->m_cPath.GetPath(), &cPath );
		}
	}

	/* Stay here if it cannot be read */
	Directory cDir;

	if( open_directory( &cDir, cPath ) < 0 )
	{
		m->ShowError( ID_MSG_ICONDIRVIEW_ERROR_OPEN_DIR, "The directory %s cannot be opened: %s", cPath );
		return;
	}

	if( m->m_bLocked )
	{
		/* Just post message */
		DirChanged( cPath.GetPath() );
		return;
	}

	/* Change directory */
	m->m_cPath = cPath;
	ReRead();

	DirChanged( m->m_cPath.GetPath() );
}


/** Sets the message that is sent when the directory changes.
 * \par Description:
 * Sets the message that is sent when the directory changes.
 * \param pcMsg - The message.
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
void IconDirectoryView::SetDirChangeMsg( Message * pcMsg )
{
	delete m->m_pcDirChangeMsg;

	m->m_pcDirChangeMsg = pcMsg;
}

/** Sets whether the current directory is locked.
 * \par Description:
 * Sets whether the current directory is locked. When the user tries to access
 * another directory, the message set by SetDirChangeMsg() is sent, but the 
 * directory is not changed.
 * \param bLocked - Enables/Disables this feature.
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
void IconDirectoryView::SetDirectoryLocked( bool bLocked )
{
	m->m_bLocked = bLocked;
}


/** Sets whether invoked files are automatically launched.
 * \par Description:
 * Sets whether invoked files are automatically launched when they are invoked.
 * \param bAutoLaunch - Enables/Disables this feature.
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
void IconDirectoryView::SetAutoLaunch( bool bAutoLaunch )
{
	m->m_bAutoLaunch = bAutoLaunch;
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void IconDirectoryView::DirChanged( const String& cNewPath )
{
	if( m->m_pcDirChangeMsg != NULL )
	{
		os::Message cMsg( *m->m_pcDirChangeMsg );
		cMsg.AddString( "file/path", cNewPath );
		Invoke( &cMsg );
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void IconDirectoryView::DragSelection( os::Point cStartPoint )
{
	Message cData( 1234 );
	int nNumObjects = 0;
	int nLastSelected = 0;
	os::Point cIconPos = cStartPoint;
	
	/* Collect selected icons */
	for( uint i = 0; i < GetIconCount(); i++ )
	{
		if( GetIconSelected( i ) )
		{
			
			DirectoryIconData *pcData = static_cast < DirectoryIconData * >( GetIconData( i ) );
			Path cPath = m->m_cPath;

			cPath.Append( pcData->m_zPath.c_str() );
			cData.AddString( "file/path", cPath.GetPath() );
			nNumObjects++;
			
			if( os::Rect( GetIconPosition( i ), GetIconPosition( i ) + GetIconSize() ).DoIntersect(
				cStartPoint ) )
				cIconPos = GetIconPosition( i );
			
			nLastSelected = i;
			//std::cout<<cPath.GetPath()<<std::endl;
		}
	}
	cData.AddPoint( "drag/start", cStartPoint );
	
	/* Create drag object */
	os::Bitmap cImage( (int)GetIconSize().x + 1, (int)GetIconSize().y + 1, os::CS_RGB32, os::Bitmap::ACCEPT_VIEWS | os::Bitmap::SHARE_FRAMEBUFFER );
	View *pcView = new View( os::Rect( os::Point( 0, 0 ), GetIconSize() ), "" );
	cImage.AddChild( pcView );
	
	os::Image* pcIcon = NULL;		
	
	String cText;
	if( nNumObjects == 1 && GetIconImage( nLastSelected ) )
	{
		/* One file/directory */
		cText = GetIconString( nLastSelected, 0 );
		pcIcon = GetIconImage( nLastSelected );
	} else {
		/* Some objects */
		os::BitmapImage* pcBitmapIcon = new os::BitmapImage();
		cText.Format( m->m_pcCatalog->GetString( ID_MSG_ICONDIRVIEW_NUMBER_OF_OBJECTS_SELECTED, "%i Entries" ).c_str(), nNumObjects );
		MemFile* pcSource = new MemFile( g_aFolderImage, sizeof( g_aFolderImage ) );
		pcBitmapIcon->Load( pcSource );
		if( GetView() == VIEW_LIST || GetView() == VIEW_DETAILS )
			pcBitmapIcon->SetSize( os::Point( 24, 24 ) );
		pcIcon = pcBitmapIcon;
		delete( pcSource );
	}
	if( pcIcon )
		RenderIcon( cText, pcIcon, pcView, os::Point( 0, 0 ) );
	cImage.Sync();
	if( nNumObjects != 1 )
		delete( pcIcon );
	
	BeginDrag( &cData, cStartPoint - cIconPos, &cImage/*os::Rect( os::Point(), GetIconSize() )*/ );
}


//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void IconDirectoryView::OpenContextMenu( os::Point cPosition, bool bMouseOverIcon )
{
	/* Check if there are pastable items on the clipboard */
	/* An alternate way would be to monitor the clipboard using events, and keep track of when it contains pastable data */
	bool bPastable = false;
	{	/* Use a block so that we don't keep the Clipboard object around unnecessarily */
		os::Clipboard cClipboard;
		cClipboard.Lock();
		os::Message* pcData = cClipboard.GetData();
		const char* pzTmp = NULL;
		if( pcData && pcData->FindString( "file/path", &pzTmp ) == 0 )
		{
			bPastable = true;
		}
		cClipboard.Unlock();
	}
	
	/* Create context menu */
	if( !bMouseOverIcon )
	{
		/* Directory menu */
		if( !m->m_pcDirMenu ) {
			m->m_pcDirMenu = new os::Menu( os::Rect(), "dirmenu", os::ITEMS_IN_COLUMN );
			m->m_pcDirMenu->AddItem( m->m_pcCatalog->GetString( ID_MSG_ICONDIRVIEW_MENU_NEW_DIRECTORY, "New directory..." ), new os::Message( M_NEW_DIR ) );
			Menu* pcPasteMenu = new os::Menu( os::Rect(), m->m_pcCatalog->GetString( ID_MSG_ICONDIRVIEW_MENU_PASTE, "Paste" ), os::ITEMS_IN_COLUMN );
			pcPasteMenu->AddItem( m->m_pcCatalog->GetString( ID_MSG_ICONDIRVIEW_MENU_PASTE_COPY, "Copy items here" ), new os::Message( M_PASTE_COPY ) );
			pcPasteMenu->AddItem( m->m_pcCatalog->GetString( ID_MSG_ICONDIRVIEW_MENU_PASTE_MOVE, "Move items here" ), new os::Message( M_PASTE_MOVE ) );
			pcPasteMenu->AddItem( m->m_pcCatalog->GetString( ID_MSG_ICONDIRVIEW_MENU_PASTE_LINK, "Create links to items here" ), new os::Message( M_PASTE_LINK ) );
			m->m_pcDirMenu->AddItem( pcPasteMenu );
			m->m_pcDirMenu->SetTargetForItems( this );
			pcPasteMenu->SetTargetForItems( this );
		}
		m->m_pcDirMenu->GetItemAt( 1 )->SetEnable( bPastable );
		m->m_pcDirMenu->Open( ConvertToScreen( cPosition ) );
	} else
	{
		/* File or Trash menu */
		int nSelectCount = 0;
		bool bHaveTrash = false;
		bool bIsTrash = false;
		
		/* Get the inode number of the trash folder */
		struct stat sTrashStat;
		os::Path cTrash;
		if( get_trash_path( &cTrash ) && stat( cTrash.GetPath().c_str(), &sTrashStat ) >= 0 )
			bHaveTrash = true;
			
		for( uint i = 0; i < GetIconCount(); i++ ) {
			if( GetIconSelected( i ) )
			{
				/* Check if the selected item is the trash folder */
				DirectoryIconData *pcData = static_cast < DirectoryIconData * >( GetIconData( i ) );
				if( bHaveTrash && pcData->m_sStat.st_dev == sTrashStat.st_dev && 
					pcData->m_sStat.st_ino == sTrashStat.st_ino ) {
					bIsTrash = true;
					break;
				}
				nSelectCount++;
			}
		}	
		//std::cout<<nSelectCount<<std::endl;
		
		if( bIsTrash )
		{
			if( !m->m_pcTrashMenu )
			{
				m->m_pcTrashMenu = new os::Menu( os::Rect(), "trashmenu", os::ITEMS_IN_COLUMN );
				m->m_pcTrashMenu->AddItem( m->m_pcCatalog->GetString( ID_MSG_ICONDIRVIEW_MENU_EMPTY_TRASH, "Empty" ), new os::Message( M_EMPTY_TRASH ) );		
				m->m_pcTrashMenu->SetTargetForItems( this );
			}
			m->m_pcTrashMenu->Open( ConvertToScreen( cPosition ) );
			
			return;
		}
				
		if( !m->m_pcFileMenu ) {
			m->m_pcFileMenu = new os::Menu( os::Rect(), "filemenu", os::ITEMS_IN_COLUMN );
			
			m->m_pcFileMenu->AddItem( m->m_pcCatalog->GetString( ID_MSG_ICONDIRVIEW_MENU_OPEN_WITH, "Open with..." ), new os::Message( M_OPEN_WITH ) );
			m->m_pcFileMenu->AddItem( m->m_pcCatalog->GetString( ID_MSG_ICONDIRVIEW_MENU_INFO, "Info..." ), new os::Message( M_INFO ) );
			m->m_pcFileMenu->AddItem( m->m_pcCatalog->GetString( ID_MSG_ICONDIRVIEW_MENU_RENAME, "Rename..." ), new os::Message( M_RENAME ) );
			m->m_pcFileMenu->AddItem( m->m_pcCatalog->GetString( ID_MSG_ICONDIRVIEW_MENU_MOVE_TO_TRASH, "Move to Trash" ), new os::Message( M_MOVE_TO_TRASH ) );
			m->m_pcFileMenu->AddItem( m->m_pcCatalog->GetString( ID_MSG_ICONDIRVIEW_MENU_DELETE, "Delete..." ), new os::Message( M_DELETE ) );
			m->m_pcFileMenu->AddItem( m->m_pcCatalog->GetString( ID_MSG_ICONDIRVIEW_MENU_COPY, "Copy to clipboard" ), new os::Message( M_COPY ) );
			m->m_pcFileMenu->SetTargetForItems( this );
		}
		
		m->m_pcFileMenu->GetItemAt( 0 )->SetEnable( nSelectCount == 1 );
		m->m_pcFileMenu->GetItemAt( 1 )->SetEnable( nSelectCount == 1 && m->m_pcManager );
		m->m_pcFileMenu->GetItemAt( 2 )->SetEnable( nSelectCount == 1 );
		m->m_pcFileMenu->GetItemAt( 3 )->SetEnable( bHaveTrash );
		
		m->m_pcFileMenu->Open( ConvertToScreen( cPosition ) );
			}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void IconDirectoryView::HandleMessage( Message * pcMessage )
{
	switch ( pcMessage->GetCode() )
	{
	case M_ADD_ENTRY:
	case M_UPDATE_ENTRY:
	case M_REMOVE_ENTRY:
	case M_LAYOUT:
	case M_DIR_ERROR:
		m->KeeperMessage( this, pcMessage );
		break;
	case M_NEW_DIR:
	{
		Directory cDir;

		if( open_directory( &cDir, m->m_cPath ) < 0 )
		{
			m->ShowError( ID_MSG_ICONDIRVIEW_ERROR_OPEN_DIR, "The directory %s cannot be opened: %s", m->m_cPath );
			break;
		}
		m->ShowDialog( this, cDir.CreateDirectoryDialog( this, NULL, "Directory name" ) );
		break;
	}
	case M_DELETE:
	{
		std::vector < os::String > cPaths = m->GetSelected( this );

		if( cPaths.size() ) {
			m->m_nJobsPending++;
			delete_files( cPaths, Messenger( this ), new os::Message( M_JOB_END ) );
		}
		break;
	}
	case M_RENAME:
	case M_OPEN_WITH:
	case M_INFO:
	{
		std::vector < os::String > cPaths = m->GetSelected( this );

		if( !cPaths.size() )
			break;
		if( pcMessage->GetCode() == M_OPEN_WITH )
		{
			if( m->m_pcManager )
				m->m_pcManager->Launch( GetWindow(), cPaths[0], true, m->m_pcCatalog->GetString( ID_MSG_ICONDIRVIEW_WINDOW_OPEN_WITH, "Open with..." ), false );
			break;
		}
		try
		{
			FileReference cRef( cPaths[0] );

			if( pcMessage->GetCode() == M_RENAME )
				m->ShowDialog( this, cRef.RenameDialog( this, NULL ) );
			else if( m->m_pcManager )
				m->ShowDialog( this, cRef.InfoDialog( this, new os::Message( M_REREAD ) ) );
		} catch( ... )
		{
		}
		break;
	}
	case M_MOVE_TO_TRASH:
	{
		std::vector < os::String > cSrcPaths = m->GetSelected( this );
		std::vector < os::String > cDstPaths;
		Path cTrash;

		if( !cSrcPaths.size() || !get_trash_path( &cTrash ) )
			break;
		for( uint i = 0; i < cSrcPaths.size(); i++ )
		{
			Path cDstPath = cTrash;

			cDstPath.Append( Path( cSrcPaths[i] ).GetLeaf() );
			cDstPaths.push_back( cDstPath.GetPath() );
		}
		/* Start file move */
		m->m_nJobsPending++;
		move_files( cDstPaths, cSrcPaths, Messenger( this ), new os::Message( M_JOB_END ) );
		break;
	}
	case M_EMPTY_TRASH:
	{
		std::vector < os::String > cPaths;
		Path cTrash;
		Directory cDir;
		String zEntry;

		if( !get_trash_path( &cTrash ) || open_directory( &cDir, cTrash ) < 0 )
		{
			m->ShowError( ID_MSG_ICONDIRVIEW_ERROR_OPEN_DIR, "The directory %s cannot be opened: %s", cTrash );
			break;
		}
		while( cDir.GetNextEntry( &zEntry ) == 1 )
		{
			if( !( zEntry == "." ) && !( zEntry == ".." ) )
			{
				Path cPath( cTrash );
				cPath.Append( zEntry );
				cPaths.push_back( cPath.GetPath() );
			}
		}
		if( cPaths.size() ) {
			m->m_nJobsPending++;
			delete_files( cPaths, Messenger( this ), new os::Message( M_JOB_END ) );
		}
		break;
	}
	case M_COPY:
	{
		os::Clipboard cClipboard;
		cClipboard.Lock();
		cClipboard.Clear();
		os::Message* pcMsg = cClipboard.GetData();

		std::vector < os::String > cPaths = m->GetSelected( this );
		for( uint i = 0; i < cPaths.size(); ++i )
			pcMsg->AddString( "file/path", cPaths[i] );

		cClipboard.Commit();
		cClipboard.Unlock();
		break;
	}
	case M_PASTE_COPY:
	case M_PASTE_MOVE:
	case M_PASTE_LINK:
	{
		os::Clipboard cClipboard;
		cClipboard.Lock();
		os::Message* pcMsg = cClipboard.GetData();
		if( pcMsg == NULL )
		{
			fprintf( stderr, "IconDirView: Got PASTE message while clipboard empty!\n" );
			cClipboard.Unlock();
			break;
		}

		os::Message cMsg = *pcMsg;	/* Take a copy of the message so we can unlock the clipboard */

		Private::file_op eAction;
		switch( pcMessage->GetCode() ) {
			case M_PASTE_COPY: eAction = Private::FILE_OP_COPY; break;
			case M_PASTE_MOVE: eAction = Private::FILE_OP_MOVE; break;
			case M_PASTE_LINK: eAction = Private::FILE_OP_LINK; break;
			default: ;
		}

		if( eAction == Private::FILE_OP_MOVE )
		{
			/* Clear the clipboard after cut & paste (but not after copy) */
			cClipboard.Clear();
			cClipboard.GetData();	/* Need to call this to make Clear() have effect (see Clipboard docs) */
			cClipboard.Commit();
		}
		cClipboard.Unlock();
		
		m->ProcessFileOps( &cMsg, m->m_cPath, eAction, this );
		break;
	}
	case M_JOB_END:
		m->m_nJobsPending--;
		break;
	case M_REREAD:
		ReRead();
		break;
	default:
		IconView::HandleMessage( pcMessage );
	}
}
//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void IconDirectoryView::MouseUp( const Point & cPosition, uint32_t nButtons, Message * pcData )
{
	if( pcData == NULL )
	{
		IconView::MouseUp( cPosition, nButtons, NULL );
		return;
	}
	StopScroll();

	const char *pzPath;

	if( pcData->FindString( "file/path", &pzPath ) != 0 )
	{
		IconView::MouseUp( cPosition, nButtons, NULL );
		return;
	}
	
	Path cDstDir;

	cDstDir = m->m_cPath;
		
	/* Check what icon is under the mouse */
	for( uint i = 0; i < GetIconCount(); i++ )
	{
		if( os::Rect( GetIconPosition( i ), GetIconPosition( i ) + GetIconSize() ).DoIntersect(
			ConvertToView( cPosition ) ) )
		{
			DirectoryIconData *pcData = static_cast < DirectoryIconData * >( GetIconData( i ) );
			if( S_ISDIR( pcData->m_sStat.st_mode ) )
			{
				//std::cout<<"Mouse "<<pcData->m_zPath.c_str()<<std::endl;
				cDstDir.Append( pcData->m_zPath.c_str() );
				break;
			}
		}
	}
	
	
	/* Moving icons around within the view, also onto one of themselves */
	bool bStay = cDstDir == m->m_cPath;
	const char *pzDragged;

	for( int i = 0; !bStay && pcData->FindString( "file/path", &pzDragged, i ) == 0; i++ )
	{
		bStay = cDstDir == Path( pzDragged );
	}
	bStay = bStay && m->m_cPath == Path( pzPath ).GetDir();

	if( bStay && ( GetView() == VIEW_DETAILS || GetView() == VIEW_LIST ) )
		return( IconView::MouseUp( cPosition, nButtons, NULL ) );
	
	if( bStay )
	{
		/* Move icon position */
		int i = 0;
		os::Point cDeltaMove;
		os::Point cStartPoint;
		
		if( pcData->FindPoint( "drag/start", &cStartPoint ) != 0 )
			return( os::IconView::MouseUp( cPosition, nButtons, NULL ) );
			
		/* Calculate move */
		cDeltaMove.x = ConvertToView( cPosition ).x - cStartPoint.x;
		cDeltaMove.y = ConvertToView( cPosition ).y - cStartPoint.y;
		
		while( pcData->FindString( "file/path", &pzPath, i ) == 0 )
		{
			/* Find in icon list */
			for( uint j = 0; j < GetIconCount(); j++ )
			{
				DirectoryIconData *pcData = static_cast < DirectoryIconData * >( GetIconData( j ) );
				Path cFilePath = m->m_cPath;
				cFilePath.Append( pcData->m_zPath );
				
				if( cFilePath == Path( pzPath ) )
				{
					/* Move icon */
					SetIconPosition( j, GetIconPosition( j ) + cDeltaMove );
				}
			}			
			i++;
		}
		return( os::IconView::MouseUp( cPosition, nButtons, NULL ) );
	} else
	{	/* Copying/moving files */
		Private::file_op eAction;
		if( os::Application::GetInstance()->GetQualifiers() & os::QUAL_ALT )
		{
			eAction = Private::FILE_OP_LINK;
		} else if( os::Application::GetInstance()->GetQualifiers() & os::QUAL_CTRL )
		{
			eAction = Private::FILE_OP_COPY;
		}
		else
		{
			eAction = Private::FILE_OP_MOVE;
		}
		
		m->ProcessFileOps( pcData, cDstDir, eAction, this );
		return( os::IconView::MouseUp( cPosition, nButtons, NULL ) );
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void IconDirectoryView::MouseMove( const Point & cNewPos, int nCode, uint32_t nButtons, Message * pcData )
{
	
	if( pcData == NULL )
	{
		IconView::MouseMove( cNewPos, nCode, nButtons, NULL );
		return;
	}
	if( nCode == MOUSE_OUTSIDE )
	{
		return;
	}
	if( nCode == MOUSE_EXITED )
	{
		StopScroll();
		return;
	}
	
	const char *pzPath;

	if( pcData->FindString( "file/path", &pzPath ) != 0 )
	{
		return;
	}

	Rect cBounds = GetBounds();

	if( GetView() == VIEW_ICONS || GetView() == VIEW_DETAILS )
	{
		if( cNewPos.y < cBounds.top + 20.0f )
		{
			StartScroll( SCROLL_UP );
		}
		else if( cNewPos.y > cBounds.bottom - 20.0f )
		{
			StartScroll( SCROLL_DOWN );
		}
		else
		{
			StopScroll();
		}
	}
	else if( GetView() == VIEW_LIST )
	{
		if( cNewPos.x < cBounds.left + 20.0f )
		{
			StartScroll( SCROLL_LEFT );
		}
		else if( cNewPos.x > cBounds.right - 20.0f )
		{
			StartScroll( SCROLL_RIGHT );
		}
		else
		{
			StopScroll();
		}
	}
	
	os::IconView::MouseMove( cNewPos, nCode, nButtons, pcData );
	
	/* Check what icon is under the mouse */
	
	for( uint i = 0; i < GetIconCount(); i++ )
	{
		if( os::Rect( GetIconPosition( i ), GetIconPosition( i ) + GetIconSize() ).DoIntersect(
				ConvertToView( cNewPos ) ) )
		{
			DirectoryIconData *pcIconData = static_cast < DirectoryIconData * >( GetIconData( i ) );
			if( S_ISDIR( pcIconData->m_sStat.st_mode ) )
			{
				Path cRowPath = m->m_cPath;

				cRowPath.Append( pcIconData->m_zPath.c_str() );
				os::String cSrcPath;
				for( int j = 0; pcData->FindString( "file/path", &cSrcPath, j) == 0; ++j )
				{
					if( cSrcPath == cRowPath )
						return;
				}
				SetIconSelected( i, true );
				return;
			}
			break;
		}
	}
}

