/* Night Courier, a native Syllable graphics demo. */
#include "courier.h"
#include <gui/image.h>
#include <util/image.h>
#include <util/resources.h>

int main()
{
	using namespace os;
	Application *app = new Application( "application/x-vnd.syllable-courier" );
	auto window = new courier::Cockpit( new courier::Demo );
	{
		Resources resources( this_image() );
		ResStream *stream = resources.GetResourceStream( "icon48x48.png" );
		BitmapImage icon( stream );
		delete stream;
		window->SetIcon( icon.LockBitmap() );
	}
	window->Show();
	window->MakeFocus( true );
	app->Run();
	return 0;
}
