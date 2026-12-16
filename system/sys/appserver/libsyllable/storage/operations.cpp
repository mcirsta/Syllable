/*  libsyllable.so - the highlevel API library for Syllable
 *  Copyright (C) 1999 - 2001 Kurt Skauen
 *  Copyright (C) 2003 - 2004 The Syllable Team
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

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/xattr.h>

#include <string>
#include <vector>

#include <syllable/filesystem.h>

#include "../util/monotonic_time.h"
#include "detached_thread.h"
#include <gui/requesters.h>
#include <util/message.h>
#include <util/messenger.h>
#include <util/string.h>
#include <storage/path.h>
#include <storage/operations.h>

using namespace os;

/* Nothing is shown of what is done before that time, in microseconds. */
#define PROGRESS_TIME 500000

#define BUFFER_SIZE 65536

/* The window belongs to the thread that does the work, which ends it with
 * M_TERMINATE: when the user closes it, the work is cancelled. */
class OperationWindow : public ProgressRequester
{
public:
	OperationWindow( const String & cTitle, bool bCanSkip )
	: ProgressRequester( Rect( 50, 20, 350, 150 ), "progress_window", cTitle, bCanSkip ), m_bClosed( false )
	{
	}
	virtual bool OkToQuit()
	{
		m_bClosed = true;
		return ( false );
	}
	volatile bool m_bClosed;
};

/* Copies, moves or deletes files and directories in a thread of its own, and
 * asks the user what to do when something fails. */
class FileOperation
{
public:
	enum kind_t
	{ COPY, MOVE, DELETE };

	FileOperation( kind_t eKind, const std::vector<String>& cDstPaths, const std::vector<String>& cSrcPaths,
		const Messenger & cTarget, Message *pcMsg, bool bReplace, bool bDontOverwrite );
	~FileOperation();
	void Start();

private:
	enum result_t
	{ DONE, RETRY, SKIPPED, CANCELLED };

	static void *Entry( void *pData );
	bool	 Run();
	bool	 Confirm();

	result_t Copy( const String & cDst, const String & cSrc );
	result_t CopyDirectory( const String & cDst, const String & cSrc, const struct stat & sSrc );
	result_t CopyData( const String & cDst, const String & cSrc, const struct stat & sSrc );
	result_t CopyLink( const String & cDst, const String & cSrc );
	result_t Move( const String & cDst, const String & cSrc );
	result_t Delete( const String & cPath );
	result_t Remove( const String & cPath, bool bDirectory );
	result_t GetNames( const String & cPath, std::vector<String> *pcNames );
	result_t CheckDestination( const String & cDst, const struct stat & sSrc, bool bMerge, bool *pbReplace );
	void	 CopyAttributes( int nDst, int nSrc );
	void	 SetMode( int nDst, const struct stat & sSrc, mode_t nExtra );

	result_t Failed( const char *pzWhat, const String & cPath );
	void	 Show( const String & cPath );
	bool	 IsCancelled();

	kind_t m_eKind;
	std::vector<String> m_cDstPaths;
	std::vector<String> m_cSrcPaths;
	Messenger m_cTarget;
	Message *m_pcMsg;
	bool m_bReplace;
	bool m_bDontOverwrite;
	OperationWindow *m_pcWindow;
	bigtime_t m_nStart;
	std::vector<char> m_cBuffer;
};

static String append( const String & cDir, const String & cName )
{
	Path cPath( cDir );

	cPath.Append( cName );
	return ( cPath.GetPath() );
}

/* Whether cDst would be in the directory cSrc. */
static bool is_inside( const String & cDst, const String & cSrc )
{
	char *pzDir = realpath( Path( cDst ).GetDir().GetPath().c_str(), NULL );
	char *pzSrc = realpath( cSrc.c_str(), NULL );
	bool bInside = false;

	if( pzDir != NULL && pzSrc != NULL )
	{
		/* everything is in "/" */
		size_t nLength = strcmp( pzSrc, "/" ) == 0 ? 0 : strlen( pzSrc );

		bInside = strncmp( pzDir, pzSrc, nLength ) == 0 && ( pzDir[nLength] == '/' || pzDir[nLength] == '\0' );
	}
	free( pzDir );
	free( pzSrc );
	return ( bInside );
}

