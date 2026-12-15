#ifndef SHUTDOWN_H
#define SHUTDOWN_H

#include <gui/dropdownmenu.h>
#include <gui/window.h>
#include <util/message.h>

class ShutdownWindow : public os::Window
{
public:
	ShutdownWindow();

	void HandleMessage( os::Message* pcMessage );
private:
	os::DropdownMenu* m_pcAction;
};

#endif
