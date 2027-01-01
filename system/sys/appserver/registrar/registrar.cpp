/*  Registrar
 *  Copyright (C) 2004 Arno Klenke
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
 
#include "registrar.h" 

using namespace os;

/* The places of the icons that come with the system */
#define ICON( name ) SYLLABLE_ICONS name ".png"

/* Where an application puts the file that describes it, as on Linux */
static const char APPLICATIONS[] = "/usr/share/applications";

/* Once nothing has changed there for this long, the list is out of date: a
   file that is being written is not read half. */
static const bigtime_t APPLICATIONS_QUIET = 500000;

enum { APPLICATIONS_TIMER = 1 };

/* The category in the menu for the categories in the files, the main ones of
   the desktop menu specification; every other one is "Other". */
static const struct
{
	const char* pzFile;
	const char* pzMenu;
} g_asCategories[] = {
	{ "Settings", "Settings" },
	{ "Network", "Internet" },
	{ "AudioVideo", "Media" },
	{ "Audio", "Media" },
	{ "Video", "Media" },
	{ "Graphics", "Media" },
	{ "Office", "Office" },
	{ "Development", "Development" },
	{ "Game", "Games" },
	{ "System", "System Tools" },
};

/* The types that the system knows. A type that the user has changed is in the
   settings, in the place of the one here. */
static const struct
{
	const char* pzMimeType;
	const char* pzName;
	const char* pzIcon;
	const char* pzExtensions;
} g_asTypes[] = {
	{ "text/plain", "Text", "", "txt log conf" },
	{ "text/html", "Web page", "", "html htm" },
	{ "text/x-csrc", "C source code", ICON( "filetypes/text_csource" ), "c cpp cc" },
	{ "text/x-chdr", "C header", ICON( "filetypes/text_header" ), "h hpp" },
	{ "image/png", "PNG image", ICON( "filetypes/image_png" ), "png" },
	{ "image/jpeg", "JPEG image", ICON( "filetypes/image_jpeg" ), "jpg jpeg" },
	{ "image/gif", "GIF image", ICON( "filetypes/image_gif" ), "gif" },
	{ "video/mp4", "MP4 video", ICON( "filetypes/video_mpeg" ), "mp4 m4v" },
	{ "video/quicktime", "QuickTime video", ICON( "filetypes/video_mpeg" ), "mov" },
	{ "video/x-matroska", "Matroska video", ICON( "filetypes/video_mpeg" ), "mkv" },
	{ "audio/mp4", "MPEG-4 audio", ICON( "filetypes/audio_mp3" ), "m4a" },
	{ "audio/mpeg", "MPEG audio", ICON( "filetypes/audio_mp3" ), "mp3 mp2" },
	{ "audio/flac", "FLAC audio", ICON( "filetypes/audio_mp3" ), "flac" },
	{ "audio/wav", "WAVE audio", ICON( "filetypes/audio_mp3" ), "wav" },
	{ "audio/ogg", "Ogg audio", ICON( "filetypes/audio_mp3" ), "ogg oga opus" },
	{ "audio/x-matroska", "Matroska audio", ICON( "filetypes/audio_mp3" ), "mka" },
	{ "video/mpeg", "MPEG video", ICON( "filetypes/video_mpeg" ), "mpg mpeg" },
	{ "video/mp2t", "MPEG transport stream", ICON( "filetypes/video_mpeg" ), "ts mts m2ts" },
	{ "video/x-msvideo", "AVI video", ICON( "filetypes/video_mpeg" ), "avi" },
	{ "video/webm", "WebM video", ICON( "filetypes/video_mpeg" ), "webm" },
};

/* The home directory of a user. */
static os::String HomeOf( const os::String& zUser )
{
	struct passwd* psUser = getpwnam( zUser.c_str() );
	if( psUser != NULL )
		return( psUser->pw_dir );
	return( zUser == "root" ? os::String( "/root" ) : os::String( "/home/" ) + zUser );
}

Registrar::Registrar()
			: Application( "registrar" )
{
	m_cUsers.clear();
	m_pcAppMonitor = NULL;

	for( const auto& sType : g_asTypes )
	{
		FileType cFileType;
		std::istringstream cList( sType.pzExtensions );
		std::string zExt;
		cFileType.m_bSystem = true;
		cFileType.m_zMimeType = sType.pzMimeType;
		cFileType.m_zIdentifier = sType.pzName;
		cFileType.m_zIcon = sType.pzIcon;
		while( cList >> zExt )
			cFileType.m_cExtensions.push_back( zExt );
		m_cSystemTypes.push_back( cFileType );
	}

	/* Load the database of the user whose session it is. init starts the
	   registrar with the session, as that user. */
	struct passwd* psUser = getpwuid( getuid() );
	LoadTypes( psUser != NULL ? psUser->pw_name : "root", GetMsgPort(), -1 );
	
	/* Who sees the event asks for the list: the port has to be there before
	   it. The messages wait until Run(). */
	make_port_public( GetMsgPort() );
	
	/* Create application list event */
	m_pcAppListEvent = os::Event::Register( "os/Registrar/AppList", "Called when the application list has changed", this,
											os::M_REPLY );
}

Registrar::~Registrar()
{
	delete( m_pcAppListEvent );
	delete( m_pcAppMonitor );
}

/* Save what one user has changed in the database */
void Registrar::SaveDatabase( os::String zUser )
{
	RegistrarUser* psUser = GetUser( zUser );
	if( psUser == NULL || !psUser->m_bChanged )
		return;

	String zPath = HomeOf( zUser ) + "/Settings";
	struct stat sStat;
	if( lstat( zPath.c_str(), &sStat ) < 0 )
		mkdir( zPath.c_str(), 0700 );
	zPath += "/registrar";
	File* pcFile = new File();
	if( pcFile->SetTo( zPath, O_RDWR | O_CREAT ) < 0 )
	{
		fprintf( stderr, "Error: Could not write to %s\n", zPath.c_str() );
		delete( pcFile );
		return;
	}
	Settings* pcSettings = new Settings( pcFile );
	int32_t nCount = 0;
	for( const FileType& cFileType : psUser->m_cTypes )
	{
		if( cFileType.m_bSystem )
			continue;
		os::Message cType;

		cType.AddString( "mimetype", cFileType.m_zMimeType );
		cType.AddString( "identifier", cFileType.m_zIdentifier );
		cType.AddString( "icon", cFileType.m_zIcon );
		cType.AddString( "default_handler", cFileType.m_zDefaultHandler );
		cType.AddInt32( "extension_count", cFileType.m_cExtensions.size() );
		for( const os::String& zExtension : cFileType.m_cExtensions )
			cType.AddString( "extension", zExtension );
		cType.AddInt32( "handler_count", cFileType.m_cHandlers.size() );
		for( const os::String& zHandler : cFileType.m_cHandlers )
			cType.AddString( "handler", zHandler );
		pcSettings->SetMessage( "type", cType, nCount++ );
	}
	pcSettings->SetInt32( "type_count", nCount );
	if( pcSettings->Save() == 0 )
		psUser->m_bChanged = false;
	delete( pcSettings );
}

