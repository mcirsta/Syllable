#ifndef APPLICATION_H
#define APPLICATION_H

#include <util/application.h>
#include <util/string.h>

#include "appsettings.h"

class MainWindow;

class App : public os::Application
{
public:
	App();

	/* The user whose password was right: their session starts. */
	void Login( const os::String& zUser );

	bool OkToQuit()
	{
		return( false );
	}
private:
	AppSettings m_cSettings;
	MainWindow* m_pcMainWindow;
};

#endif
