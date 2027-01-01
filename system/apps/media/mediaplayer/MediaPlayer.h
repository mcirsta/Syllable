/*  Syllable Media Player
 *  Copyright (C) 2003 Arno Klenke
 *
 *  This library is free software; you can redistribute it and/or
 *  modify it under the terms of version 2 of the GNU Library
 *  General Public License as published by the Free Software
 *  Foundation.
 *
 *  This library is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *  Library General Public License for more details.
 *
 *  You should have received a copy of the GNU Library General Public
 *  License along with this library; if not, write to the Free
 *  Software Foundation, Inc., 59 Temple Place - Suite 330, Boston,
 *  MA 02111-1307, USA
 */
#pragma once
#include <gui/window.h>
#include <gui/menu.h>
#include <gui/filerequester.h>
#include <media/videocontrols.h>
#include <util/settings.h>
#include <vector>

enum Command
{
	OpenFiles = 100, AddFiles, About, Details, TogglePlay, StopPlay, Replay,
	NextFile, PreviousFile, PickFile, PickTrack, PickDevice, ClearList, ToggleFull,
	ToggleControls, ToggleMute
};

class MPWindow;
class PlayerView : public os::VideoControls
{
	MPWindow &owner;
	int64_t click = 0;
	os::Point point;
	bool hidden = false;
	void Cursor( bool hide );
	void Label( const os::String &text, float y, bool bright );
public:
	PlayerView( MPWindow &window, const os::Rect &frame );
	void PlaybackChanged( Change change ) override;
	void PlaybackEnded( int error ) override;
	void ControlInvoked( Action action, int64_t us ) override;
	void Paint( const os::Rect &rect ) override;
	void PaintOverlay( const os::VideoOverlayFrame &frame ) override;
	void KeyDown( const char *key, const char *raw, uint32_t qualifiers ) override;
	void MouseDown( const os::Point &pos, uint32_t buttons ) override;
	void MouseUp( const os::Point &pos, uint32_t buttons, os::Message *data ) override;
	void MouseMove( const os::Point &pos, int code, uint32_t buttons, os::Message *data ) override;
	void TimerTick( int id ) override;
	void WindowActivated( bool active ) override;
	void RestoreCursor();
	void ScheduleHide();
};

class MPWindow : public os::Window
{
	friend class PlayerView;
	os::Menu *bar, *tracks, *queue, *transport;
	os::FileRequester *requester = nullptr;
	os::Rect saved, videoFrame;
	bool pinned = false, full = false, compact = false, append = false;
	bool stopped = true, opening = false, quitting = false, retired = false;
	int current = -1;
	std::vector<std::string> files;
	os::MediaInfo info;
	os::VideoOptions options;
	os::String status;
	void List();
	void Tracks();
	void Title();
	void Select( int index );
	void Start( int64_t us = 0, bool paused = false );
	void Compact( bool audio );
	void Controls();
	void Information();
public:
	PlayerView *screen;
	MPWindow( os::Rect frame, os::Settings &settings, os::AudioOutput *output = nullptr );
	void Files( std::vector<std::string> paths, bool add = false );
	void Command( int code, int index = -1 );
	void HandleMessage( os::Message *message ) override;
	void DesktopActivated( int desktop, bool active ) override;
	bool OkToQuit() override;
};