/* Load filetype database for one user */
void Registrar::LoadTypes( os::String zUser, port_id hPort, int64_t nProcess )
{
	/* Check if the database is already loaded */
	for( uint i = 0; i < m_cUsers.size(); i++ )
	{
		if( m_cUsers[i].m_zUser == zUser )
		{
			RegistrarClient sClient;
			sClient.m_hPort = hPort;
			sClient.m_nProcess = nProcess;
			//fprintf( stderr, "Database for user %s now has %i users (New user %i)\n", zUser.c_str(), 
				//m_cUsers[i].m_cClients.size() + 1, (int)nProcess );
			m_cUsers[i].m_cClients.push_back( sClient );
			return;
		}
	}
	
	/* Create a new user */
	RegistrarUser cUser;
	RegistrarClient sClient;
	
	cUser.m_zUser = zUser;
	cUser.m_cClients.clear();
	cUser.m_bAppListValid = false;
	cUser.m_cApps.clear();
	
	sClient.m_hPort = hPort;
	sClient.m_nProcess = nProcess;
	cUser.m_cClients.push_back( sClient );
	
	cUser.m_bChanged = false;

	File* pcFile = new File();
	if( pcFile->SetTo( HomeOf( zUser ) + "/Settings/registrar" ) < 0 )
		delete( pcFile );
	else
	{
		Settings* pcSettings = new Settings( pcFile );
		int32_t nTypeCount = 0;
		if( pcSettings->Load() < 0 )
			fprintf( stderr, "Database for user %s invalid\n", zUser.c_str() );
		else
			nTypeCount = pcSettings->GetInt32( "type_count", 0 );
		for( int j = 0; j < nTypeCount; j++ )
		{
			FileType cFileType;
			os::Message cType;

			if( pcSettings->FindMessage( "type", &cType, j ) < 0 )
				break;

			cFileType.m_bSystem = false;
			cType.FindString( "mimetype", &cFileType.m_zMimeType );
			cType.FindString( "identifier", &cFileType.m_zIdentifier );
			cType.FindString( "icon", &cFileType.m_zIcon );
			cType.FindString( "default_handler", &cFileType.m_zDefaultHandler );

			int32_t nExtensionCount = 0;
			cType.FindInt32( "extension_count", &nExtensionCount );
			for( int k = 0; k < nExtensionCount; k++ )
			{
				os::String zExt;
				if( cType.FindString( "extension", &zExt, k ) == 0 )
					cFileType.m_cExtensions.push_back( zExt );
			}
			int32_t nHandlerCount = 0;
			cType.FindInt32( "handler_count", &nHandlerCount );
			for( int k = 0; k < nHandlerCount; k++ )
			{
				os::String zHandler;
				if( cType.FindString( "handler", &zHandler, k ) == 0 )
					cFileType.m_cHandlers.push_back( zHandler );
			}
			cUser.m_cTypes.push_back( cFileType );
		}
		delete( pcSettings );
	}

	/* The system's, except those that the user has changed */
	for( const FileType& cFileType : m_cSystemTypes )
		if( FindType( cUser.m_cTypes, cFileType.m_zMimeType ) == NULL )
			cUser.m_cTypes.push_back( cFileType );
	m_cUsers.push_back( cUser );
}

RegistrarUser* Registrar::GetUser( const os::String& zUser )
{
	/* Search user */
	for( uint i = 0; i < m_cUsers.size(); i++ )
	{
		if( m_cUsers[i].m_zUser == zUser )
		{	
			return( &m_cUsers[i] );
		}
	}
	return( NULL );
}

/* Return the type in a list, NULL if it is not there */
const FileType* Registrar::FindType( const std::vector<FileType>& cTypes, const os::String& zMimeType )
{
	for( const FileType& cType : cTypes )
		if( cType.m_zMimeType == zMimeType )
			return( &cType );
	return( NULL );
}

/* Return a type identified with its user and mimetype */
FileType* Registrar::GetType( const os::String& zUser, const os::String& zMimeType )
{
	/* Search user */
	for( uint i = 0; i < m_cUsers.size(); i++ )
	{
		if( m_cUsers[i].m_zUser == zUser )
		{	
			/* Search the mimetype */
			for( uint j = 0; j < m_cUsers[i].m_cTypes.size(); j++ )
			{
				if( m_cUsers[i].m_cTypes[j].m_zMimeType == zMimeType )
				{
					return( &m_cUsers[i].m_cTypes[j] );
				}
			}
			break;
		}
	}
	return( NULL );
}

/* Return a type that is to be changed: it belongs to the user from now on */
void Registrar::TypeChanges( const os::String& zUser, FileType* pcType )
{
	pcType->m_bSystem = false;
	GetUser( zUser )->m_bChanged = true;
}

void Registrar::Login( Message* pcMessage )
{
	/* Extract parameters */
	os::String zUser;
	int64_t nPort;
	port_id hPort;
	int64_t nProcess = -1;
	
	if( pcMessage->FindString( "user", &zUser ) != 0 ||
		pcMessage->FindInt64( "port", &nPort ) != 0 )
	{
		pcMessage->SendReply( REGISTRAR_ERROR );
		return;
	}
	
	pcMessage->FindInt64( "process", &nProcess );
	
	hPort = nPort;
	
	//std::cout<<"User "<<zUser.c_str()<<" Port "<<hPort<<std::endl;
	
	/* Load the database of the user */
	LoadTypes( zUser, hPort, nProcess );
	
	pcMessage->SendReply( REGISTRAR_OK );
}

