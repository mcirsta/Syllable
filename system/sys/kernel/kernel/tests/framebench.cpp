/* Night Courier. An interactive demo and an opt-in frame timing client. */
#include <algorithm>
#include <cmath>
#include <cpuid.h>
#include <memory>
#include <cstdio>
#include <cstring>
#include <time.h>
#include <unistd.h>
#include <gui/bitmap.h>
#include <gui/desktop.h>
#include <gui/view.h>
#include <gui/window.h>
#include <util/application.h>
#include <syllable/sysinfo.h>

using namespace os;

static bigtime_t now()
{
	timespec t;
	clock_gettime( CLOCK_MONOTONIC, &t );
	return t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}

static void check( bool ok, const char *why )
{
	if( !ok )
	{
		printf( "frame error %s\n", why );
		_exit( 1 );
	}
}

constexpr int width = 640, height = 360;
static const Rect home( 48, 64, 48 + width - 1, 64 + height - 1 );

static uint32_t mix( uint32_t a, uint32_t b, int n, int scale )
{
	uint32_t color = 0xff000000;
	for( int s = 0; s <= 16; s += 8 )
		color |= ( ( ( a >> s & 255 ) * ( scale - n ) + ( b >> s & 255 ) * n ) / scale ) << s;
	return color;
}

/* The skyline wraps horizontally. Generate the shared artwork once. */
static void skyline( Bitmap &image )
{
	uint8_t *pixels = image.LockRaster();
	unsigned seed = 391;
	auto random = [&]( int n ) { seed = seed * 1664525 + 1013904223; return int( ( seed >> 8 ) % n ); };
	auto box = [&]( int x, int y, int w, int h, uint32_t color ) {
		for( int j = y; j < y + h; ++j )
		{
			auto row = (uint32_t *)( pixels + j * image.GetBytesPerRow() );
			for( int i = x; i < x + w; ++i )
				row[( i + width ) % width] = 0xff000000 | color;
		}
	};
	for( int y = 0; y < 264; ++y )
		box( 0, y, width, 1, y < 144 ? mix( 0x10143c, 0x854181, y, 144 ) : mix( 0x854181, 0xff9267, y - 144, 120 ) );
	for( int i = 0; i < 165; ++i )
	{
		int x = random( width ), y = random( 142 );
		box( x, y, 1, 1, 0xffdfbf );
		if( i % 12 == 0 )
		{
			box( x - 2, y + 2, 5, 1, 0xe7d8fc );
			box( x, y, 1, 5, 0xe7d8fc );
		}
	}
	for( int y = -72; y <= 72; ++y )
	{
		int r = int( sqrt( 72 * 72 - y * y ) );
		if( y < 0 || y % 9 > y / 16 )
			box( 457 - r, 143 + y, 2 * r + 1, 1, mix( 0xffef99, 0xff5066, y + 72, 144 ) );
	}
	for( int layer = 0; layer < 3; ++layer )
	{
		const uint32_t wall[] = { 0x85416f, 0x42295c, 0x171938 };
		for( int x = 0; x < width; )
		{
			int w = 12 + random( 27 ), y = 205 + layer * 12 - random( 70 );
			box( x, y, w, 264 - y, wall[layer] );
			box( x + 3, y - 6, w / 2, 6, wall[layer] );
			if( random( 4 ) == 0 )
			{
				box( x + 6, y - 27, 1, 21, wall[layer] );
				box( x + 5, y - 28, 3, 2, 0xff7377 );
			}
			if( layer )
				for( int j = y + 4; j < 260; j += 6 )
					for( int k = 3; k < w - 3; k += 5 )
						if( random( 3 ) == 0 )
							box( x + k, j, 3, 2, random( 4 ) ? 0x9168ab : 0xffac78 );
			if( layer == 2 && w > 26 )
				box( x, y + 6, 2, 32, random( 2 ) ? 0x45dcd4 : 0xff5986 );
			x += w + random( 6 );
		}
	}
	for( int y = 264; y < height; ++y )
	{
		box( 0, y, width, 1, mix( 0x593774, 0x0b1634, y - 264, 96 ) );
		int r = random( 60 ) + 8;
		box( 457 - r + random( 30 ), y, r * 2, 1, mix( 0xff9967, 0x311e55, y - 264, 96 ) );
		for( int i = 0; i < 8; ++i )
			box( random( width ), y, 2 + random( 35 ), 1, random( 2 ) ? 0x211c4a : 0x765490 );
	}
	image.UnlockRaster();
}

