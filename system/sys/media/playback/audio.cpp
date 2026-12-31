/* Shared PCM output and audio master clock. No application server. */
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
	AudioPosition position;
	AudioStats stats;
	int64_t base = 0;
	bool stop = false, paused = false, muted = false;
	int gain = 100, applied = -1;
	bool localGain = false;
	SwrContext *swr = nullptr;

	int sample()
	{
		AudioPosition p;
		int rc = sink->Position( p );
		if( rc < 0 )
			return rc;
		std::lock_guard lock( mutex );
		position = p;
		stats.played = p.played;
		stats.queued = p.queued;
		stats.underruns = p.underruns;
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
			int rc = sink->Pause( true );
			if( rc < 0 || ( rc = sample() ) < 0 )
				return rc;
			lock.lock();
			stats.paused = true;
			changed.wait( lock, [&]{ return !paused || stop; } );
			if( stop )
				break;
			lock.unlock();
			rc = sink->Pause( false );
			if( rc < 0 || ( rc = sample() ) < 0 )
				return rc;
			lock.lock();
			stats.paused = false;
		}
		return stop ? -ECANCELED : muted ? 0 : gain;
	}

	int send( int16_t *pcm, int frames )
	{
		while( frames )
		{
			int volume = ready();
			if( volume < 0 )
				return volume;
			int n = std::min( frames, 512 );
			if( volume != applied && !localGain )
			{
				int rc = sink->Gain( volume, !volume );
				if( rc == -ENOTSUP )
					localGain = true;
				else if( rc < 0 )
					return rc;
				applied = volume;
			}
			if( localGain && volume != 100 )
				for( int i = 0; i < 2*n; ++i )
					pcm[i] = int( pcm[i] ) * volume / 100;
			int rc = sink->Write( pcm, n );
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
		AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
		int rc = swr_alloc_set_opts2( &swr, &stereo, AV_SAMPLE_FMT_S16, stats.rate,
		                             &stereo, AV_SAMPLE_FMT_FLTP, rate, 0, nullptr );
		if( rc < 0 || ( rc = swr_init( swr ) ) < 0 )
			return rc;
		int16_t pcm[2*2048];
		uint8_t *out = reinterpret_cast<uint8_t *>( pcm );
		int64_t input = 0;
		do
		{
			if( frame.SampleRate() != rate || frame.Channels() < 1 || frame.Channels() > 2 )
				return -ENOTSUP;
			// Preserve stream offsets, missing spans and overlapping AAC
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
			const uint8_t *src[] = { frame.Plane( 0 ) + skip*4, frame.Plane( frame.Channels()-1 ) + skip*4 };
			while( count > 0 )
			{
				int n = std::min( count, rate >= stats.rate ? 512 : 256 );
				int made = swr_convert( swr, &out, 2048, src, n );
				if( made < 0 || ( rc = send( pcm, made ) ) < 0 )
					return made < 0 ? made : rc;
				count -= n;
				src[0] += n*4;
				src[1] += n*4;
			}
			if( ( rc = ready() ) < 0 )
				return rc;
		} while( ( rc = decoder.Next( frame ) ) > 0 );
		if( rc < 0 )
			return rc;
		while( ( rc = swr_convert( swr, &out, 2048, nullptr, 0 ) ) > 0 )
			if( ( rc = send( pcm, rc ) ) < 0 )
				return rc;
		if( rc < 0 || ( rc = sink->Drain() ) < 0 )
			return rc;
		return sample();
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

	int start( int64_t at, bool hold, bool opening )
	{
		int rc = decoder.Next( frame );
		if( rc < 0 || ( !rc && opening ) )
			return rc < 0 ? rc : -ENODATA;
		int rate = opening ? sink->Open( frame.SampleRate() ) : stats.rate;
		if( rate <= 0 )
			return rate ? rate : -EINVAL;
		std::lock_guard lock( mutex );
		stop = false;
		paused = hold;
		position = {};
		stats = {};
		stats.timeUs = base = at;
		stats.rate = rate;
		try
		{
			thread = std::thread( [this, rc] {
				// This worker sleeps on device space. Prefer it over CPU-bound
				// decoding where permitted. Normal priority also remains usable.
				setpriority( PRIO_PROCESS, 0, -10 );
				int result = run( rc );
				std::lock_guard lock( mutex );
				stats.error = stop ? 0 : result;
				stats.finished = true;
				changed.notify_all();
			} );
		}
		catch( const std::exception & ) { return -EAGAIN; }
		return 0;
	}
};

AudioSession::AudioSession() : state( new State ) {}
AudioSession::~AudioSession() { Close(); delete state; }
void AudioSession::Close()
{
	state->join();
	state->decoder.Close();
	if( state->sink )
		state->sink->Close();
	state->sink = nullptr;
	state->own.reset();
}
int AudioSession::Open( const char *path, AudioOutput *output, bool paused, int stream )
{
	Close();
	int rc = state->decoder.Open( path, 1, Playback::AudioOnly, -1, stream );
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
	int rc = state->sink->Flush();
	if( rc < 0 || ( rc = state->decoder.Seek( us ) ) < 0 )
		return rc;
	return state->start( us, paused, false );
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