/* A name beside cPath that nothing has, for what is to replace it. */
static String new_name( const String & cPath )
{
	Path cOld( cPath );
	String cLeaf = cOld.GetLeaf();
	struct stat sStat;
	int i = 1;

	if( cLeaf.size() > NAME_MAX - 16 )
	{
		cLeaf = "copy";
	}
	String cNew = append( cOld.GetDir().GetPath(), cLeaf + ".new" );

	while( lstat( cNew.c_str(), &sStat ) == 0 )
	{
		String cName;

		cName.Format( "%s.new%d", cLeaf.c_str(), ++i );
		cNew = append( cOld.GetDir().GetPath(), cName );
	}
	return ( cNew );
}

static int write_all( int nFile, const char *pBuffer, size_t nSize )
{
	while( nSize > 0 )
	{
		ssize_t nLength = write( nFile, pBuffer, nSize );

		if( nLength < 0 && errno == EINTR )
		{
			continue;
		}
		if( nLength == 0 )
		{
			errno = ENOSPC;
		}
		if( nLength <= 0 )
		{
			return ( -1 );
		}
		pBuffer += nLength;
		nSize -= nLength;
	}
	return ( 0 );
}

FileOperation::FileOperation( kind_t eKind, const std::vector<String>& cDstPaths, const std::vector<String>& cSrcPaths,
	const Messenger & cTarget, Message *pcMsg, bool bReplace, bool bDontOverwrite )
: m_eKind( eKind ), m_cDstPaths( cDstPaths ), m_cSrcPaths( cSrcPaths ), m_cTarget( cTarget ), m_pcMsg( pcMsg ),
  m_bReplace( bReplace ), m_bDontOverwrite( bDontOverwrite ), m_pcWindow( NULL ), m_nStart( 0 )
{
}

FileOperation::~FileOperation()
{
	delete m_pcMsg;
}

void FileOperation::Start()
{
	errno = start_detached_thread( Entry, this );
	if( errno != 0 )
	{
		perror( "FileOperation::Start()" );
		if( m_pcMsg != NULL )
		{
			m_pcMsg->AddBool( "success", false );
			m_cTarget.SendMessage( m_pcMsg );
		}
		delete this;
	}
}

void *FileOperation::Entry( void *pData )
{
	FileOperation *pcThis = static_cast < FileOperation * >( pData );
	bool bSuccess = pcThis->Run();

	if( pcThis->m_pcWindow != NULL )
	{
		pcThis->m_pcWindow->PostMessage( M_TERMINATE );
	}
	if( pcThis->m_pcMsg != NULL )
	{
		pcThis->m_pcMsg->AddBool( "success", bSuccess );
		pcThis->m_cTarget.SendMessage( pcThis->m_pcMsg );
	}
	delete pcThis;
	return ( NULL );
}

bool FileOperation::Run()
{
	if( m_eKind == DELETE && !Confirm() )
	{
		return ( false );
	}
	m_nStart = monotonic_time();
	for( size_t i = 0; i < m_cSrcPaths.size(); ++i )
	{
		struct stat sStat;
		result_t eResult;

		if( m_eKind != DELETE && lstat( m_cSrcPaths[i].c_str(), &sStat ) == 0 && S_ISDIR( sStat.st_mode ) &&
			is_inside( m_cDstPaths[i], m_cSrcPaths[i] ) )
		{
			String cText;

			cText.Format( "The directory\n%s\ncannot go into itself.", m_cSrcPaths[i].c_str() );
			Alert *pcAlert = new Alert( "Error:", cText, Alert::ALERT_WARNING, 0, "OK", NULL );

			pcAlert->Go();
			continue;
		}
		if( m_eKind == DELETE )
		{
			eResult = Delete( m_cSrcPaths[i] );
		}
		else if( m_eKind == MOVE )
		{
			eResult = Move( m_cDstPaths[i], m_cSrcPaths[i] );
		}
		else
		{
			eResult = Copy( m_cDstPaths[i], m_cSrcPaths[i] );
		}
		if( eResult == CANCELLED )
		{
			return ( false );
		}
	}
	return ( true );
}

/* Asks before something is deleted. */
bool FileOperation::Confirm()
{
	String cText;

	if( m_cSrcPaths.size() == 1 )
	{
		String cName = Path( m_cSrcPaths[0] ).GetLeaf();
		struct stat sStat;

		if( lstat( m_cSrcPaths[0].c_str(), &sStat ) == 0 && S_ISDIR( sStat.st_mode ) )
		{
			cText.Format( "Are you sure you want to delete\nthe directory \"%s\"\nand all that is in it?", cName.c_str() );
		}
		else
		{
			cText.Format( "Are you sure you want to delete\n\"%s\"?", cName.c_str() );
		}
	}
	else
	{
		cText.Format( "Are you sure you want to delete these %i entries?", int( m_cSrcPaths.size() ) );
	}
	Alert *pcAlert = new Alert( "Verify file deletion:", cText, Alert::ALERT_QUESTION, 0, "No", "Yes", NULL );

	return ( pcAlert->Go() == 1 );
}

