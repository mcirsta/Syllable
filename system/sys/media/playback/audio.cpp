/* Shared PCM output and audio master clock. No application server. */
#ifdef PLAYBACK_TRACE
#include "playback_trace.h"
#endif
#include <media/audio.h>
#include <media/playback.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <sys/resource.h>
#include <thread>
extern "C" {
#include <libavutil/frame.h>
#include <libswresample/swresample.h>
}

using namespace os;

namespace
{
using namespace std::chrono;
int64_t nowUs()
{
	return duration_cast<microseconds>( steady_clock::now().time_since_epoch() ).count();
}

}

struct AudioSession::State
{
	Playback decoder;
	PlaybackFrame frame;
	std::unique_ptr<AudioOutput> own;
	AudioOutput *sink = nullptr;
	std::thread thread;
	std::mutex mutex;
	std::condition_variable changed;
	void (*notify)( void * ) = nullptr;
	void *context = nullptr;
	AudioPosition position;
	AudioStats stats;
	int64_t base = 0;
	bool stop = false, paused = false, muted = false;
	int gain = 100, applied = -1;
	bool localGain = false;
	SwrContext *swr = nullptr;

	// Only transport/device failures justify reopening. A decoder error
	// must never turn into a second pass over the same file.
	bool disconnected = false;
	int output( int rc )
	{
		if( rc == -EPIPE || rc == -EIO || rc == -ENODEV || rc == -ECONNRESET ||
		    rc == -ETIMEDOUT || rc == -ENOTCONN )
			disconnected = true;
		return rc;
	}

	int sample()
	{
		AudioPosition p;
		int rc = output( sink->Position( p ) );
		if( rc < 0 )
			return rc;
		std::lock_guard lock( mutex );
#ifdef PLAYBACK_TRACE
		if( position.running && p.observedUs > position.observedUs && p.played >= position.played )
		{
			int64_t predicted = std::min<int64_t>( p.observedUs-position.observedUs,
			                    int64_t( position.queued )*1000000/stats.rate );
			int64_t error = int64_t( p.played-position.played )*1000000/stats.rate - predicted;
			if( error > 0 )
				trace::stats.ahead.add( error );
			else if( error < 0 )
				trace::stats.behind.add( -error );
		}
#endif
		position = p;
		stats.played = p.played;
		stats.queued = p.queued;
		stats.underruns = p.underruns;
		stats.events = p.events;
		stats.started |= p.running || p.played != 0;
		auto previous = stats.timeUs / 1000000;
		stats.timeUs = base + int64_t( p.played ) * 1000000 / stats.rate;
		if( stats.timeUs / 1000000 != previous )
			changed.notify_all();
		return 0;
	}

	// Only the feeder touches the device. Never hold the control lock
	// across a blocking write, a device operation or a decoder read.
	int ready()
	{
		std::unique_lock lock( mutex );
		while( paused && !stop )
		{
			lock.unlock();
			int rc = output( sink->Pause( true ) );
			if( rc < 0 || ( rc = sample() ) < 0 )
				return rc;
			lock.lock();
			stats.paused = true;
			changed.wait( lock, [&]{ return !paused || stop; } );
			if( stop )
				break;
			lock.unlock();
			rc = output( sink->Pause( false ) );
			if( rc < 0 || ( rc = sample() ) < 0 )
				return rc;
			lock.lock();
			stats.paused = false;
		}
		return stop ? -ECANCELED : muted ? 0 : gain;
	}

	int send( const int16_t *pcm, int frames )
	{
		while( frames )
		{
			int volume = ready();
			if( volume < 0 )
				return volume;
			int n = std::min( frames, 512 );
			if( volume != applied && !localGain )
			{
				int rc = output( sink->Gain( volume, !volume ) );
				if( rc == -ENOTSUP )
					localGain = true;
				else if( rc < 0 )
					return rc;
				applied = volume;
			}
			const int16_t *data = pcm;
			int16_t scaled[2*512];
			if( localGain && volume != 100 )
			{
				for( int i = 0; i < 2*n; ++i )
					scaled[i] = int( pcm[i] ) * volume / 100;
				data = scaled;
			}
#ifdef PLAYBACK_TRACE
			auto &timing = trace::stats;
			trace::Stamp begin;
			if( timing.lastPush )
				timing.pushGap.add( begin.time-timing.lastPush );
			timing.partial += n != stats.period;
#endif
			int rc = output( sink->Write( data, n ) );
#ifdef PLAYBACK_TRACE
			timing.writes.finish( begin );
			timing.lastPush = trace::now();
#endif
			if( rc < 0 || ( rc = sample() ) < 0 )
				return rc;
			frames -= n;
			pcm += 2*n;
		}
		return 0;
	}

