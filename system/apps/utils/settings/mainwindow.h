#ifndef _MAINWINDOW_H_
#define _MAINWINDOW_H_

#include <vector>
#include <gui/button.h>
#include <gui/iconview.h>
#include <gui/window.h>

#include "page.h"

/* The entries on the left, the page of the chosen one on the right */
class MainWindow : public os::Window
{
public:
	/* zPage is the name of the first page, or "" */
	MainWindow( const os::String& zPage );

	void HandleMessage( os::Message* pcMessage );
	bool OkToQuit();

private:
	enum { M_ENTRY, M_APPLY, M_UNDO, M_DEFAULT };

	void ShowPage( int nPage );

	os::IconView* m_pcEntries;
	os::View* m_pcPlace;
	os::Button* m_pcApply;
	os::Button* m_pcUndo;
	os::Button* m_pcDefault;
	std::vector<Page*> m_apcPages;	/* NULL: not made yet */
	int m_nPage;
};

#endif