static void ship( Bitmap &image, int scale, bool player )
{
	const char *pattern[] = {
		"      ##                ",
		"      #++#              ",
		"       #+++#   ####     ",
		"      ###+++###oooo#    ",
		"   ~~~#..+++++oooooo##  ",
		"~~~~**#...++++++++++++##",
		"   ~~~#....*********### ",
		"      ###+++########    ",
		"       #+++#            ",
		"      #++#              ",
		"      ##                "
	};
	uint8_t *pixels = image.LockRaster();
	for( int y = 0; y < 11 * scale; ++y )
	{
		auto row = (uint32_t *)( pixels + y * image.GetBytesPerRow() );
		for( int x = 0; x < 24 * scale; ++x )
		{
			uint32_t color = 0;
			switch( pattern[y / scale][x / scale] )
			{
				case '#': color = 0xff10132a; break;
				case '.': color = 0xff485c91; break;
				case '+': color = player ? 0xffe6fffd : 0xffffac65; break;
				case 'o': color = player ? 0xff28cddd : 0xffb34576; break;
				case '*': color = 0xfffff79b; break;
				case '~': color = player ? 0xaa00ffff : 0xaaff5080; break;
			}
			row[player ? x : 24 * scale - x - 1] = color;
		}
	}
	image.UnlockRaster();
}

enum Scene { Full, Partial, Scroll, Stream, Scaled, Overlap, Fullscreen, HD };

class Flight : public View
{
public:
	Flight() : View( home - home.LeftTop(), "flight", CF_FOLLOW_ALL, WID_WILL_DRAW ),
		sky( width, height, CS_RGB32 ),
		courier( 72, 33, CS_RGBA32 ), drone( 48, 22, CS_RGBA32 )
	{
		skyline( sky );
		ship( courier, 3, true );
		ship( drone, 2, false );
	}

	/* Only the producer tests need a writable frame. Expand the source
	 * once so that both resolutions time just a scrolling row copy. */
	void PrepareStream( int scale )
	{
		frame.reset( new Bitmap( width * scale, height * scale, CS_RGB32 ) );
		if( scale == 1 )
			return;
		large.reset( new Bitmap( width * scale, height * scale, CS_RGB32 ) );
		uint8_t *src = sky.LockRaster(), *dst = large->LockRaster();
		for( int y = 0; y < height * scale; ++y )
		{
			auto row = (uint32_t *)( src + y / scale * sky.GetBytesPerRow() );
			for( int x = 0; x < width * scale; ++x )
				( (uint32_t *)dst )[x] = row[x / scale];
			dst += large->GetBytesPerRow();
		}
		large->UnlockRaster();
		sky.UnlockRaster();
	}

	void Paint( const Rect & ) override { Draw( mode, tick, true ); }