void Registrar::Logout( Message* pcMessage )
{
	/* Extract parameters */
	os::String zUser;
	int64_t nPort;
	port_id hPort;
	bool bAll = false;
	
	
	if( pcMessage->FindString( "user", &zUser ) != 0 ||
		pcMessage->FindInt64( "port", &nPort ) != 0 )
	{
		return;
	}
	
	pcMessage->FindBool( "all", &bAll );
	
	hPort = nPort;
	
	
	//std::cout<<"Logout user "<<zUser.c_str()<<" port "<<hPort<<std::endl;
	
	/* Search for this user and port */
	for( uint i = 0; i < m_cUsers.size(); i++ )
	{
		if( m_cUsers[i].m_zUser == zUser )
		{
			for( uint j = 0; j < m_cUsers[i].m_cClients.size(); j++ )
			{
				if( m_cUsers[i].m_cClients[j].m_hPort == hPort )
				{
					/* Found it */
					//std::cout<<"Logout"<<std::endl;
					SaveDatabase( zUser );
					//if( bAll )
					//	fprintf( stderr, "Closing all clients of the database\n" );
					m_cUsers[i].m_cClients.erase( m_cUsers[i].m_cClients.begin() + j );
					//fprintf( stderr, "Database for user %s now has %i users\n", zUser.c_str(), 
					//m_cUsers[i].m_cClients.size() );
					
					if( m_cUsers[i].m_cClients.size() == 0 || bAll )
					{
						/* Remove user database */
						m_cUsers.erase( m_cUsers.begin() + i );
						//fprintf( stderr, "Database for user %s unloaded\n", zUser.c_str() );
					}
					
					return;
				}
			}
			return;
		}
	}
}

/* Return the number of registered file types, or with "system" of those that the
   system has */
void Registrar::GetTypeCount( Message* pcMessage )
{
	os::String zUser;
	bool bSystem = false;
	const RegistrarUser* psUser;

	if( pcMessage->FindString( "user", &zUser ) != 0 || ( psUser = GetUser( zUser ) ) == NULL )
	{
		pcMessage->SendReply( REGISTRAR_ERROR );
		return;
	}
	pcMessage->FindBool( "system", &bSystem );
	os::Message cReply( REGISTRAR_OK );
	cReply.AddInt32( "count", bSystem ? m_cSystemTypes.size() : psUser->m_cTypes.size() );
	pcMessage->SendReply( &cReply );
}

/* Return a requested type: the one with the mimetype or the index, or with
   "system" the one that the system has */
void Registrar::GetType( Message* pcMessage )
{
	os::String zUser;
	os::String zMimeType;
	int32_t nIndex = -1;
	bool bSystem = false;
	RegistrarUser* psUser = NULL;
	const FileType* pcType = NULL;

	if( pcMessage->FindString( "user", &zUser ) == 0 && ( psUser = GetUser( zUser ) ) != NULL )
	{
		pcMessage->FindBool( "system", &bSystem );
		const std::vector<FileType>& cTypes = bSystem ? m_cSystemTypes : psUser->m_cTypes;
		if( pcMessage->FindString( "mimetype", &zMimeType ) == 0 )
			pcType = FindType( cTypes, zMimeType );
		else if( pcMessage->FindInt32( "index", &nIndex ) == 0 && nIndex >= 0 && (size_t)nIndex < cTypes.size() )
			pcType = &cTypes[nIndex];
	}
	if( pcType == NULL )
	{
		pcMessage->SendReply( REGISTRAR_ERROR );
		return;
	}
	os::Message cReply( REGISTRAR_OK );
	cReply.AddString( "mimetype", pcType->m_zMimeType );
	cReply.AddString( "identifier", pcType->m_zIdentifier );
	cReply.AddString( "icon", pcType->m_zIcon );
	cReply.AddInt32( "extension_count", pcType->m_cExtensions.size() );
	for( const os::String& zExtension : pcType->m_cExtensions )
		cReply.AddString( "extension", zExtension );
	UpdateAppList( psUser, false );
	AddHandlers( &cReply, psUser, pcType, pcType->m_zMimeType );
	cReply.AddInt32( "own_handler_count", pcType->m_cHandlers.size() );
	pcMessage->SendReply( &cReply );
}

/* Register a type */
void Registrar::RegisterType( Message* pcMessage )
{
	os::String zUser;
	os::String zMimeType;
	os::String zIdentifier;
	bool bOverwrite;
	if( pcMessage->FindString( "user", &zUser ) != 0 )
	{
		fprintf( stderr, "Registrar::RegisterType() called without user\n" );
		return;
	}
	
	if( pcMessage->FindString( "mimetype", &zMimeType ) != 0 ||
		pcMessage->FindString( "identifier", &zIdentifier ) != 0 ||
		pcMessage->FindBool( "overwrite", &bOverwrite ) != 0 )
	{
		fprintf( stderr, "Registrar::RegisterType() Parameters missing\n" );
	}
	
	//std::cout<<"Register "<<zMimeType.c_str()<<std::endl;
	
	
	/* Get type */
	FileType* pcType = GetType( zUser, zMimeType );
	if( pcType )
	{
		/* Update present type */
		if( bOverwrite )
		{
			TypeChanges( zUser, pcType );
			pcType->m_zIdentifier = zIdentifier;
			//std::cout<<"New identifier "<<zIdentifier.c_str()<<std::endl;
		}
		if( pcMessage->IsSourceWaiting() )
			pcMessage->SendReply( REGISTRAR_OK );
		return;
	}
	else
	{
		for( uint i = 0; i < m_cUsers.size(); i++ )
		{
			if( m_cUsers[i].m_zUser == zUser )
			{
				/* Create a new type */
				FileType cType;
				cType.m_zMimeType = zMimeType;
				cType.m_zIdentifier = zIdentifier;
				cType.m_zIcon = "";
				cType.m_cExtensions.clear();
				cType.m_cHandlers.clear();
				cType.m_zDefaultHandler = "";
				cType.m_bSystem = false;
			
				m_cUsers[i].m_cTypes.push_back( cType );
				m_cUsers[i].m_bChanged = true;
				//std::cout<<"Type registered"<<std::endl;
				if( pcMessage->IsSourceWaiting() )
					pcMessage->SendReply( REGISTRAR_OK );
				return;
			}
		}
	}
	
	/* Should never happen */
	
	if( pcMessage->IsSourceWaiting() )
		pcMessage->SendReply( REGISTRAR_ERROR );
}


