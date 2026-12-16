/* The settings of a new system: what the application server has without a
   settings file, and what the settings program goes back to. */

#ifndef __F_APPSERVER_DEFAULTS_H__
#define __F_APPSERVER_DEFAULTS_H__

#include <gui/font.h>

namespace os
{

static const char* const DEFAULT_KEYMAP = "American";
static const int DEFAULT_KEY_DELAY = 300;			/* in milliseconds */
static const int DEFAULT_KEY_REPEAT = 30;
static const float DEFAULT_MOUSE_SPEED = 1.5f;
static const float DEFAULT_MOUSE_ACCELERATION = 0.0f;
static const int DEFAULT_DOUBLE_CLICK = 500000;		/* in microseconds */

static const struct
{
	const char* pzName;
	const char* pzFamily;
	const char* pzStyle;
	uint32_t nFlags;
	float vSize;
} DEFAULT_FONTS[] = {
	{ DEFAULT_FONT_REGULAR, "Nimbus Sans L", "Regular", FPF_SYSTEM | FPF_SMOOTHED, 8.0f },
	{ DEFAULT_FONT_BOLD, "Nimbus Sans L", "Bold", FPF_SYSTEM | FPF_SMOOTHED, 8.0f },
	{ DEFAULT_FONT_FIXED, "Bitstream Vera Sans Mono", "Roman", FPF_SYSTEM | FPF_MONOSPACED | FPF_SMOOTHED, 8.5f },
	{ DEFAULT_FONT_WINDOW, "Nimbus Sans L", "Regular", FPF_SYSTEM | FPF_SMOOTHED, 8.0f },
	{ DEFAULT_FONT_TOOL_WINDOW, "Nimbus Sans L", "Regular", FPF_SYSTEM | FPF_SMOOTHED, 7.0f },
};

/* For a table of Color32_s, in the order of default_color_t */
#define DEFAULT_COLORS \
	0xffaaaaaa,		/* COL_NORMAL */ \
	0xffffffff,		/* COL_SHINE */ \
	0xff000000,		/* COL_SHADOW */ \
	0xff6688bb,		/* COL_SEL_WND_BORDER */ \
	0xff787878,		/* COL_NORMAL_WND_BORDER */ \
	0xff000000,		/* COL_MENU_TEXT */ \
	0xff000000,		/* COL_SEL_MENU_TEXT */ \
	0xffcccccc,		/* COL_MENU_BACKGROUND */ \
	0xff6688bb,		/* COL_SEL_MENU_BACKGROUND */ \
	0xff787878,		/* COL_SCROLLBAR_BG */ \
	0xffaaaaaa,		/* COL_SCROLLBAR_KNOB */ \
	0xff787878,		/* COL_LISTVIEW_TAB */ \
	0xffffffff,		/* COL_LISTVIEW_TAB_TEXT */ \
	0xff000000,		/* COL_ICON_TEXT */ \
	0xffbac7e3,		/* COL_ICON_SELECTED */ \
	0xffffffff,		/* COL_ICON_BG */ \
	0xff00cc00		/* COL_FOCUS */

}

#endif