/* Says what did not work, and why as errno has it. Returns RETRY, SKIPPED or
 * CANCELLED as the user wants it. */
FileOperation::result_t FileOperation::Failed( const char *pzWhat, const String & cPath )
{
	String cText;

	cText.Format( "%s\n%s\nError: %s", pzWhat, cPath.c_str(), strerror( errno ) );
	Alert *pcAlert = new Alert( "Error:", cText, Alert::ALERT_WARNING, 0, "Skip", "Retry", "Cancel", NULL );

	switch ( pcAlert->Go() )
	{
	case 1:
		return ( RETRY );
	case 2:
		return ( CANCELLED );
	default:
		return ( SKIPPED );
	}
}

/* Shows what is done now, in a window that comes only if it takes a moment. */
void FileOperation::Show( const String & cPath )
{
	static const char *const apzTitles[] = { "Copy files:", "Move files:", "Delete files:" };
	Path cFile( cPath );
	bool bNew = m_pcWindow == NULL;

	if( bNew )
	{
		if( monotonic_time() - m_nStart < PROGRESS_TIME )
		{
			return;
		}
		m_pcWindow = new OperationWindow( apzTitles[m_eKind], m_eKind != DELETE );
	}
	m_pcWindow->Lock();
	m_pcWindow->SetPathName( cFile.GetDir().GetPath() );
	m_pcWindow->SetFileName( cFile.GetLeaf() );
	if( bNew )
	{
		m_pcWindow->Show();
	}
	m_pcWindow->Unlock();
}

bool FileOperation::IsCancelled()
{
	return ( m_pcWindow != NULL && ( m_pcWindow->m_bClosed || m_pcWindow->DoCancel() ) );
}

/* Looks at what has the name already and asks whether to replace it, which
 * is left to the caller. Sets *pbReplace if there is something. With bMerge a
 * directory goes into the one that is there. */
FileOperation::result_t FileOperation::CheckDestination( const String & cDst, const struct stat & sSrc, bool bMerge, bool *pbReplace )
{
	struct stat sDst;

	*pbReplace = false;
	while( lstat( cDst.c_str(), &sDst ) == 0 )
	{
		if( sSrc.st_dev == sDst.st_dev && sSrc.st_ino == sDst.st_ino )
		{
			String cText;

			cText.Format( "Source and destination are the same:\n%s", cDst.c_str() );
			Alert *pcAlert = new Alert( "Error:", cText, Alert::ALERT_WARNING, 0, "OK", NULL );

			pcAlert->Go();
			return ( SKIPPED );
		}
		if( bMerge && S_ISDIR( sDst.st_mode ) && S_ISDIR( sSrc.st_mode ) )
		{
			return ( DONE );
		}
		if( m_bDontOverwrite )
		{
			return ( SKIPPED );
		}
		/* What is there would have to go before the new one is whole */
		if( S_ISDIR( sDst.st_mode ) || S_ISDIR( sSrc.st_mode ) )
		{
			errno = EEXIST;
			result_t eResult = Failed( S_ISDIR( sDst.st_mode ) ? "Cannot replace the directory" :
				"Cannot put a directory in the place of", cDst );

			if( eResult != RETRY )
			{
				return ( eResult );
			}
			continue;
		}
		if( !m_bReplace )
		{
			String cText;

			cText.Format( "The file\n%s\nalready exists. Would you like to replace it?", cDst.c_str() );
			Alert *pcAlert = new Alert( "Replace:", cText, Alert::ALERT_QUESTION, 0,
				"Skip", "Skip all", "Replace", "Replace all", "Cancel", NULL );

			switch ( pcAlert->Go() )
			{
			case 1:	// Skip all
				m_bDontOverwrite = true;
				return ( SKIPPED );
			case 2:	// Replace
				break;
			case 3:	// Replace all
				m_bReplace = true;
				break;
			case 4:	// Cancel
				return ( CANCELLED );
			default:	// Skip
				return ( SKIPPED );
			}
		}
		*pbReplace = true;
		break;
	}
	return ( DONE );
}