	int run( int hasFrame )
	{
		if( !hasFrame )
			return 0;
		int rate = frame.SampleRate();
		if( rate < 8000 || rate > 192000 )
			return -ENOTSUP;
		int channels = frame.Channels();
		auto fmt = AVSampleFormat( frame.frame->format );
		bool direct = rate == stats.rate && channels == 2 && fmt == AV_SAMPLE_FMT_S16;
		int rc = 0;
		if( !direct )
		{
			AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
			AVChannelLayout mono = AV_CHANNEL_LAYOUT_MONO;
			rc = swr_alloc_set_opts2( &swr, &stereo, AV_SAMPLE_FMT_S16, stats.rate,
			                          channels == 1 ? &mono : &stereo, fmt, rate, 0, nullptr );
			// Duplicate mono at unity gain, as for the original AAC path.
			const double duplicate[] = { 1, 1 };
			if( rc >= 0 && channels == 1 )
				rc = swr_set_matrix( swr, duplicate, 1 );
			if( rc < 0 || ( rc = swr_init( swr ) ) < 0 )
				return rc;
		}
		// Reuse the conversion buffer for the unfinished device period.
		// Never carry samples across a gap, seek or device reopen.
		int16_t pcm[2*2048];
		int pending = 0;
		const int period = std::clamp( stats.period, 1, 512 );
		auto convert = [&]( const uint8_t **src, int count ) {
			auto out = reinterpret_cast<uint8_t *>( pcm + 2*pending );
			int made = swr_convert( swr, &out, 2048-pending, src, count );
			if( made < 0 )
				return made;
			pending += made;
			int full = pending - pending%period;
			if( full )
			{
				int result = send( pcm, full );
				if( result < 0 )
					return result;
				pending -= full;
				if( pending )
					memmove( pcm, pcm+2*full, pending*4 );
			}
			return made;
		};
		int64_t input = 0;
		do
		{
			if( frame.SampleRate() != rate || frame.Channels() != channels || frame.frame->format != fmt )
				return -ENOTSUP;
			// Preserve stream offsets, missing spans and overlapping audio
			// blocks. Work in samples to avoid accumulating rounded times.
			int64_t pts = frame.TimeUs();
			if( pts < 0 || pts > 86400000000LL )
				return -ERANGE;
			int64_t offset = ( ( pts - base ) * rate + 500000 ) / 1000000 - input;
			if( std::abs( offset ) <= rate / 1000 )
				offset = 0;
			if( offset > 60LL * rate )
				return -ERANGE;
			if( offset > 0 )
			{
				input += offset;
				int64_t gap = ( offset * stats.rate + rate/2 ) / rate;
				if( pending && ( rc = send( pcm, pending ) ) < 0 )
					return rc;
				pending = 0;
				memset( pcm, 0, sizeof pcm );
				while( gap )
				{
					int n = std::min<int64_t>( gap, 2048 );
					if( ( rc = send( pcm, n ) ) < 0 )
						return rc;
					gap -= n;
				}
			}
			int skip = std::clamp<int64_t>( -offset, 0, frame.Samples() );
			int count = frame.Samples() - skip;
			input += count;
			int stride = frame.Stride( 0 );
			const uint8_t *src[] = { frame.Plane( 0 ) + skip*stride, frame.Plane( 1 ) };
			if( src[1] )
				src[1] += skip*stride;
			if( direct )
			{
				if( ( rc = send( reinterpret_cast<const int16_t *>( src[0] ), count ) ) < 0 )
					return rc;
				count = 0;
			}
			while( count > 0 )
			{
				int n = std::min( count, rate >= stats.rate ? 1024 : 256 );
				if( ( rc = convert( src, n ) ) < 0 )
					return rc;
				count -= n;
				src[0] += n*stride;
				if( src[1] )
					src[1] += n*stride;
			}
			if( ( rc = ready() ) < 0 )
				return rc;
#ifdef PLAYBACK_TRACE
			auto start = trace::now();
#endif
			rc = decoder.Next( frame );
#ifdef PLAYBACK_TRACE
			trace::stats.audioNext.add( trace::now()-start );
#endif
		} while( rc > 0 );
		if( rc < 0 )
			return rc;
		if( swr )
		{
			do { rc = convert( nullptr, 0 ); } while( rc > 0 );
			if( rc < 0 || ( pending && ( rc = send( pcm, pending ) ) < 0 ) )
				return rc;
		}
		if( rc < 0 || ( rc = output( sink->Drain() ) ) < 0 )
			return rc;
		return sample();
	}

	void format( int rate )
	{
		stats.rate = rate;
		stats.period = sink->Period();
		stats.device = sink->Device();
	}

	// At most one recovery per open/seek. Resume from the last hardware
	// observation, never from the decoder's prefetched position.
	int recover()
	{
		{
			std::lock_guard lock( mutex );
			if( stop )
				return -ECANCELED;
			position = {};
			base = stats.timeUs;
			stats.queued = 0;
		}
		sink->Close();
		swr_free( &swr );
		frame.Release();
		int rc = decoder.Seek( base );
		if( rc < 0 || ( rc = decoder.Next( frame ) ) <= 0 )
			return rc;
		int rate = sink->Open( frame.SampleRate() );
		if( rate <= 0 )
			return rate ? rate : -EIO;
		{
			std::lock_guard lock( mutex );
			format( rate );
			++stats.recoveries;
			stats.played = 0;
			stats.paused = false;
			applied = -1;
		}
		return run( rc );
	}