	void Draw( Scene scene, int step, bool repaint = false )
	{
		mode = scene;
		tick = step;
		Rect bounds = GetBounds();
		int w = int( bounds.Width() ) + 1, h = int( bounds.Height() ) + 1;
		int offset = step % width;
		SetDrawingMode( DM_COPY );
		if( scene == Partial && !repaint && step > 0 )
		{
			for( auto r : previous )
			{
				r = r & bounds;
				if( r.IsValid() )
					DrawBitmap( &sky, r, r );
			}
		}
		else if( scene == Stream || scene == HD )
		{
			if( !repaint )
			{
				/* Sync after each frame makes this shared raster safe to reuse. */
				Bitmap &source = scene == HD ? *large : sky;
				uint8_t *src = source.LockRaster(), *dst = frame->LockRaster();
				int scale = scene == HD ? 2 : 1;
				int split = offset * scale * 4, rest = width * scale * 4 - split;
				for( int y = 0; y < height * scale; ++y )
				{
					memcpy( dst, src + split, rest );
					memcpy( dst + rest, src, split );
					src += source.GetBytesPerRow();
					dst += frame->GetBytesPerRow();
				}
				frame->UnlockRaster();
				source.UnlockRaster();
			}
			DrawBitmap( frame.get(), frame->GetBounds(), bounds );
		}
		else if( scene == Scroll && offset )
		{
			int split = w * ( width - offset ) / width;
			if( split > 0 )
				DrawBitmap( &sky, Rect( offset, 0, width - 1, height - 1 ), Rect( 0, 0, split - 1, h - 1 ) );
			if( split < w )
				DrawBitmap( &sky, Rect( 0, 0, offset - 1, height - 1 ), Rect( split, 0, w - 1, h - 1 ) );
		}
		else
			DrawBitmap( &sky, sky.GetBounds(), bounds );

		SetDrawingMode( DM_BLEND );
		for( int i = 0; i < 9; ++i )
		{
			Bitmap &sprite = i ? drone : courier;
			int x = i ? w - ( step * ( 2 + i % 3 ) + i * 139 ) % ( w + 48 ) : w / 6;
			int y = i ? ( h - 28 ) * ( 1 + ( i * 5 ) % 8 ) / 9 + int( 10 * sin( step * .055 + i ) )
			          : int( h * altitude + 6 * sin( step * .08 ) ) - 16;
			previous[i] = sprite.GetBounds() + Point( x, y );
			DrawBitmap( &sprite, sprite.GetBounds(), previous[i] );
		}
	}
	Scene mode = Scroll;
	int tick = 0;
	float altitude = .42f;

private:
	Bitmap sky, courier, drone;
	std::unique_ptr<Bitmap> frame, large;
	Rect previous[9];
};

static Rect screen()
{
	IPoint size = Desktop().GetResolution();
	return Rect( 0, 0, size.x - 1, size.y - 1 );
}

class Demo : public Flight
{
public:
	void TimerTick( int ) override
	{
		if( paused )
			return;
		Draw( Scroll, ( tick + 1 ) % 60000 );
		GetWindow()->Sync();
		if( input )
		{
			printf( "response %s %lld us\n", input, (long long)( now() - received ) );
			input = NULL;
		}
	}

	void MouseDown( const Point &p, uint32_t ) override
	{
		received = now();
		MakeFocus();
		altitude = std::clamp( p.y / ( GetBounds().Height() + 1 ), .1f, .9f );
		Respond( "mouse" );
	}

	void KeyDown( const char *key, const char *, uint32_t ) override
	{
		received = now();
		switch( *key )
		{
			case ' ':
				paused = !paused;
				if( paused )
					GetWindow()->RemoveTimer( this, 1 );
				else
					GetWindow()->AddTimer( this, 1, 1000000 / 60, false );
				puts( paused ? "flight paused" : "flight resumed" );
				return;
			case 'w': altitude = std::max( .1f, altitude - .1f ); break;
			case 's': altitude = std::min( .9f, altitude + .1f ); break;
			case 'f':
			{
				Window *win = GetWindow();
				if( !fullscreen )
					saved = win->GetFrame();
				fullscreen = !fullscreen;
				win->SetFlags( fullscreen ? WND_NO_BORDER : 0 );
				win->SetFrame( fullscreen ? screen() : saved );
				break;
			}
			case 'q': case 27: GetWindow()->PostMessage( M_QUIT ); return;
			default: return;
		}
		Respond( *key == 'f' ? ( fullscreen ? "fullscreen" : "window" ) : ( fullscreen ? "flight-key" : "key" ) );
	}