/* Unregister a type */
void Registrar::UnregisterType( Message* pcMessage )
{
	os::String zUser;
	os::String zMimeType;
	if( pcMessage->FindString( "user", &zUser ) != 0 )
	{
		fprintf( stderr, "Registrar::UnregisterType() called without user\n" );
		return;
	}
	
	if( pcMessage->FindString( "mimetype", &zMimeType ) != 0 )
	{
		fprintf( stderr, "Registrar::UnregisterType() Parameters missing\n" );
	}
	
	//std::cout<<"Unregister "<<zMimeType.c_str()<<std::endl;
	
	/* Get type */
	for( uint i = 0; i < m_cUsers.size(); i++ )
	{
		if( m_cUsers[i].m_zUser == zUser )
		{	
			/* Search the mimetype */
			for( uint j = 0; j < m_cUsers[i].m_cTypes.size(); j++ )
			{
				if( m_cUsers[i].m_cTypes[j].m_zMimeType == zMimeType )
				{
					/* Delete it. One that the system has is as it has it again. */
					const FileType* pcSystem = FindType( m_cSystemTypes, zMimeType );
					if( pcSystem != NULL )
						m_cUsers[i].m_cTypes[j] = *pcSystem;
					else
						m_cUsers[i].m_cTypes.erase( m_cUsers[i].m_cTypes.begin() + j );
					m_cUsers[i].m_bChanged = true;
					if( pcMessage->IsSourceWaiting() )
						pcMessage->SendReply( REGISTRAR_OK );
					return;
				}
			}
			break;
		}
	}
	
	//std::cout<<"Could not find type"<<std::endl;
	if( pcMessage->IsSourceWaiting() )
		pcMessage->SendReply( REGISTRAR_ERROR );
}

/* Set the default handler for a type */
void Registrar::RegisterTypeIcon( Message* pcMessage )
{
	os::String zUser;
	os::String zMimeType;
	os::String zIcon;
	bool bOverwrite;
	if( pcMessage->FindString( "user", &zUser ) != 0 )
	{
		fprintf( stderr, "Registrar::RegisterTypeIcon() called without user\n" );
		return;
	}
	
	if( pcMessage->FindString( "mimetype", &zMimeType ) != 0 ||
		pcMessage->FindString( "icon", &zIcon ) != 0 ||
		pcMessage->FindBool( "overwrite", &bOverwrite ) != 0 )
	{
		fprintf( stderr, "Registrar::RegisterTypeIcon() Parameters missing\n" );
	}
	
	//std::cout<<"Set icon "<<zIcon.c_str()<<" for "<<zMimeType.c_str()<<std::endl;
	
	
	/* Get type */
	FileType* pcType = GetType( zUser, zMimeType );
	if( pcType )
	{
		if( ( pcType->m_zIcon == "" ) || bOverwrite )
		{
			TypeChanges( zUser, pcType );
			pcType->m_zIcon = zIcon;
			//std::cout<<"Icon registered"<<std::endl;
		}					
		if( pcMessage->IsSourceWaiting() )
			pcMessage->SendReply( REGISTRAR_OK );
		return;
	}
	else
	{
		//std::cout<<"Could not find type "<<std::endl;
		if( pcMessage->IsSourceWaiting() )
			pcMessage->SendReply( REGISTRAR_ERROR );
		return;
	}
	/* Should never happen */
	if( pcMessage->IsSourceWaiting() )
		pcMessage->SendReply( REGISTRAR_ERROR );
}

/* Register a handler for a type */
void Registrar::RegisterTypeHandler( Message* pcMessage )
{
	os::String zUser;
	os::String zMimeType;
	os::String zHandler;
	if( pcMessage->FindString( "user", &zUser ) != 0 )
	{
		fprintf( stderr, "Registrar::RegisterTypeHandler() called without user\n" );
		return;
	}
	
	if( pcMessage->FindString( "mimetype", &zMimeType ) != 0 ||
		pcMessage->FindString( "handler", &zHandler ) != 0 )
	{
		fprintf( stderr, "Registrar::RegisterTypeHandler() Parameters missing\n" );
	}
	
	//std::cout<<"Register "<<zHandler.c_str()<<" for "<<zMimeType.c_str()<<std::endl;
	
	
	/* Get type */
	FileType* pcType = GetType( zUser, zMimeType );
	if( pcType )
	{
		/* Go through the handler list */
		for( uint h = 0; h < pcType->m_cHandlers.size(); h++ )
		{
			if( pcType->m_cHandlers[h] == zHandler )
			{
				/* Already present */
				if( pcMessage->IsSourceWaiting() )
					pcMessage->SendReply( REGISTRAR_OK );
				return;
			}
		}
		/* Add the handler to the list */
		TypeChanges( zUser, pcType );
		pcType->m_cHandlers.push_back( zHandler );
		//std::cout<<"New handler registered"<<std::endl;
					
		/* Set it as the default one if no other one is registered */
		if( pcType->m_cHandlers.size() == 1 )
			pcType->m_zDefaultHandler = zHandler;
					
		if( pcMessage->IsSourceWaiting() )
			pcMessage->SendReply( REGISTRAR_OK );
		return;
	}
			
	//std::cout<<"Could not find type "<<std::endl;
	if( pcMessage->IsSourceWaiting() )
		pcMessage->SendReply( REGISTRAR_ERROR );
}


/* Clear the handler list for a type */
void Registrar::ClearTypeHandlers( Message* pcMessage )
{
	os::String zUser;
	os::String zMimeType;
	if( pcMessage->FindString( "user", &zUser ) != 0 )
	{
		fprintf( stderr, "Registrar::ClearTypeHandlers() called without user\n" );
		return;
	}
	
	if( pcMessage->FindString( "mimetype", &zMimeType ) != 0 )
	{
		fprintf( stderr, "Registrar::ClearTypeHandlers() Parameters missing\n" );
	}
	
	//std::cout<<"Clear handlers for "<<zMimeType.c_str()<<std::endl;
	
	
	/* Get type */
	FileType* pcType = GetType( zUser, zMimeType );
	if( pcType )
	{
		TypeChanges( zUser, pcType );
		pcType->m_cHandlers.clear();
		pcType->m_zDefaultHandler = "";
		//std::cout<<"Handlers cleared"<<std::endl;
		if( pcMessage->IsSourceWaiting() )
			pcMessage->SendReply( REGISTRAR_OK );
		return;
	}
			
	//std::cout<<"Could not find type "<<std::endl;
	if( pcMessage->IsSourceWaiting() )
		pcMessage->SendReply( REGISTRAR_ERROR );		
}

