#ifndef LOGIN_VIEW_H
#define LOGIN_VIEW_H

#include <time.h>
#include <gui/button.h>
#include <gui/iconview.h>
#include <gui/layoutview.h>
#include <gui/stringview.h>
#include <gui/textview.h>
#include <gui/window.h>

#include "appsettings.h"
#include "keymap.h"

class LoginView : public os::View
{
public:
	LoginView( const os::Rect& cRect, os::Window* pcWindow, AppSettings* pcSettings );

	void SetTime( time_t nTime );
	/* The one who logged in last; else the first who is not the super user */
	void SelectFirstUser();
	/* Another user was selected: the keymap is the one that they had */
	void UserSelected();
	bool GetUserNameAndPass( os::String* pzName, os::String* pzPassword );
	void ClearPassword();
	void FocusPassword();

	os::String GetKeymap()
	{
		return( m_pcKeymapSelector->GetKeymap() );
	}
private:
	void AddUsers();
	int GetSelected();

	os::IconView* m_pcUsers;
	os::TextView* m_pcPassword;
	KeymapSelector* m_pcKeymapSelector;
	os::StringView* m_pcTime;
	AppSettings* m_pcSettings;
};

#endif