	bool paused = false;

private:
	void Respond( const char *event )
	{
		input = event;
		if( paused )
		{
			Draw( Scroll, tick );
			GetWindow()->Sync();
			input = NULL;
		}
	}

	Rect saved;
	bool fullscreen = false;
	bigtime_t received = 0;
	const char *input = NULL;
};

class Cockpit : public Window
{
public:
	Cockpit() : Window( home, "courier", "Night Courier    |    W / S or click to steer    F fullscreen    Space pause    Q quit" )
	{
		SetSizeLimits( Point( 319, 179 ), Point( 4095, 4095 ) );
		AddChild( pilot );
		pilot->MakeFocus();
		AddTimer( pilot, 1, 1000000 / 60, false );
	}

	void DesktopActivated( int, bool active ) override
	{
		RemoveTimer( pilot, 1 );
		if( active && !pilot->paused )
			AddTimer( pilot, 1, 1000000 / 60, false );
	}

	bool OkToQuit() override
	{
		puts( "flight ended" );
		Application::GetInstance()->PostMessage( M_QUIT );
		return true;
	}

private:
	Demo *pilot = new Demo;
};

static system_info info()
{
	system_info s;
	check( get_system_info( &s ) == 0, "system info" );
	return s;
}

static int usedKiB( const system_info &s )
{
	return ( s.nMaxPages - s.nFreePages ) * 4;
}

static void measure( Window *win, Flight *view, Scene scene, const char *name )
{
	/* The guest clock advances on interrupts. A draw can fit entirely
	 * between ticks. Use the timestamp counter for short intervals and
	 * calibrate it over the whole scene, keeping deadlines on OS time. */
	unsigned a, b, c, d;
	bool tsc = __get_cpuid( 1, &a, &b, &c, &d ) && ( d & ( 1u << 4 ) );
	auto stamp = [tsc]() -> bigtime_t {
		if( !tsc )
			return now();
		return __builtin_ia32_rdtsc();
	};
	const int count = 120;
	bigtime_t work[count], intervals[count - 1], first = 0, last = 0, sum = 0, sync = 0;
	int late = 0, skipped = 0;
	for( int i = 0; i < 8; ++i )
	{
		view->Draw( scene, i );
		win->Sync();
	}
	system_info before = info();
	bigtime_t start = now(), origin = stamp();
	for( int i = 0; i < count; ++i )
	{
		/* Keep an absolute 60 Hz timeline. Skip expired slots, never
		 * queue catch-up frames or spin waiting for the clock. */
		int slot = i + skipped;
		bigtime_t due = start + slot * 1000000LL / 60;
		bigtime_t delay = due - now();
		if( delay > 0 )
			usleep( delay );
		bigtime_t begin = stamp();
		view->Draw( scene, slot + 8 );
		bigtime_t submitted = stamp();
		win->Sync();
		bigtime_t end = stamp(), completed = now();
		check( begin >= last && submitted >= begin && end >= submitted, "counter went backwards" );
		if( i )
			intervals[i - 1] = end - last;
		else
			first = end;
		last = end;
		work[i] = end - begin;
		sum += work[i];
		sync += end - submitted;
		if( completed > start + ( slot + 1 ) * 1000000LL / 60 )
		{
			++late;
			skipped += int( ( completed - start ) * 60 / 1000000 ) - slot;
		}
	}
	bigtime_t elapsed = now() - start;
	check( elapsed > 0 && last > first && first >= origin, "clock did not advance" );
	double perMs = ( last - origin ) * 1000.0 / elapsed;
	system_info after = info();
	bigtime_t active = 0;
	for( int i = 0; i < after.nCPUCount; ++i )
		active += after.asCPUInfo[i].nActiveTime - before.asCPUInfo[i].nActiveTime;
	std::sort( work, work + count );
	std::sort( intervals, intervals + count - 1 );
	printf( "frames %s %dx%d mean=%.3f p50=%.3f p95=%.3f p99=%.3f sync=%.3f fps=%.2f gap95=%.3f gap99=%.3f late=%d skipped=%d cpu=%.1f used=%d clock=%s\n",
		name, int( view->GetBounds().Width() ) + 1, int( view->GetBounds().Height() ) + 1,
		sum / ( count * perMs ), work[59] / perMs, work[113] / perMs, work[118] / perMs,
		sync / ( count * perMs ), ( count - 1 ) * 1000.0 * perMs / ( last - first ),
		intervals[113] / perMs, intervals[117] / perMs, late, skipped, 100.0 * active / ( elapsed * after.nCPUCount ), usedKiB( after ), tsc ? "tsc" : "os" );
}

