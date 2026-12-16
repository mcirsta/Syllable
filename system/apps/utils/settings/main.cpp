/* The settings of the system in one window, an entry for each thing that was a
   program of its own in Syllable 0.6.7. "Settings keyboard" opens a page. */

#include <util/application.h>

#include "mainwindow.h"

int main( int argc, char* argv[] )
{
	os::Application* pcApp = new os::Application( "application/x-vnd.syllable-Settings" );

	pcApp->SetCatalog( "Settings.catalog" );
	MainWindow* pcWindow = new MainWindow( argc > 1 ? argv[1] : "" );
	pcWindow->Show();
	pcWindow->MakeFocus();
	pcApp->Run();
	return( 0 );
}