/* Register an extension for a type */
void Registrar::RegisterTypeExtension( Message* pcMessage )
{
	os::String zUser;
	os::String zMimeType;
	os::String zExtension;
	if( pcMessage->FindString( "user", &zUser ) != 0 )
	{
		fprintf( stderr, "Registrar::RegisterTypeExtension() called without user\n" );
		return;
	}
	
	if( pcMessage->FindString( "mimetype", &zMimeType ) != 0 ||
		pcMessage->FindString( "extension", &zExtension ) != 0 )
	{
		fprintf( stderr, "Registrar::RegisterTypeExtension() Parameters missing\n" );
	}
	
	//std::cout<<"Register extension "<<zExtension.c_str()<<" for "<<zMimeType.c_str()<<std::endl;
	
	
	/* Get type */
	FileType* pcType = GetType( zUser, zMimeType );
	if( pcType )
	{
		/* Go through the extension list */
		for( uint h = 0; h < pcType->m_cExtensions.size(); h++ )
		{
			if( pcType->m_cExtensions[h] == zExtension )
			{
				/* Already present */
				if( pcMessage->IsSourceWaiting() )
					pcMessage->SendReply( REGISTRAR_OK );
				return;
			}
		}
		/* Add the extension to the list */
		TypeChanges( zUser, pcType );
		pcType->m_cExtensions.push_back( zExtension );
		//std::cout<<"New extension registered"<<std::endl;
		if( pcMessage->IsSourceWaiting() )
			pcMessage->SendReply( REGISTRAR_OK );
		return;
	}
	//std::cout<<"Could not find type "<<std::endl;
	if( pcMessage->IsSourceWaiting() )
		pcMessage->SendReply( REGISTRAR_ERROR );
}

/* Clear the extension list for a type */
void Registrar::ClearTypeExtensions( Message* pcMessage )
{
	os::String zUser;
	os::String zMimeType;
	if( pcMessage->FindString( "user", &zUser ) != 0 )
	{
		fprintf( stderr, "Registrar::ClearTypeExtensions() called without user\n" );
		return;
	}
	
	if( pcMessage->FindString( "mimetype", &zMimeType ) != 0 )
	{
		fprintf( stderr, "Registrar: Parameters missing\n" );
	}
	
	//std::cout<<"Clear extensions for "<<zMimeType.c_str()<<std::endl;
	
	
	/* Get type */
	FileType* pcType = GetType( zUser, zMimeType );
	if( pcType )
	{
		TypeChanges( zUser, pcType );
		pcType->m_cExtensions.clear();
		//std::cout<<"Extensions cleared"<<std::endl;
		if( pcMessage->IsSourceWaiting() )
			pcMessage->SendReply( REGISTRAR_OK );
		return;
	}
			
	//std::cout<<"Could not find type "<<std::endl;
	if( pcMessage->IsSourceWaiting() )
		pcMessage->SendReply( REGISTRAR_ERROR );		
}


/* Set the default handler for a type */
void Registrar::SetDefaultHandler( Message* pcMessage )
{
	os::String zUser;
	os::String zMimeType;
	os::String zHandler;
	if( pcMessage->FindString( "user", &zUser ) != 0 )
	{
		fprintf( stderr, "Registrar::SetDefaultHandler() called without user\n" );
		return;
	}
	
	if( pcMessage->FindString( "mimetype", &zMimeType ) != 0 ||
		pcMessage->FindString( "handler", &zHandler ) != 0 )
	{
		fprintf( stderr, "Registrar::SetDefaultHandler() Parameters missing\n" );
	}
	
	//std::cout<<"Set default handler "<<zHandler.c_str()<<" for "<<zMimeType.c_str()<<std::endl;
	
	/* Get type */
	FileType* pcType = GetType( zUser, zMimeType );
	if( pcType )
	{
	
		RegistrarUser* psUser = GetUser( zUser );
		UpdateAppList( psUser, false );
		const std::vector<os::String> cHandlers = HandlersOf( psUser, pcType, zMimeType );
		if( std::find( cHandlers.begin(), cHandlers.end(), zHandler ) != cHandlers.end() )
		{
			/* Set it as the default one */
			TypeChanges( zUser, pcType );
			pcType->m_zDefaultHandler = zHandler;
			if( pcMessage->IsSourceWaiting() )
				pcMessage->SendReply( REGISTRAR_OK );
			return;
		}
		//std::cout<<"Invalid handler"<<std::endl;
		if( pcMessage->IsSourceWaiting() )
			pcMessage->SendReply( REGISTRAR_ERROR );
		return;
	}
			
	//std::cout<<"Could not find type "<<std::endl;
	if( pcMessage->IsSourceWaiting() )
		pcMessage->SendReply( REGISTRAR_ERROR );
	return;
}

/* Read an icon attribute */
os::String Registrar::GetAttribute( os::FSNode* pcNode, os::String zAttribute )
{
	pcNode->RewindAttrdir();
	os::String zAttrib;
	while( pcNode->GetNextAttrName( &zAttrib ) == 1 )
	{
		if( zAttrib == zAttribute )
		{
			char zBuffer[PATH_MAX];
			memset( zBuffer, 0, PATH_MAX );
			if( pcNode->ReadAttr( zAttribute, ATTR_TYPE_STRING, zBuffer, 0, PATH_MAX ) > 0 )
			{
				return( os::String( zBuffer ) );
			}
			break;
		}
	}
	return( "" );
}

/* The programs that open a type: those of the type, then the applications whose
   .desktop file names it */
std::vector<os::String> Registrar::HandlersOf( const RegistrarUser* psUser, const FileType* pcType, const os::String& zMimeType )
{
	std::vector<os::String> cHandlers;
	if( pcType != NULL )
		cHandlers = pcType->m_cHandlers;
	for( const RegistrarApp& cApp : psUser->m_cApps )
		if( std::find( cApp.cMimeTypes.begin(), cApp.cMimeTypes.end(), zMimeType ) != cApp.cMimeTypes.end() &&
			std::find( cHandlers.begin(), cHandlers.end(), cApp.zPath ) == cHandlers.end() )
			cHandlers.push_back( cApp.zPath );
	return( cHandlers );
}

/* Adds these programs to an answer. The user's choice is the default, or the
   first one if there is none or it is gone. */
void Registrar::AddHandlers( Message* pcReply, RegistrarUser* psUser, const FileType* pcType, const os::String& zMimeType )
{
	const std::vector<os::String> cHandlers = HandlersOf( psUser, pcType, zMimeType );
	os::String zDefault;
	if( pcType != NULL && std::find( cHandlers.begin(), cHandlers.end(), pcType->m_zDefaultHandler ) != cHandlers.end() )
		zDefault = pcType->m_zDefaultHandler;
	else if( !cHandlers.empty() )
		zDefault = cHandlers[0];

	pcReply->AddInt32( "handler_count", cHandlers.size() );
	for( const os::String& zHandler : cHandlers )
	{
		os::String zName = os::Path( zHandler ).GetLeaf();
		for( const RegistrarApp& cApp : psUser->m_cApps )
			if( cApp.zPath == zHandler )
				zName = cApp.zName;
		pcReply->AddString( "handler", zHandler );
		pcReply->AddString( "handler_name", zName );
	}
	pcReply->AddString( "default_handler", zDefault );
}