/* Syllable's attributes are the extended attributes "user.NAME": each is
 * copied whole, with its type. A file system that has none goes without. */
void FileOperation::CopyAttributes( int nDst, int nSrc )
{
	ssize_t nSize = flistxattr( nSrc, NULL, 0 );

	if( nSize <= 0 )
	{
		return;
	}
	std::vector<char> cNames( nSize );
	std::vector<char> cValue;

	nSize = flistxattr( nSrc, cNames.data(), cNames.size() );
	for( const char *pzName = cNames.data(); pzName < cNames.data() + nSize; pzName += strlen( pzName ) + 1 )
	{
		struct attr_info sInfo;
		ssize_t nLength;

		if( strncmp( pzName, "user.", 5 ) != 0 || stat_attr( nSrc, pzName + 5, &sInfo ) < 0 )
		{
			continue;
		}
		cValue.resize( sInfo.ai_size );
		nLength = fgetxattr( nSrc, pzName, cValue.data(), cValue.size() );
		if( nLength >= 0 )
		{
			write_attr( nDst, pzName + 5, sInfo.ai_type, cValue.data(), nLength );
		}
	}
}

/* A copy gets the mode as a new file does, without what nExtra let us do with
 * it until now; what is moved to another disk keeps all that it can. */
void FileOperation::SetMode( int nDst, const struct stat & sSrc, mode_t nExtra )
{
	struct stat sDst;

	if( m_eKind == MOVE )
	{
		struct timespec asTimes[2] = { sSrc.st_atim, sSrc.st_mtim };

		/* a program that runs as its owner must not become one of ours */
		mode_t nMode = fchown( nDst, sSrc.st_uid, sSrc.st_gid ) < 0 ? 01777 : 07777;

		fchmod( nDst, sSrc.st_mode & nMode );
		futimens( nDst, asTimes );
	}
	else if( nExtra != 0 && fstat( nDst, &sDst ) == 0 )
	{
		fchmod( nDst, sDst.st_mode & 0777 & ~nExtra );
	}
}

FileOperation::result_t FileOperation::CopyData( const String & cDst, const String & cSrc, const struct stat & sSrc )
{
	mode_t nExtra = ( S_IRUSR | S_IWUSR ) & ~sSrc.st_mode;
	result_t eResult = DONE;
	int nSrc = open( cSrc.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC );

	if( nSrc < 0 )
	{
		return ( Failed( "Cannot read", cSrc ) );
	}
	int nDst = open( cDst.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, ( sSrc.st_mode & 0777 ) | nExtra );

	if( nDst < 0 )
	{
		eResult = Failed( "Cannot write", cDst );
		close( nSrc );
		return ( eResult );
	}
	m_cBuffer.resize( BUFFER_SIZE );
	while( eResult == DONE )
	{
		ssize_t nLength = read( nSrc, m_cBuffer.data(), m_cBuffer.size() );

		if( nLength == 0 )
		{
			break;
		}
		if( nLength < 0 )
		{
			if( errno != EINTR )
			{
				eResult = Failed( "Cannot read", cSrc );
			}
		}
		else if( write_all( nDst, m_cBuffer.data(), nLength ) < 0 )
		{
			eResult = Failed( "Cannot write", cDst );
		}
		else if( m_pcWindow == NULL )
		{
			Show( cSrc );
		}
		else if( IsCancelled() )
		{
			eResult = CANCELLED;
		}
		else if( m_pcWindow->DoSkip() )
		{
			eResult = SKIPPED;
		}
	}
	if( eResult == DONE )
	{
		CopyAttributes( nDst, nSrc );
		SetMode( nDst, sSrc, nExtra );
	}
	if( close( nDst ) < 0 && eResult == DONE )
	{
		eResult = Failed( "Cannot write", cDst );
	}
	close( nSrc );
	if( eResult != DONE )
	{
		unlink( cDst.c_str() );
	}
	return ( eResult );
}

FileOperation::result_t FileOperation::CopyLink( const String & cDst, const String & cSrc )
{
	char zTarget[PATH_MAX];
	ssize_t nLength = readlink( cSrc.c_str(), zTarget, sizeof( zTarget ) - 1 );

	if( nLength < 0 )
	{
		return ( Failed( "Cannot read", cSrc ) );
	}
	zTarget[nLength] = '\0';
	if( symlink( zTarget, cDst.c_str() ) < 0 )
	{
		return ( Failed( "Cannot create the link", cDst ) );
	}
	return ( DONE );
}