static void snapshot( Window *win, Flight *view, Scene mode, int step, const char *name )
{
	win->Lock();
	view->Draw( mode, step );
	win->Sync();
	win->Unlock();
	printf( "snapshot %s\n", name );
	check( getchar() != EOF, "serial acknowledgement" );
}

int main( int argc, char **argv )
{
	setvbuf( stdout, NULL, _IOLBF, 0 );
	Application *app = new Application( "application/x-vnd.syllable-courier" );
	if( argc == 1 )
	{
		Cockpit *demo = new Cockpit;
		demo->Show();
		puts( "flight ready" );
		app->Run();
		return 0;
	}
	bool verify = !strcmp( argv[1], "check" );
	check( verify || !strcmp( argv[1], "bench" ), "use framebench [bench|check]" );
	int base = usedKiB( info() );
	Window *win = new Window( home, "frames", "Night Courier", WND_NO_BORDER );
	Flight *view = new Flight;
	win->AddChild( view );
	win->Show();
	usleep( 300000 );
	if( verify )
	{
		snapshot( win, view, Full, 91, "full" );
		win->Lock();
		view->Draw( Full, 90 );
		win->Unlock();
		snapshot( win, view, Partial, 91, "partial" );
		snapshot( win, view, Scroll, 211, "scroll" );
		win->Lock();
		view->PrepareStream( 1 );
		win->Unlock();
		snapshot( win, view, Stream, 211, "stream" );
		_exit( 0 );
	}
	printf( "frame memory base=%d ready=%d KiB\n", base, usedKiB( info() ) );
	win->Lock();
	measure( win, view, Full, "full" );
	measure( win, view, Partial, "partial" );
	measure( win, view, Scroll, "scroll" );
	view->PrepareStream( 1 );
	measure( win, view, Stream, "stream" );
	win->Unlock();

	Window *cover = new Window( Rect( 368, 64, 687, 423 ), "cover", "Cover", WND_NO_BORDER );
	cover->Show();
	usleep( 200000 );
	win->Lock();
	measure( win, view, Overlap, "overlap" );
	win->Unlock();
	cover->Lock();
	cover->Show( false );
	cover->Unlock();
	Rect display = screen();
	win->Lock();
	win->SetFrame( Rect( 0, 0, 767, 431 ) );
	measure( win, view, Scaled, "scaled" );
	win->SetFrame( display );
	measure( win, view, Fullscreen, "fullscreen" );
	view->PrepareStream( 2 );
	measure( win, view, HD, "hd" );
	win->SetFrame( home );
	win->Sync();
	win->Unlock();

	Desktop original;
	Desktop other( original.GetDesktop() == 0 ? 1 : 0 );
	other.Activate();
	usleep( 300000 );
	bool switched = Desktop().GetDesktop() == other.GetDesktop();
	original.Activate();
	usleep( 300000 );
	check( switched && Desktop().GetDesktop() == original.GetDesktop(), "desktop round trip" );
	win->Lock();
	check( view->GetBounds().Width() == width - 1 && view->GetBounds().Height() == height - 1, "resize back" );
	view->Draw( Full, 91 );
	win->Sync();
	win->Unlock();
	puts( "framebench passed" );
	_exit( 0 );
}