/* The icon in the resources of a program, "" if there is none */
static os::String ResourceIcon( const os::String& zPath, const os::Point& cIconSize )
{
	bool bSmall = cIconSize.x < 32 && cIconSize.y < 32;
	try
	{
		os::File cFile( zPath );
		os::Resources cResources( &cFile );
		for( const char* pzName : { bSmall ? "icon24x24.png" : "icon48x48.png", bSmall ? "icon48x48.png" : "icon24x24.png" } )
		{
			os::ResStream* pcStream = cResources.GetResourceStream( pzName );
			if( pcStream != NULL )
			{
				delete( pcStream );
				return( os::String( "resource://" ) + pzName );
			}
		}
	} catch( ... )
	{
	}
	return( "" );
}

/* Get type and icon for a type */
void Registrar::GetTypeAndIcon( Message* pcMessage )
{
	os::String zUser;
	os::String zPath;
	os::Point cIconSize;
	os::FSNode cNode;
	os::String zName;
	os::String zLinkName;
	os::String zMimeType;
	os::String zIcon;
	os::String zAttributeIcon;
	struct stat sStat;
	RegistrarUser* psUser;
	const FileType* pcType = NULL;
	os::Message cReply( REGISTRAR_OK );
	
	if( pcMessage->FindString( "user", &zUser ) != 0 || ( psUser = GetUser( zUser ) ) == NULL )
	{
		fprintf( stderr, "Registrar::GetTypeAndIcon() called without user\n" );
		pcMessage->SendReply( REGISTRAR_ERROR );
		return;
	}
	
	if( pcMessage->FindString( "path", &zPath ) != 0 ||
		pcMessage->FindPoint( "icon_size", &cIconSize ) != 0 )
	{
		fprintf( stderr, "Registrar: Parameters missing\n" );
		pcMessage->SendReply( REGISTRAR_ERROR );
		return;
	}
	
	if( lstat( zPath.c_str(), &sStat ) < 0 )
	{
		pcMessage->SendReply( REGISTRAR_ERROR );
		return;
	}
	
	if( S_ISLNK( sStat.st_mode ) )
	{
		/* The link has the type and the icon of what it leads to */
		char zTarget[PATH_MAX];
		ssize_t nLength = readlink( zPath.c_str(), zTarget, sizeof( zTarget ) - 1 );
		zTarget[nLength > 0 ? nLength : 0] = 0;
		if( stat( zPath.c_str(), &sStat ) < 0 )
		{
			cReply.AddString( "mimetype", "application/x-broken-link" );
			cReply.AddString( "identifier", os::String( "Broken link to " ) + zTarget );
			cReply.AddString( "icon", ICON( "file" ) );
			pcMessage->SendReply( &cReply );
			return;
		}
		zLinkName = os::String( "Link to " ) + zTarget;
	}
	
	/* What the user may not read has a type too, but no attributes. Opening a
	   device or a pipe could do something. */
	if( ( S_ISREG( sStat.st_mode ) || S_ISDIR( sStat.st_mode ) ) &&
		cNode.SetTo( zPath, O_RDONLY | O_NONBLOCK ) >= 0 )
	{
		if( !S_ISDIR( sStat.st_mode ) )
			zMimeType = GetAttribute( &cNode, "os::MimeType" );
		zAttributeIcon = GetAttribute( &cNode, "os::Icon" );
	}
	
	if( S_ISDIR( sStat.st_mode ) )
	{
		zName = "Directory";
		zMimeType = "inode/directory";
		zIcon = ICON( "folder" );
	}
	else if( zMimeType == "application/x-executable" ||
		( zMimeType == "" && S_ISREG( sStat.st_mode ) && ( sStat.st_mode & ( S_IXUSR|S_IXGRP|S_IXOTH ) ) ) )
	{
		zName = "Executable";
		zMimeType = "application/x-executable";
		zIcon = ICON( "executable" );
		if( zAttributeIcon == "" )
			zAttributeIcon = ResourceIcon( zPath, cIconSize );
	}
	else
	{
		zName = "Unknown file";
		zIcon = ICON( "file" );
		if( !( zMimeType == "" ) )
			pcType = GetType( zUser, zMimeType );
		else if( S_ISREG( sStat.st_mode ) )
		{
			const std::string zLeaf = os::Path( zPath ).GetLeaf().const_str();
			size_t nDot = zLeaf.rfind( '.' );
			if( nDot != std::string::npos && nDot + 1 < zLeaf.length() )
			{
				const char* pzExtension = zLeaf.c_str() + nDot + 1;
				/* A type of the user goes before one of the system */
				for( const FileType& cType : psUser->m_cTypes )
					for( const os::String& zExtension : cType.m_cExtensions )
						if( strcasecmp( zExtension.c_str(), pzExtension ) == 0 &&
							( pcType == NULL || ( pcType->m_bSystem && !cType.m_bSystem ) ) )
							pcType = &cType;
			}
		}
		if( pcType != NULL )
		{
			zName = pcType->m_zIdentifier;
			zMimeType = pcType->m_zMimeType;
			if( !( pcType->m_zIcon == "" ) && access( pcType->m_zIcon.c_str(), R_OK ) == 0 )
				zIcon = pcType->m_zIcon;
		}
		if( zMimeType == "" )
			zMimeType = "application/x-file";
	}
	if( zMimeType != "application/x-executable" )
	{
		UpdateAppList( psUser, false );
		AddHandlers( &cReply, psUser, pcType, zMimeType );
	}
	
	if( !( zAttributeIcon == "" ) )
	{
		/* The icon of a directory may be in it */
		if( S_ISDIR( sStat.st_mode ) && zAttributeIcon[0] != '/' )
			zAttributeIcon = zPath + "/" + zAttributeIcon;
		if( zAttributeIcon[0] != '/' || access( zAttributeIcon.c_str(), R_OK ) == 0 )
			zIcon = zAttributeIcon;
	}
	
	cReply.AddString( "mimetype", zMimeType );
	cReply.AddString( "identifier", zLinkName == "" ? zName : zLinkName );
	cReply.AddString( "icon", zIcon );
	pcMessage->SendReply( &cReply );
}