FileOperation::result_t FileOperation::GetNames( const String & cPath, std::vector<String> *pcNames )
{
	for( ;; )
	{
		DIR *pDir = opendir( cPath.c_str() );

		if( pDir != NULL )
		{
			pcNames->clear();
			errno = 0;
			while( struct dirent *psEntry = readdir( pDir ) )
			{
				if( strcmp( psEntry->d_name, "." ) != 0 && strcmp( psEntry->d_name, ".." ) != 0 )
				{
					pcNames->push_back( psEntry->d_name );
				}
			}
			int nError = errno;

			closedir( pDir );
			if( nError == 0 )
			{
				return ( DONE );
			}
			errno = nError;
		}
		result_t eResult = Failed( "Cannot read the directory", cPath );

		if( eResult != RETRY )
		{
			return ( eResult );
		}
	}
}

FileOperation::result_t FileOperation::Remove( const String & cPath, bool bDirectory )
{
	while( ( bDirectory ? rmdir( cPath.c_str() ) : unlink( cPath.c_str() ) ) < 0 )
	{
		result_t eResult = Failed( "Cannot delete", cPath );

		if( eResult != RETRY )
		{
			return ( eResult );
		}
	}
	return ( DONE );
}

/* The owner can write in the new directory until all is in it. */
FileOperation::result_t FileOperation::CopyDirectory( const String & cDst, const String & cSrc, const struct stat & sSrc )
{
	mode_t nExtra = S_IRWXU & ~sSrc.st_mode;
	std::vector<String> cNames;
	struct stat sDst;
	result_t eResult = GetNames( cSrc, &cNames );
	bool bNew = lstat( cDst.c_str(), &sDst ) < 0;

	if( eResult != DONE )
	{
		return ( eResult );
	}
	while( bNew && mkdir( cDst.c_str(), ( sSrc.st_mode & 0777 ) | nExtra ) < 0 )
	{
		eResult = Failed( "Cannot create the directory", cDst );
		if( eResult != RETRY )
		{
			return ( eResult );
		}
	}

	bool bAll = true;

	for( size_t i = 0; i < cNames.size(); ++i )
	{
		eResult = Copy( append( cDst, cNames[i] ), append( cSrc, cNames[i] ) );
		if( eResult == CANCELLED )
		{
			return ( eResult );
		}
		if( eResult != DONE )
		{
			bAll = false;
		}
	}

	if( bNew )
	{
		int nSrc = open( cSrc.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC );
		int nDst = open( cDst.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC );

		if( nSrc >= 0 && nDst >= 0 )
		{
			CopyAttributes( nDst, nSrc );
			SetMode( nDst, sSrc, nExtra );
		}
		close( nSrc );
		close( nDst );
	}
	if( m_eKind == MOVE && bAll )
	{
		return ( Remove( cSrc, true ) );
	}
	return ( bAll ? DONE : SKIPPED );
}

/* Copies, and deletes the source afterwards if it is to be moved and all of it
 * is copied. What is replaced goes only once the new file is whole. */
FileOperation::result_t FileOperation::Copy( const String & cDst, const String & cSrc )
{
	struct stat sSrc;
	bool bReplace;
	result_t eResult;

	if( IsCancelled() )
	{
		return ( CANCELLED );
	}
	while( lstat( cSrc.c_str(), &sSrc ) < 0 )
	{
		eResult = Failed( "Cannot read", cSrc );
		if( eResult != RETRY )
		{
			return ( eResult );
		}
	}
	eResult = CheckDestination( cDst, sSrc, true, &bReplace );
	if( eResult != DONE )
	{
		return ( eResult );
	}
	Show( cSrc );

	if( S_ISDIR( sSrc.st_mode ) )
	{
		return ( CopyDirectory( cDst, cSrc, sSrc ) );
	}

	String cNew = bReplace ? new_name( cDst ) : cDst;

	do
	{
		if( S_ISLNK( sSrc.st_mode ) )
		{
			eResult = CopyLink( cNew, cSrc );
		}
		else if( S_ISREG( sSrc.st_mode ) )
		{
			eResult = CopyData( cNew, cSrc, sSrc );
		}
		else
		{
			errno = ENOTSUP;
			eResult = Failed( "Cannot copy a device or pipe", cSrc );
		}
		if( eResult == DONE && bReplace && rename( cNew.c_str(), cDst.c_str() ) < 0 )
		{
			eResult = Failed( "Cannot replace", cDst );
			unlink( cNew.c_str() );
		}
	} while( eResult == RETRY );

	if( eResult == DONE && m_eKind == MOVE )
	{
		eResult = Remove( cSrc, false );
	}
	return ( eResult );
}

