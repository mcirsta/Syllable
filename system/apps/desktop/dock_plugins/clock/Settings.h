#ifndef _SETTINGS_H
#define _SETTINGS_H

#include <gui/window.h>
#include <gui/button.h>
#include <gui/checkbox.h>
#include <gui/colorrequester.h>
#include <gui/dropdownmenu.h>
#include <gui/stringview.h>
#include <util/message.h>
#include <util/messenger.h>
#include <util/settings.h>

#include "colorbutton.h"

using namespace os;

/* What can be set, in the file Clock beside the settings of the dock. What
   is not in the file has its default. The formats are those of strftime(). */
class ClockSettings : public Settings
{
public:
	ClockSettings();
	using Settings::operator=;

	String GetTimeFormat() const;
	String GetDateFormat() const;
	String GetFontFamily() const;
	float GetFontSize() const;
	Color32_s GetTextColor() const;
	bool GetFrame() const;
private:
	font_properties sDefaultFont;
};

/* The time now, written as zFormat says */
String FormatNow( const String& zFormat );

class DockClockSettings : public Window
{
public:
	DockClockSettings(const ClockSettings& cSettings,const Messenger& cPlugin);
	~DockClockSettings();
		
	void HandleMessage(Message*);
	bool OkToQuit();
	
private:
	void Layout();
	void SetFontTypes();
	void ShowSettings(const ClockSettings& cSettings);
	void SendSettings();

	Messenger cPlugin;
	Messenger cSelf;
	ColorRequester* pcColorRequester;

	DropdownMenu* pcFontTypeDrop;
	DropdownMenu* pcFontSizeDrop;
	ColorButton* pcFontColorButton;
	DropdownMenu* pcTimeDrop;
	DropdownMenu* pcDateDrop;
	CheckBox* pcFrameCheck;
};

#endif