/* Returns the application list */
void Registrar::GetAppList( Message* pcMessage )
{
	os::String zUser;
	if( pcMessage->FindString( "user", &zUser ) != 0 )
	{
		fprintf( stderr, "Registrar::GetAppList() called without user\n" );
		pcMessage->SendReply( REGISTRAR_ERROR );		
		return;
	}
	

	RegistrarUser* psUser = GetUser( zUser );
	if( psUser == NULL )
	{
		pcMessage->SendReply( REGISTRAR_ERROR );
		return;
	}
	
	UpdateAppList( psUser, false );
	
	os::Message cReply( REGISTRAR_OK );
	cReply.AddInt32( "count", (int32_t)psUser->m_cApps.size() );
	for( uint i = 0; i < psUser->m_cApps.size(); i++ )
	{
		cReply.AddString( "name", psUser->m_cApps[i].zName );
		cReply.AddString( "path", psUser->m_cApps[i].zPath );
		cReply.AddString( "category", psUser->m_cApps[i].zCategory );
	}
	
	pcMessage->SendReply( &cReply );		
}


/* How well the language of a key, as in Name[pt_BR], fits the one of the user,
   which is written "pt-br": 2 if it is that one, 1 if it is the same language
   of no country, 0 if it is another one. */
static int LanguageFits( const std::string& zKey, const os::String& zUser )
{
	std::string zWanted = zUser.const_str();
	for( char& c : zWanted )
		if( c == '-' )
			c = '_';
	if( strcasecmp( zKey.c_str(), zWanted.c_str() ) == 0 )
		return( 2 );
	if( strcasecmp( zKey.c_str(), zWanted.substr( 0, zWanted.find( '_' ) ).c_str() ) == 0 )
		return( 1 );
	return( 0 );
}

/* The full path of the program in an Exec key, "" if there is none. What
   follows the program is left out. */
static std::string ProgramOf( const std::string& zExec )
{
	std::string zProgram;
	if( zExec[0] == '"' )
		zProgram = zExec.substr( 1, zExec.find( '"', 1 ) - 1 );
	else
		zProgram = zExec.substr( 0, zExec.find( ' ' ) );
	if( zProgram.empty() )
		return( "" );
	if( zProgram[0] == '/' )
		return( access( zProgram.c_str(), X_OK ) == 0 ? zProgram : "" );
	for( const char* pzDir : { "/usr/bin/", "/bin/" } )
		if( access( ( pzDir + zProgram ).c_str(), X_OK ) == 0 )
			return( pzDir + zProgram );
	return( "" );
}

/* Reads the .desktop file of an application. Returns false if it gives
   nothing for the menu: no application, one that does not want to be seen, or
   one whose program is not there. */
static bool ReadDesktopFile( const os::String& zPath, const std::vector<os::String>& cLanguages, RegistrarApp* psApp )
{
	std::ifstream cFile( zPath.c_str() );
	std::string zLine;
	std::string zProgram;
	bool bOurs = false;
	bool bApplication = false;
	int nNameFits = -1;

	psApp->zCategory = "Other";
	while( std::getline( cFile, zLine ) )
	{
		if( !zLine.empty() && zLine.back() == '\r' )
			zLine.pop_back();
		if( zLine[0] == '[' )
		{
			/* Other groups describe further actions */
			bOurs = zLine == "[Desktop Entry]";
			continue;
		}
		size_t nEqual = zLine.find( '=' );
		if( !bOurs || zLine[0] == '#' || nEqual == std::string::npos )
			continue;
		std::string zKey = zLine.substr( 0, zLine.find_last_not_of( " \t", nEqual - 1 ) + 1 );
		size_t nValue = zLine.find_first_not_of( " \t", nEqual + 1 );
		std::string zValue = nValue == std::string::npos ? "" : zLine.substr( nValue );

		if( zKey == "Type" )
			bApplication = zValue == "Application";
		else if( ( zKey == "NoDisplay" || zKey == "Hidden" ) && zValue == "true" )
			return( false );
		else if( zKey == "Exec" )
			zProgram = ProgramOf( zValue );
		else if( zKey == "MimeType" )
		{
			std::istringstream cList( zValue );
			std::string zMimeType;
			while( std::getline( cList, zMimeType, ';' ) )
				if( !zMimeType.empty() )
					psApp->cMimeTypes.push_back( zMimeType );
		}
		else if( zKey == "Categories" )
		{
			/* The first one that has a place in the menu */
			std::istringstream cList( zValue );
			std::string zCategory;
			bool bFound = false;
			while( !bFound && std::getline( cList, zCategory, ';' ) )
				for( const auto& sCategory : g_asCategories )
					if( zCategory == sCategory.pzFile )
					{
						psApp->zCategory = sCategory.pzMenu;
						bFound = true;
					}
		}
		else if( zKey.compare( 0, 4, "Name" ) == 0 && ( zKey.length() == 4 || zKey[4] == '[' ) )
		{
			/* One in the user's first language goes before one in the second */
			int nFits = 0;
			for( size_t i = 0; zKey.length() > 4 && nFits == 0 && i < cLanguages.size(); i++ )
			{
				nFits = LanguageFits( zKey.substr( 5, zKey.find( ']' ) - 5 ), cLanguages[i] );
				if( nFits > 0 )
					nFits += 2 * ( cLanguages.size() - i );
			}
			if( zKey.length() > 4 && nFits == 0 )
				continue;
			if( nFits > nNameFits )
			{
				psApp->zName = zValue;
				nNameFits = nFits;
			}
		}
	}
	psApp->zPath = zProgram;
	return( bApplication && nNameFits >= 0 && !zProgram.empty() );
}


/* Update the application list if necessary */
void Registrar::UpdateAppList( RegistrarUser* psUser, bool bForce )
{
	if( psUser->m_bAppListValid && !bForce )
		return;

	/* The names are in the languages of the user. Without any of them, or in
	   English, they have none. */
	std::vector<os::String> cLanguages;
	try {
		os::Settings* pcSettings = new os::Settings( new os::File( HomeOf( psUser->m_zUser ) + "/Settings/System/Locale" ) );
		pcSettings->Load();
		os::String zLanguage;
		for( int i = 0; pcSettings->FindString( "LANG", &zLanguage, i ) == 0 && zLanguage != "en"; i++ )
			cLanguages.push_back( zLanguage );
		delete( pcSettings );
	} catch(...) { }

	psUser->m_cApps.clear();
	psUser->m_bAppListValid = true;

	try
	{
		/* Watched first: what changes while it is read is seen */
		if( m_pcAppMonitor == NULL )
			m_pcAppMonitor = new os::NodeMonitor( APPLICATIONS, NWATCH_DIR, this );

		os::Directory cDir( APPLICATIONS );
		os::String zFile;
		while( cDir.GetNextEntry( &zFile ) == 1 )
		{
			const std::string& zName = zFile.const_str();
			RegistrarApp cApp;
			if( zName.length() > 8 && zName.compare( zName.length() - 8, 8, ".desktop" ) == 0
				&& ReadDesktopFile( os::String( APPLICATIONS ) + "/" + zFile, cLanguages, &cApp ) )
				psUser->m_cApps.push_back( cApp );
		}
	} catch( ... )
	{
		/* Without the directory there are no applications */
		fprintf( stderr, "Registrar: cannot read %s\n", APPLICATIONS );
		psUser->m_bAppListValid = false;
	}

	std::sort( psUser->m_cApps.begin(), psUser->m_cApps.end(), []( const RegistrarApp& a, const RegistrarApp& b ) {
		return( a.zCategory != b.zCategory ? a.zCategory < b.zCategory : a.zName < b.zName );
	} );
}

