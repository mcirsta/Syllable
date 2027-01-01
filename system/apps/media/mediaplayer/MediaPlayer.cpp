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
#include "MediaPlayer.h"
#include "resources/mediaplayer.h"
#include <gui/desktop.h>
#include <gui/image.h>
#include <gui/requesters.h>
#include <util/application.h>
#include <util/resources.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>

using namespace os;

static std::string nameOf( const std::string &path )
{
	return path.substr( path.find_last_of( '/' )+1 );
}

static void emptyMenu( Menu *menu )
{
	while( menu->GetItemCount() )
		delete menu->RemoveItem( 0 );
}

static void indexed( Menu *menu, const std::string &label, int action, int index )
{
	auto message = new Message( action );
	message->AddInt32( "index", index );
	menu->AddItem( label, message );
}

static void alert( const String &title, const String &text )
{
	auto dialog = new Alert( title, text, Alert::ALERT_INFO, WND_NOT_RESIZABLE, MSG_INFOWND_OK.c_str(), nullptr );
	dialog->Go( new Invoker( nullptr ) );
}

MPWindow::MPWindow( Rect frame, Settings &settings, AudioOutput *output )
	: Window( frame, "mp_window", MSG_MAINWND_TITLE ), videoFrame( frame )
{
	options.output = output;
	pinned = settings.GetBool( "controls", false );
	bar = new Menu( GetBounds(), "main", ITEMS_IN_ROW );
	auto app = new Menu( Rect(), MSG_MAINWND_MENU_APPLICATION, ITEMS_IN_COLUMN );
	app->AddItem( MSG_MAINWND_MENU_APPLICATION_ABOUT, new Message( About ) );
	app->AddItem( MSG_MAINWND_MENU_APPLICATION_QUIT, new Message( M_QUIT ) );
	bar->AddItem( app );
	auto file = new Menu( Rect(), MSG_MAINWND_MENU_FILE, ITEMS_IN_COLUMN );
	file->AddItem( MSG_MAINWND_MENU_FILE_OPEN, new Message( OpenFiles ) );
	file->AddItem( MSG_MAINWND_MENU_FILE_INFO, new Message( Details ) );
	file->AddItem( MSG_MAINWND_MENU_FILE_FULLSCREEN, new Message( ToggleFull ) );
	bar->AddItem( file );
	transport = new Menu( Rect(), MSG_PLAYBACK, ITEMS_IN_COLUMN );
	transport->AddItem( MSG_TOGGLE, new Message( TogglePlay ) );
	transport->AddItem( MSG_STOP, new Message( StopPlay ) );
	transport->AddItem( MSG_RESTART, new Message( Replay ) );
	transport->AddItem( MSG_PREV, new Message( PreviousFile ) );
	transport->AddItem( MSG_NEXT, new Message( NextFile ) );
	transport->AddItem( MSG_MUTE, new Message( ToggleMute ) );
	transport->AddItem( pinned ? MSG_AUTO : MSG_KEEP, new Message( ToggleControls ) );
	bar->AddItem( transport );
	tracks = new Menu( Rect(), MSG_MAINWND_MENU_TRACKS, ITEMS_IN_COLUMN );
	queue = new Menu( Rect(), MSG_PLAYLIST, ITEMS_IN_COLUMN );
	bar->AddItem( tracks );
	bar->AddItem( queue );
	List();
	Tracks();
	bar->SetTargetForItems( this );
	auto area = GetBounds();
	float height = bar->GetPreferredSize( false ).y;
	bar->SetFrame( Rect( 0,0,area.right,height-1 ) );
	AddChild( bar );
	area.top = height;
	screen = new PlayerView( *this, area );
	AddChild( screen );
	screen->MakeFocus();
	screen->Volume( settings.GetInt32( "volume", 100 ), false );
	SetSizeLimits( Point( std::max( 439.f, bar->GetPreferredSize( false ).x ), 155 ), Point( 8191,8191 ) );
	Resources resources( this_image() );
	std::unique_ptr<ResStream> stream( resources.GetResourceStream( "icon48x48.png" ) );
	if( stream )
	{
		BitmapImage image( stream.get() );
		SetIcon( image.LockBitmap() );
	}
}

void MPWindow::List()
{
	emptyMenu( queue );
	queue->AddItem( MSG_ADD, new Message( AddFiles ) );
	queue->AddItem( MSG_CLEAR, new Message( ClearList ) );
	if( !files.empty() )
		queue->AddItem( new MenuSeparator );
	for( size_t i = 0; i < files.size(); ++i )
		indexed( queue, ( int( i ) == current ? "> " : "   " ) + std::to_string( i+1 ) + "  " + nameOf( files[i] ), PickFile, i );
	queue->SetTargetForItems( this );
}