FileOperation::result_t FileOperation::Move( const String & cDst, const String & cSrc )
{
	struct stat sSrc;
	struct stat sDir;
	bool bReplace;
	result_t eResult;

	if( IsCancelled() )
	{
		return ( CANCELLED );
	}
	while( lstat( cSrc.c_str(), &sSrc ) < 0 )
	{
		eResult = Failed( "Cannot find", cSrc );
		if( eResult != RETRY )
		{
			return ( eResult );
		}
	}
	/* To another disk it has to be copied */
	if( stat( Path( cDst ).GetDir().GetPath().c_str(), &sDir ) == 0 && sDir.st_dev != sSrc.st_dev )
	{
		return ( Copy( cDst, cSrc ) );
	}
	eResult = CheckDestination( cDst, sSrc, false, &bReplace );
	if( eResult != DONE )
	{
		return ( eResult );
	}
	Show( cSrc );

	while( rename( cSrc.c_str(), cDst.c_str() ) < 0 )
	{
		eResult = Failed( "Cannot move", cSrc );
		if( eResult != RETRY )
		{
			return ( eResult );
		}
	}
	return ( DONE );
}

FileOperation::result_t FileOperation::Delete( const String & cPath )
{
	struct stat sStat;
	result_t eResult;

	if( IsCancelled() )
	{
		return ( CANCELLED );
	}
	Show( cPath );
	if( lstat( cPath.c_str(), &sStat ) < 0 || !S_ISDIR( sStat.st_mode ) )
	{
		return ( Remove( cPath, false ) );
	}

	std::vector<String> cNames;
	bool bAll = true;

	eResult = GetNames( cPath, &cNames );
	if( eResult != DONE )
	{
		return ( eResult );
	}
	for( size_t i = 0; i < cNames.size(); ++i )
	{
		eResult = Delete( append( cPath, cNames[i] ) );
		if( eResult == CANCELLED )
		{
			return ( eResult );
		}
		if( eResult != DONE )
		{
			bAll = false;
		}
	}
	return ( bAll ? Remove( cPath, true ) : SKIPPED );
}

/** Copies files and directories in the background.
 * \par Description:
 *	Each of the source paths is copied to the destination path with the
 *	same index, which is the new name and not the directory for it. The
 *	user is asked before a file is replaced and when something fails. A
 *	window shows what is done if it takes more than a moment.
 * \param cDstPaths - The new paths.
 * \param cSrcPaths - What to copy.
 * \param cMsgTarget - Where pcFinishMsg goes.
 * \param pcFinishMsg - Sent at the end, or NULL. It gets the bool "success",
 *	false when the user has cancelled.
 * \param bReplace - Replace files without asking.
 * \param bDontOverwrite - Skip files that are there without asking.
 *****************************************************************************/
void os::copy_files( const std::vector < os::String > &cDstPaths, const std::vector < os::String > &cSrcPaths, const Messenger & cMsgTarget, Message* pcFinishMsg,
					bool bReplace, bool bDontOverwrite )
{
	( new FileOperation( FileOperation::COPY, cDstPaths, cSrcPaths, cMsgTarget, pcFinishMsg, bReplace, bDontOverwrite ) )->Start();
}

/** Moves files and directories in the background.
 * \sa copy_files()
 *****************************************************************************/
void os::move_files( const std::vector < os::String > &cDstPaths, const std::vector < os::String > &cSrcPaths, const Messenger & cMsgTarget, Message* pcFinishMsg,
					bool bReplace, bool bDontOverwrite )
{
	( new FileOperation( FileOperation::MOVE, cDstPaths, cSrcPaths, cMsgTarget, pcFinishMsg, bReplace, bDontOverwrite ) )->Start();
}

/** Deletes files, and directories with all that is in them, after the user
 * has said yes.
 * \sa copy_files()
 *****************************************************************************/
void os::delete_files( const std::vector < os::String > &cPaths, const Messenger & cMsgTarget, Message* pcFinishMsg )
{
	( new FileOperation( FileOperation::DELETE, std::vector<String>(), cPaths, cMsgTarget, pcFinishMsg, false, false ) )->Start();
}
