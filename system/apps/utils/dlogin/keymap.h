#ifndef KEYMAP_SELECTOR_H
#define KEYMAP_SELECTOR_H

#include <gui/dropdownmenu.h>
#include <gui/layoutview.h>
#include <util/messenger.h>

/* The list of the keymaps, with the one in use selected */
class KeymapSelector : public os::LayoutView
{
public:
	enum
	{
		M_SELECT = 1000000001
	};

	KeymapSelector( const os::Messenger& cTarget );

	os::Point GetPreferredSize( bool bLargest ) const;
	void AttachedToWindow();
	void SetTabOrder( int nOrder = os::NEXT_TAB_ORDER );
	/* Does nothing when there is no such keymap */
	void SelectKeymap( const os::String& zKeymap );

	os::String GetKeymap()
	{
		return( m_pcMenu->GetCurrentString() );
	}
private:
	os::DropdownMenu* m_pcMenu;
	os::Messenger m_cTarget;
};

#endif