void MPWindow::Tracks()
{
	emptyMenu( tracks );
	for( const auto &t : info.tracks )
	{
		bool selected = t.index == ( t.video ? info.video : info.audio );
		std::string name = selected ? "> " : "   ";
		name += ( t.video ? MSG_INFOWND_VIDEO : MSG_INFOWND_AUDIO ).c_str();
		name += "  " + std::to_string( t.index+1 ) + "   " + t.codec;
		if( !t.language.empty() && t.language != "und" )
			name += "   " + t.language;
		if( !t.title.empty() )
			name += "   " + t.title;
		indexed( tracks, name, PickTrack, t.index );
		tracks->GetItemAt( tracks->GetItemCount()-1 )->SetEnable( t.supported && !selected );
	}
	if( ( info.audio >= 0 || options.audioDevice >= 0 ) && !options.output )
	{
		auto menu = new Menu( Rect(), MSG_OUTPUT, ITEMS_IN_COLUMN );
		auto add = [&]( int id, const char *name ) {
			std::string label = options.audioDevice == id ? "> " : "   ";
			indexed( menu, label + name, PickDevice, id );
		};
		add( -1, MSG_DEFAULT.c_str() );
		AudioDevice local[4];
		AudioDevice *devices = local;
		int count = AudioOutput::Devices( local, 4 );
		std::vector<AudioDevice> extra;
		if( count > 4 )
		{
			extra.resize( count );
			devices = extra.data();
			count = std::min( count, AudioOutput::Devices( devices, count ) );
		}
		for( int i = 0; i < count; ++i )
		{
			auto &d = devices[i];
			add( d.id, ( std::string( d.name ) + " #" + std::to_string( d.id ) ).c_str() );
		}
		menu->SetTargetForItems( this );
		tracks->AddItem( menu );
	}
	if( !tracks->GetItemCount() )
	{
		tracks->AddItem( MSG_MAINWND_MENU_FILE_INFO, new Message( Details ) );
		tracks->GetItemAt( 0 )->SetEnable( false );
	}
	tracks->SetTargetForItems( this );
}

void MPWindow::Title()
{
	std::string title = MSG_MAINWND_TITLE.c_str();
	if( current >= 0 )
		title = nameOf( files[current] ) + "  -  " + title;
	if( status.Length() )
		title += std::string( "  -  " ) + status.c_str();
	SetTitle( title );
}

void MPWindow::Information()
{
	if( info.tracks.empty() )
		return;
	std::string text = info.container;
	if( info.durationUs > 0 )
	{
		char duration[48];
		snprintf( duration, sizeof duration, "   %.2f s", info.durationUs / 1e6 );
		text += duration;
	}
	if( !info.title.empty() ) text += "\n" + info.title;
	if( !info.artist.empty() ) text += "\n" + info.artist;
	for( auto &t : info.tracks )
	{
		char line[160];
		if( t.video )
			snprintf( line, sizeof line, "\n%s   %s   %d x %d   %.2f fps", MSG_INFOWND_VIDEO.c_str(), t.codec.c_str(), t.width,t.height,t.fps );
		else
			snprintf( line, sizeof line, "\n%s   %s   %d %s   %d Hz", MSG_INFOWND_AUDIO.c_str(), t.codec.c_str(), t.channels, MSG_INFOWND_CHANNELS.c_str(), t.rate );
		text += line;
	}
	auto s = screen->Stats();
	auto &a = s.audio;
	char line[384];
	if( a.rate )
	{
		snprintf( line, sizeof line, "\n%s #%d   S16 LE   2 ch   %d Hz\n%s %d   %s %.1f ms   %s %u   %s %u",
		          MSG_OUTPUT.c_str(), a.device, a.rate, MSG_PERIOD.c_str(), a.period, MSG_QUEUED.c_str(),
		          1000.0*a.queued/a.rate, MSG_UNDERRUNS.c_str(), a.underruns, MSG_RECONNECTS.c_str(), a.recoveries );
		text += line;
		auto &e = a.events;
		snprintf( line, sizeof line, "\n%s %u   %s %u   %s %u\n%s %u   %s %u",
		          MSG_OUTPUT_GAPS.c_str(), e.deviceUnderruns, MSG_STREAM_GAPS.c_str(), e.starvations,
		          MSG_EMPTY_STOPS.c_str(), e.emptyStops, MSG_PRIMES.c_str(), e.primes, MSG_DRAINS.c_str(), e.drains );
		text += line;
	}
	if( a.error )
		text += std::string( "\n" ) + MSG_DEVICE.c_str() + " (" + std::to_string( a.error ) + ")";
	if( !s.audioOnly )
	{
		text += std::string( "\n" ) + MSG_DROPPED.c_str() + " " + std::to_string( s.dropped );
		if( a.started && s.displayed && !a.finished )
		{
			snprintf( line, sizeof line, "   %s %+.1f ms", MSG_SYNC.c_str(), ( s.positionUs-a.timeUs ) / 1e3 );
			text += line;
		}
	}
	alert( MSG_INFOWND_TITLE, text );
}

