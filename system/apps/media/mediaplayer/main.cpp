/*  Syllable Media Player
 *  Copyright (C) 2003 Arno Klenke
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
#include "MediaPlayer.h"
#include <gui/desktop.h>
#include <util/application.h>

using namespace os;

int main( int argc, char **argv )
{
	auto app = new Application( "application/x-vnd.syllable-MediaPlayer" );
	app->SetCatalog( "mediaplayer.catalog" );
	Settings settings;
	settings.Load();
	auto size = Desktop().GetResolution();
	Rect home( 64,60,703,441 );
	Rect r = settings.GetRect( "frame", home );
	if( !( r.left >= 0 && r.top >= 0 && r.right < size.x && r.bottom < size.y && r.Width() >= 439 && r.Height() >= 155 ) )
		r = home;
	auto window = new MPWindow( r, settings );
	// The constructor holds the window lock until Show starts the looper.
	// Do not contend with it while we still hold the application lock.
	if( argc > 1 )
		window->Files( std::vector<std::string>( argv+1, argv+argc ) );
	window->Show();
	window->MakeFocus();
	app->Run();
	return 0;
}
