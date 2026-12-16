#include <stdio.h>
#include <storage/file.h>

#include "appsettings.h"

#define SETTINGS_FILE	"/var/lib/dlogin"

using namespace os;

AppSettings::AppSettings()
{
	File* pcFile = new File();

	m_pcSettings = NULL;
	if( pcFile->SetTo( SETTINGS_FILE, O_RDWR | O_CREAT ) < 0 )
	{
		fprintf( stderr, "dlogin: cannot write to " SETTINGS_FILE "\n" );
		delete( pcFile );
		return;
	}
	m_pcSettings = new Settings( pcFile );
	m_pcSettings->Load();
}

AppSettings::~AppSettings()
{
	delete( m_pcSettings );
}

void AppSettings::Save()
{
	if( m_pcSettings != NULL && m_pcSettings->Save() < 0 )
		fprintf( stderr, "dlogin: cannot write to " SETTINGS_FILE "\n" );
}

String AppSettings::GetActiveUser()
{
	return( m_pcSettings != NULL ? m_pcSettings->GetString( "active_user", "" ) : String( "" ) );
}

void AppSettings::SetActiveUser( const String& zUser )
{
	if( m_pcSettings == NULL )
		return;
	m_pcSettings->SetString( "active_user", zUser );
	m_pcSettings->SetBool( "session", true );
}

void AppSettings::EndSession( const String& zKeymap )
{
	if( m_pcSettings == NULL || !m_pcSettings->GetBool( "session", false ) )
		return;
	SetKeymapForUser( GetActiveUser(), zKeymap );
	m_pcSettings->SetBool( "session", false );
	Save();
}

/* The message "keymaps" in the file has a string for each user */
String AppSettings::FindKeymapForUser( const String& zUser )
{
	Message cKeymaps;
	String zKeymap;

	if( m_pcSettings != NULL && m_pcSettings->FindMessage( "keymaps", &cKeymaps ) == 0 )
		cKeymaps.FindString( zUser.c_str(), &zKeymap );
	return( zKeymap );
}

void AppSettings::SetKeymapForUser( const String& zUser, const String& zKeymap )
{
	Message cKeymaps;

	if( m_pcSettings == NULL )
		return;
	m_pcSettings->FindMessage( "keymaps", &cKeymaps );
	cKeymaps.RemoveName( zUser.c_str() );
	cKeymaps.AddString( zUser.c_str(), zKeymap );
	m_pcSettings->RemoveName( "keymaps" );
	m_pcSettings->AddMessage( "keymaps", &cKeymaps );
}