void MPWindow::Files( std::vector<std::string> paths, bool add )
{
	if( paths.empty() )
		return;
	if( add && current >= 0 )
	{
		files.insert( files.end(), paths.begin(), paths.end() );
		List();
		return;
	}
	files = std::move( paths );
	Select( 0 );
}

void MPWindow::Select( int index )
{
	if( index < 0 || size_t( index ) >= files.size() )
		return;
	current = index;
	List();
	info = {};
	Tracks();
	options.videoIndex = options.audioIndex = -1;
	Start();
}

void MPWindow::Start( int64_t us, bool paused )
{
	if( current < 0 || quitting )
		return;
	stopped = false;
	opening = true;
	status = MSG_OPENING;
	Title();
	screen->SetControls( VideoControls::Hidden );
	options.startUs = us;
	options.startPaused = paused;
	screen->Load( files[current].c_str(), options );
	screen->Invalidate();
	screen->MakeFocus();
}

void MPWindow::Compact( bool audio )
{
	if( compact == audio )
		return;
	if( full )
		Command( ToggleFull );
	compact = audio;
	if( audio )
	{
		videoFrame = GetFrame();
		Rect r = videoFrame;
		r.right = r.left + std::max( 499.f, bar->GetPreferredSize( false ).x );
		r.bottom = r.top + 179;
		SetFrame( r );
	}
	else
		SetFrame( videoFrame );
}

void MPWindow::Controls()
{
	screen->SetControls( pinned || compact ? VideoControls::Visible : VideoControls::Automatic );
}

void MPWindow::Command( int code, int index )
{
	auto stats = screen->Stats();
	switch( code )
	{
		case About: alert( MSG_ABOUTWND_TITLE, MSG_ABOUTWND_TEXT ); break;
		case Details: Information(); break;
		case OpenFiles:
		case AddFiles:
			append = code == AddFiles;
			if( !requester )
				requester = new FileRequester( FileRequester::LOAD_REQ, new Messenger( this ) );
			if( !requester->IsVisible() )
				requester->Show();
			requester->MakeFocus();
			break;
		case TogglePlay:
			if( current < 0 ) Command( OpenFiles );
			else if( stopped || stats.finished ) Start();
			else if( !opening ) screen->Pause( !stats.paused );
			break;
		case StopPlay:
			stopped = true;
			opening = false;
			status = MSG_STOPPED;
			screen->Stop();
			screen->RestoreCursor();
			Title();
			break;
		case Replay: Start(); break;
		case PreviousFile: Select( current-1 ); break;
		case NextFile: Select( current+1 ); break;
		case PickFile: Select( index ); break;
		case PickDevice:
			if( !options.output && !opening && index >= -1 )
			{
				options.audioDevice = index;
				if( !stopped && !stats.finished )
					Start( stats.positionUs, stats.paused );
				else
					Tracks();
			}
			break;
		case PickTrack:
			for( auto &t : info.tracks )
				if( t.index == index && t.supported )
				{
					( t.video ? options.videoIndex : options.audioIndex ) = index;
					Start( stats.finished || stopped ? 0 : stats.positionUs, stats.paused && !stopped );
					break;
				}
			break;
		case ClearList:
			files.clear();
			current = -1;
			info = {};
			List();
			Tracks();
			Command( StopPlay );
			break;
		case ToggleControls:
			pinned = !pinned;
			transport->GetItemAt( 6 )->SetLabel( pinned ? MSG_AUTO : MSG_KEEP );
			Controls();
			break;
		case ToggleMute:
			screen->Volume( stats.volume, !stats.muted );
			break;
		case ToggleFull:
		{
			if( !full && ( compact || current < 0 ) )
				break;
			screen->RestoreCursor();
			if( !full )
				saved = GetFrame();
			full = !full;
			bar->Show( !full );
			SetFlags( full ? WND_NO_BORDER : 0 );
			auto size = Desktop().GetResolution();
			SetFrame( full ? Rect( 0,0,size.x-1,size.y-1 ) : saved );
			Rect area = GetBounds();
			area.top = full ? 0 : bar->GetFrame().bottom+1;
			screen->SetFrame( area );
			screen->MakeFocus();
			Controls();
			screen->RevealControls();
			screen->ScheduleHide();
			break;
		}
	}
}