	void join()
	{
		{
			std::lock_guard lock( mutex );
			stop = true;
			changed.notify_all();
		}
		if( thread.joinable() )
			thread.join();
		swr_free( &swr );
		frame.Release();
	}

	int start( int64_t at, bool hold, bool opening, bool reconnect = false )
	{
		int rc = decoder.Next( frame );
		if( rc < 0 || ( !rc && opening ) )
			return rc < 0 ? rc : -ENODATA;
		int rate = opening || reconnect ? sink->Open( rc ? frame.SampleRate() : stats.rate ) : stats.rate;
		if( rate <= 0 )
			return rate ? rate : -EINVAL;
		std::lock_guard lock( mutex );
		stop = false;
		paused = hold;
		position = {};
		stats = {};
		stats.timeUs = base = at;
		format( rate );
		stats.recoveries = reconnect;
		disconnected = false;
		try
		{
			thread = std::thread( [this, rc] {
				// This worker sleeps on device space. Prefer it over CPU-bound
				// decoding where permitted. Normal priority also remains usable.
				setpriority( PRIO_PROCESS, 0, -10 );
#ifdef PLAYBACK_TRACE
				trace::stats.feederNice = getpriority( PRIO_PROCESS, 0 );
#endif
				int result = run( rc );
				if( result < 0 && disconnected && own && !stats.recoveries )
					result = recover();
				std::unique_lock lock( mutex );
#ifdef PLAYBACK_TRACE
				if( !stop && !result )
					trace::drained = trace::now();
#endif
				stats.error = stop ? 0 : result;
				stats.finished = true;
				changed.notify_all();
				if( notify && !stop )
				{
					lock.unlock();
					notify( context );
				}
			} );
		}
		catch( const std::exception & ) { return -EAGAIN; }
		return 0;
	}
};

AudioSession::AudioSession() : state( new State ) {}
AudioSession::~AudioSession() { Close(); delete state; }
void AudioSession::OnFinish( void (*notify)( void * ), void *context )
{
	state->notify = notify;
	state->context = context;
}
void AudioSession::Close()
{
	state->join();
	state->decoder.Close();
	if( state->sink )
		state->sink->Close();
	state->sink = nullptr;
	state->own.reset();
}
int AudioSession::Open( const char *path, AudioOutput *output, bool paused, int stream,
                        const std::atomic<bool> *cancel, int device )
{
	Close();
	int rc = state->decoder.Open( path, 1, Playback::AudioOnly, -1, stream, 0, cancel );
	if( rc < 0 )
		return rc;
	if( !output )
	{
		state->own.reset( AudioOutput::Create() );
		if( !state->own )
		{
			Close();
			return -ENOMEM;
		}
		output = state->own.get();
		if( ( rc = output->SelectDevice( device ) ) < 0 )
		{
			Close();
			return rc;
		}
	}
	state->applied = -1;
	state->localGain = false;
	state->sink = output;
	rc = state->start( 0, paused, true );
	if( rc < 0 )
		Close();
	return rc;
}
int AudioSession::Seek( int64_t us, bool paused )
{
	if( !state->sink || us < 0 || us > 86400000000LL )
		return -EINVAL;
	state->join();
	// A paused stream may first notice a dead mixer on Flush.
	int rc = state->output( state->sink->Flush() );
	bool reconnect = rc < 0 && state->own && state->disconnected;
	if( reconnect )
	{
		state->sink->Close();
		state->applied = -1;
	}
	else if( rc < 0 )
		return rc;
	if( ( rc = state->decoder.Seek( us ) ) < 0 )
		return rc;
	return state->start( us, paused, false, reconnect );
}
void AudioSession::Pause( bool paused )
{
	std::lock_guard lock( state->mutex );
	state->paused = paused;
	state->changed.notify_all();
}
void AudioSession::Volume( int percent, bool muted )
{
	std::lock_guard lock( state->mutex );
	state->gain = std::clamp( percent, 0, 100 );
	state->muted = muted;
}
AudioStats AudioSession::Stats() const
{
	std::lock_guard lock( state->mutex );
	auto result = state->stats;
	auto &pos = state->position;
	if( pos.running && !result.finished )
		result.timeUs += std::clamp<int64_t>( nowUs() - pos.observedUs, 0, int64_t( pos.queued ) * 1000000 / result.rate );
	return result;
}
bool AudioSession::WaitForEnd( int seconds ) const
{
	std::unique_lock lock( state->mutex );
	return state->changed.wait_for( lock, std::chrono::seconds( seconds ), [&]{ return state->stats.finished; } );
}
void AudioSession::WaitForTail( int64_t second ) const
{
	std::unique_lock lock( state->mutex );
	state->changed.wait( lock, [&]{ return state->stats.finished || state->paused || state->stop ||
		( second >= 0 && state->stats.timeUs/1000000 > second ); } );
}