/* Called when a process is killed. Check the database users and calls */
void Registrar::ProcessKilled( Message* pcMessage )
{
	int64_t nProcess;
	
	
	if( pcMessage->FindInt64( "process", &nProcess ) != 0 ) {
		fprintf( stderr, "Registrar::ProcessKilled() called without process\n" );
		return;
	}
	
	/* Check if the process has used the database */
	std::vector<os::Message> cLogouts;
	for( const RegistrarUser& cUser : m_cUsers )
	{
		for( const RegistrarClient& sClient : cUser.m_cClients )
		{
			if( sClient.m_nProcess == nProcess )
			{
				fprintf( stderr, "Process %i forgot to close the database for user %s\n", (int)nProcess, cUser.m_zUser.c_str() );
				
				os::Message cKillMsg( REGISTRAR_LOGOUT );
				cKillMsg.AddInt64( "port", sClient.m_hPort );
				cKillMsg.AddInt64( "process", nProcess );
				cKillMsg.AddString( "user", cUser.m_zUser );
				cLogouts.push_back( cKillMsg );
			}
		}
	}
	/* These change the lists */
	for( os::Message& cLogout : cLogouts )
		Logout( &cLogout );
}

void Registrar::HandleMessage( Message* pcMessage )
{
	switch( pcMessage->GetCode() )
	{
		case REGISTRAR_LOGIN:
			if( pcMessage->IsSourceWaiting() )
				Login( pcMessage );
		break;
		case REGISTRAR_LOGOUT:
			Logout( pcMessage );
		break;
		case REGISTRAR_GET_TYPE_COUNT:
			if( pcMessage->IsSourceWaiting() )
				GetTypeCount( pcMessage );
		break;
		case REGISTRAR_GET_TYPE:
			if( pcMessage->IsSourceWaiting() )
				GetType( pcMessage );
		break;
		case REGISTRAR_REGISTER_TYPE:
			RegisterType( pcMessage );
		break;
		case REGISTRAR_UNREGISTER_TYPE:
			UnregisterType( pcMessage );
		break;
		case REGISTRAR_REGISTER_TYPE_ICON:
			RegisterTypeIcon( pcMessage );
		break;
		case REGISTRAR_REGISTER_TYPE_HANDLER:
			RegisterTypeHandler( pcMessage );
		break;
		case REGISTRAR_CLEAR_TYPE_HANDLERS:
			ClearTypeHandlers( pcMessage );
		break;
		case REGISTRAR_REGISTER_TYPE_EXTENSION:
			RegisterTypeExtension( pcMessage );
		break;
		case REGISTRAR_CLEAR_TYPE_EXTENSIONS:
			ClearTypeExtensions( pcMessage );
		break;
		case REGISTRAR_SET_DEFAULT_HANDLER:
			SetDefaultHandler( pcMessage );
		break;
		case REGISTRAR_GET_TYPE_AND_ICON:
			if( pcMessage->IsSourceWaiting() )
				GetTypeAndIcon( pcMessage );
		break;
		case REGISTRAR_GET_APP_LIST:
			if( pcMessage->IsSourceWaiting() )
				GetAppList( pcMessage );
		break;
		case REGISTRAR_UPDATE_APP_LIST:
		{
			bool bForce = false;
			os::String zUser;
			if( pcMessage->FindString( "user", &zUser ) != 0 )
			{
				fprintf( stderr, "Registrar::UpdateAppList() called without user\n" );
				if( pcMessage->IsSourceWaiting() )
					pcMessage->SendReply( REGISTRAR_ERROR );
				break;
			}
	
			RegistrarUser* psUser = GetUser( zUser );
			if( psUser == NULL ) {
				if( pcMessage->IsSourceWaiting() )
					pcMessage->SendReply( REGISTRAR_ERROR );
				break;
			}

			pcMessage->FindBool( "force", &bForce );
			UpdateAppList( psUser, bForce );
			if( pcMessage->IsSourceWaiting() )
				pcMessage->SendReply( REGISTRAR_OK );
		}
		break;
		case -1:
			ProcessKilled( pcMessage );
		break;
		case os::M_NODE_MONITOR:
			/* Starts the timer again if it runs */
			AddTimer( this, APPLICATIONS_TIMER, APPLICATIONS_QUIET, true );
		break;
		default:
			Looper::HandleMessage( pcMessage );
		break;
	}
}


/* The applications have changed: the list is read again when it is asked for. */
void Registrar::TimerTick( int nID )
{
	if( nID != APPLICATIONS_TIMER )
	{
		Application::TimerTick( nID );
		return;
	}
	for( uint i = 0; i < m_cUsers.size(); i++ )
		m_cUsers[i].m_bAppListValid = false;
	os::Message cDummy;
	m_pcAppListEvent->PostEvent( &cDummy );
}


bool Registrar::OkToQuit()
{
	return( false );
}

/* What SIGTERM, the end of the session, sends to the registrar. It is made
   beforehand: a signal handler may do no more than send it. */
static port_id g_hEndPort;
static uint8_t* g_pEndMessage;
static size_t g_nEndSize;

static void EndSession( int nSignal )
{
	send_msg( g_hEndPort, os::M_TERMINATE, g_pEndMessage, g_nEndSize );
}

int main()
{
	Registrar* pcServer = new Registrar();

	/* It comes after all that the programs of the session have sent */
	os::Message cEnd( os::M_TERMINATE );
	g_hEndPort = pcServer->GetMsgPort();
	g_nEndSize = cEnd.GetFlattenedSize();
	g_pEndMessage = new uint8_t[g_nEndSize];
	cEnd.Flatten( g_pEndMessage, g_nEndSize );
	signal( SIGTERM, EndSession );

	pcServer->Run();
	return( 0 );
}
