#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <gui/window.h>
#include <util/message.h>

#include "appsettings.h"

class App;
class LoginImageView;
class LoginView;

class MainWindow : public os::Window
{
public:
	MainWindow( const os::Rect& cRect, App* pcApp, AppSettings* pcSettings );

	void HandleMessage( os::Message* pcMessage );
	void TimerTick( int nID );
	void ScreenModeChanged( const os::IPoint& cRes, os::color_space eSpace );

	bool OkToQuit()
	{
		return( false );
	}
private:
	void Login();
	void ShowTime();
	os::Rect GetLoginFrame( const os::Point& cScreen );

	App* m_pcApp;
	AppSettings* m_pcSettings;
	LoginImageView* m_pcImageView;
	LoginView* m_pcLoginView;
};

#endif
