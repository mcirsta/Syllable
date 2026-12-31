/* Opt-in Night Courier frame timing client. */
#include "../../../../apps/other/nightcourier/courier.h"
#include <cpuid.h>
#include <memory>
#include <cstdio>
#include <cstring>
#include <time.h>
#include <unistd.h>
#include <syllable/sysinfo.h>

using namespace courier;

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

enum Scene { Full, Partial, Scroll, Stream, Scaled, Overlap, Fullscreen, HD };

class Benchmark : public Flight
{
public:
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
		else
			Background( scene == Scroll ? offset : 0 );
		Ships( step, previous );
	}

private:
	Scene mode = Scroll;
	std::unique_ptr<Bitmap> frame, large;
	Rect previous[9];
};

class TimedDemo : public Demo
{
public:
	void TimerTick( int id ) override
	{
		Demo::TimerTick( id );
		if( input && !paused )
		{
			printf( "response %s %lld us\n", input, (long long)( now() - received ) );
			input = nullptr;
		}
	}

	void MouseDown( const Point &p, uint32_t buttons ) override
	{
		received = now();
		Demo::MouseDown( p, buttons );
		input = "mouse";
	}

	void KeyDown( const char *key, const char *raw, uint32_t flags ) override
	{
		received = now();
		Demo::KeyDown( key, raw, flags );
		if( *key == ' ' )
			puts( paused ? "flight paused" : "flight resumed" );
		else if( *key == 'f' )
			input = fullscreen ? "fullscreen" : "window";
		else if( *key == 'w' || *key == 's' )
			input = fullscreen ? "flight-key" : "key";
	}

private:
	bigtime_t received = 0;
	const char *input = nullptr;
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

static void measure( Window *win, Benchmark *view, Scene scene, const char *name )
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

static void snapshot( Window *win, Benchmark *view, Scene mode, int step, const char *name )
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
		Cockpit *demo = new Cockpit( new TimedDemo );
		demo->Show();
		puts( "flight ready" );
		app->Run();
		puts( "flight ended" );
		return 0;
	}
	bool verify = !strcmp( argv[1], "check" );
	check( verify || !strcmp( argv[1], "bench" ), "use framebench [bench|check]" );
	int base = usedKiB( info() );
	Window *win = new Window( home, "frames", "Night Courier", WND_NO_BORDER );
	Benchmark *view = new Benchmark;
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
