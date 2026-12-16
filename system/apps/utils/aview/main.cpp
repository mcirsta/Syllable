//  AView (C)opyright 2005 Kristian Van Der Vliet
//
// This is free software; you can redistribute it and/or modify it
// under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful, but
// WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
// See the GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program; if not, write to the Free Software
// Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.

#include <stdlib.h>
#include <gui/desktop.h>
#include <gui/rect.h>
#include <util/application.h>
#include <util/settings.h>

#include "appwindow.h"

using namespace os;

class AViewApplication : public Application
{
	public:
		AViewApplication( const std::vector<String> &cFiles );
};

AViewApplication::AViewApplication( const std::vector<String> &cFiles ) : Application( "application/x-VND.syllable-aview" )
{
	// Set locale catalog
	SetCatalog( "AView.catalog" );

	// Load application settings
	Settings cSettings;
	cSettings.Load();

	Rect cDefault( 80, 60, 719, 539 );
	Rect cBounds = cSettings.GetRect( "window_position", cDefault );
	Point cScreen( Desktop().GetResolution() );
	bool bFitToImage = cSettings.GetBool( "fit_to_image", false );
	bool bFitToWindow = cSettings.GetBool( "fit_to_window", true );

	// The settings may be from another screen
	if( cBounds.left < 0 || cBounds.top < 0 || cBounds.left > cScreen.x - 50 || cBounds.top > cScreen.y - 50 )
		cBounds = cDefault;

	// Create the application window, which shows the first file
	AViewWindow *pcWindow = new AViewWindow( cBounds, bFitToImage, bFitToWindow, cFiles );
	pcWindow->Show();
	pcWindow->MakeFocus();
}

int main( int argc, char **argv )
{
	AViewApplication *pcApplication = new AViewApplication( std::vector<String>( argv + 1, argv + argc ) );
	pcApplication->Run();

	return EXIT_SUCCESS;
}
