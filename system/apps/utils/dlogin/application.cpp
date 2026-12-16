/* The login: a window over the whole screen that asks who is there.
 *
 * init (system/sys/init/init.c) starts it, as the super user, when the
 * desktop starts and after each logout. It only finds out who the user is:
 * the name goes to init through the file SESSION_FILE, which init opened, and
 * this program ends. init starts the programs of the session as that user.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <gui/desktop.h>
#include <storage/path.h>

#include "application.h"
#include "mainwindow.h"

#define SESSION_FILE	3

App::App() : os::Application( "application/x-vnd.syllable-login_application" )
{
	SetCatalog( "dlogin.catalog" );

	os::String zPath;
	GetKeyboardConfig( &zPath, NULL, NULL );
	m_cSettings.EndSession( os::Path( zPath ).GetLeaf() );

	os::Desktop cDesktop;
	os::IPoint cSize = cDesktop.GetResolution();
	m_pcMainWindow = new MainWindow( os::Rect( 0, 0, cSize.x - 1, cSize.y - 1 ), this, &m_cSettings );
	m_pcMainWindow->Show();
	m_pcMainWindow->MakeFocus();
}

void App::Login( const os::String& zUser )
{
	if( dprintf( SESSION_FILE, "%s\n", zUser.c_str() ) < 0 )
		fprintf( stderr, "dlogin: nobody waits for the user's name: %s\n", strerror( errno ) );
	PostMessage( os::M_TERMINATE, this );
}