void MPWindow::HandleMessage( Message *msg )
{
	int code = msg->GetCode();
	if( code == M_LOAD_REQUESTED )
	{
		std::vector<std::string> paths;
		std::string path;
		for( int i = 0; !msg->FindString( "file/path", &path, i ); ++i )
			paths.push_back( path );
		Files( std::move( paths ), append );
		append = false;
	}
	else if( code == M_FILE_REQUESTER_CANCELED )
		append = false;
	else if( code >= OpenFiles && code <= ToggleMute )
	{
		int32_t index = -1;
		msg->FindInt32( "index", &index );
		Command( code, index );
	}
	else
		Window::HandleMessage( msg );
}

void MPWindow::DesktopActivated( int, bool active )
{
	if( !active )
		screen->RestoreCursor();
	screen->SetActive( active );
}

bool MPWindow::OkToQuit()
{
	// Keep the window dispatching messages while both readers retire.
	if( !quitting )
	{
		quitting = true;
		screen->Stop();
		return false;
	}
	if( !retired )
		return false;
	Settings settings;
	settings.AddRect( "frame", full ? saved : compact ? videoFrame : GetFrame() );
	settings.AddInt32( "volume", screen->Stats().volume );
	settings.AddBool( "controls", pinned );
	settings.Save();
	screen->RestoreCursor();
	screen->Close();
	Application::GetInstance()->PostMessage( M_QUIT );
	return true;
}

PlayerView::PlayerView( MPWindow &window, const Rect &frame )
	: VideoControls( frame ), owner( window )
{
}

void PlayerView::PlaybackChanged( Change change )
{
	if( change == Stopped && owner.quitting )
	{
		owner.retired = true;
		owner.PostMessage( M_QUIT );
		return;
	}
	if( change == Ready )
	{
		owner.opening = false;
		owner.info = Info();
		owner.Compact( Stats().audioOnly );
		owner.Tracks();
		owner.status = Stats().audio.error ? MSG_SILENT : String();
		owner.Title();
		owner.Controls();
	}
	if( change == Playing )
		ScheduleHide();
	if( change == Paused || change == Stopped )
		RestoreCursor();
	Invalidate();
	Flush();
}

void PlayerView::PlaybackEnded( int error )
{
	RestoreCursor();
	owner.opening = false;
	if( !error && owner.current+1 < int( owner.files.size() ) )
	{
		owner.Command( NextFile );
		return;
	}
	if( error )
	{
		owner.stopped = true;
		if( Stats().audio.error )
		{
			owner.info = Info();
			owner.Tracks();
		}
		owner.status = error == -ENOENT || error == -EACCES ? MSG_MISSING :
		               Stats().audio.error || error == -ENODEV || error == -EBUSY || error == -EPIPE ? MSG_DEVICE : MSG_FORMAT;
	}
	else
	{
		owner.status = MSG_ENDED;
		RevealControls();
	}
	owner.Title();
	Invalidate();
	Flush();
}

void PlayerView::Label( const String &text, float y, bool bright )
{
	auto width = GetBounds().Width();
	String line( text.c_str(), GetStringLength( text, width - 32 ) );
	SetDrawingMode( DM_OVER );
	SetFgColor( bright ? Color32_s( 230,240,250 ) : Color32_s( 146,175,190 ) );
	DrawString( Point( (width-GetStringWidth( line ))/2, y ), line );
	SetDrawingMode( DM_COPY );
	SetFgColor( 0,0,0 );
}

void PlayerView::Paint( const Rect &rect )
{
	if( !owner.stopped && !owner.opening )
	{
		VideoControls::Paint( rect );
		return;
	}
	SetFgColor( 18,27,36 );
	FillRect( GetBounds() );
	SetFgColor( 0,0,0 );
	float y = GetBounds().Height()/2;
	Label( owner.current < 0 ? MSG_MAINWND_TITLE : String( nameOf( owner.files[owner.current] ) ), y-8, true );
	Label( owner.current < 0 ? MSG_EMPTY : owner.status, y+16, false );
}

void PlayerView::PaintOverlay( const VideoOverlayFrame &frame )
{
	if( owner.compact )
	{
		auto &info = owner.info;
		Label( info.title.empty() ? nameOf( owner.files[owner.current] ) : info.title, 28, true );
		if( !info.artist.empty() )
			Label( info.artist, 48, false );
	}
	VideoControls::PaintOverlay( frame );
}

