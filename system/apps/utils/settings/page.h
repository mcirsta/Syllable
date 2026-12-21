#ifndef _PAGE_H_
#define _PAGE_H_

#include <gui/layoutview.h>
#include <util/event.h>
#include <util/message.h>

/* A page of the settings. It is made when its entry is first chosen, and then
   stays in the window, hidden while another one is shown. */
class Page : public os::LayoutView
{
public:
	Page( const os::String& zName ) : os::LayoutView( os::Rect(), zName, NULL, os::CF_FOLLOW_ALL ) {}

	/* Shows what is in force. The page is in the window. */
	virtual void Undo() = 0;
	/* Shows what a new system has */
	virtual void Default() = 0;
	/* Puts in force what is shown */
	virtual void Apply() = 0;
	/* The page is shown again, or hidden while another one is */
	virtual void Shown( bool bVisible ) {}
	/* Whether the buttons below the page are for it. They are not when each of
	   its changes is made at once. */
	virtual bool HasButtons() const { return( true ); }

protected:
	/* Asks the dock or the desktop, whose answer comes as a message with that
	   code, and tells them something */
	void Ask( const char* pzEvent, int nCode );
	void Tell( const char* pzEvent, os::Message* pcMessage );
};

Page* CreateAppearancePage();
Page* CreateDateTimePage();
Page* CreateDesktopPage();
Page* CreateDockPage();
Page* CreateFileTypesPage();
Page* CreateFontPage();
Page* CreateKeyboardPage();
Page* CreateLanguagePage();
Page* CreateMousePage();
Page* CreateNetworkPage();
Page* CreateScreenPage();
Page* CreateUsersPage();

#endif