void PlayerView::ControlInvoked( Action action, int64_t us )
{
	if( action == Fullscreen )
		owner.Command( ToggleFull );
	else if( action == StopAudio )
		owner.Command( StopPlay );
	else if( action == PlayPause )
		owner.Command( TogglePlay );
	else if( !owner.opening && ( owner.stopped || Stats().finished || !Seek( us ) ) )
		owner.Start( us );
}

void PlayerView::KeyDown( const char *key, const char *raw, uint32_t qualifiers )
{
	auto stats = Stats();
	switch( *key )
	{
		case ' ': owner.Command( TogglePlay ); break;
		case 's': owner.Command( StopPlay ); break;
		case 'r': owner.Command( Replay ); break;
		case 'o': owner.Command( OpenFiles ); break;
		case 'i': owner.Command( Details ); break;
		case 'f': owner.Command( ToggleFull ); break;
		case 'n': owner.Command( NextFile ); break;
		case 'p': owner.Command( PreviousFile ); break;
		case 'm': owner.Command( ToggleMute ); break;
		case '+': case '=': Volume( stats.volume+5, false ); break;
		case '-': Volume( stats.volume-5, false ); break;
		case VK_LEFT_ARROW: case VK_RIGHT_ARROW:
			if( owner.info.durationUs > 0 )
				ControlInvoked( SeekTo, std::clamp<int64_t>( stats.positionUs + ( *key == VK_LEFT_ARROW ? -5000000 : 5000000 ),
					0, std::max<int64_t>( 0, owner.info.durationUs - 50000 ) ) );
			break;
		case 27: if( owner.full ) owner.Command( ToggleFull ); break;
		case 'q': owner.PostMessage( M_QUIT ); return;
		default: VideoControls::KeyDown( key, raw, qualifiers ); return;
	}
	RevealControls();
}

void PlayerView::MouseDown( const Point &pos, uint32_t buttons )
{
	MakeFocus();
	if( buttons == 1 && ( ControlsReveal() == 0 || pos.y < GetBounds().bottom-74 ) )
	{
		using namespace std::chrono;
		auto now = duration_cast<milliseconds>( steady_clock::now().time_since_epoch() ).count();
		if( click && now-click < 400 && std::abs( pos.x-point.x ) < 5 && std::abs( pos.y-point.y ) < 5 )
		{
			click = 0;
			owner.Command( owner.current < 0 ? OpenFiles : ToggleFull );
			return;
		}
		click = now;
		point = pos;
	}
	VideoControls::MouseDown( pos, buttons );
}

void PlayerView::MouseUp( const Point &pos, uint32_t buttons, Message *data )
{
	if( data )
	{
		std::string path;
		std::vector<std::string> paths;
		for( int i = 0; !data->FindString( "file/path", &path, i ); ++i )
			paths.push_back( path );
		if( !paths.empty() )
		{
			owner.Files( std::move( paths ) );
			return;
		}
	}
	VideoControls::MouseUp( pos, buttons, data );
}

static constexpr int cursorTimer = 0x4d500001;
void PlayerView::Cursor( bool hide )
{
	if( hide == hidden )
		return;
	hidden = hide;
	static uint8_t blank[16*16]{};
	if( hide )
		Application::GetInstance()->PushCursor( MPTR_MONO, blank, 16, 16 );
	else
		Application::GetInstance()->PopCursor();
}

void PlayerView::RestoreCursor()
{
	if( GetWindow() )
		GetWindow()->RemoveTimer( this, cursorTimer );
	Cursor( false );
}

void PlayerView::ScheduleHide()
{
	if( owner.full )
		owner.AddTimer( this, cursorTimer, 2700000 );
}

void PlayerView::WindowActivated( bool active )
{
	if( !active )
		RestoreCursor();
	VideoControls::WindowActivated( active );
}

void PlayerView::MouseMove( const Point &pos, int code, uint32_t buttons, Message *data )
{
	RestoreCursor();
	if( owner.full && !buttons && ( code == MOUSE_INSIDE || code == MOUSE_ENTERED ) )
		owner.AddTimer( this, cursorTimer, 2700000 );
	VideoControls::MouseMove( pos, code, buttons, data );
}

void PlayerView::TimerTick( int id )
{
	if( id != cursorTimer )
		return VideoControls::TimerTick( id );
	auto stats = Stats();
	Cursor( owner.full && owner.IsActive() && !stats.paused && !stats.finished && !owner.stopped );
}
