/* One serialized producer per connection. Only PCM crosses the writable
 * mapping. Acknowledgements provide backpressure without a shared lock. */
#include "protocol.h"
#include <algorithm>
#include <cstring>
#include <new>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace
{
class Stream final : public os::AudioOutput
{
	sockaddr_un address{};
	int fd = -1, data = -1, status = -1, offset = 0, requested = 512, period = 512;
	int selected = -1;
	int16_t *samples = nullptr;
	const audio::Status *clock = nullptr;
	audio::Reply reply{};
	int fail( int error )
	{
		Close();
		return -error;
	}
	int command( int op, int value = 0 )
	{
		if( fd < 0 )
			return -EBADF;
		audio::Request request{ op, value };
		ssize_t n;
		do
			n = send( fd, &request, sizeof request, MSG_NOSIGNAL | MSG_DONTWAIT );
		while( n < 0 && errno == EINTR );
		if( n != sizeof request )
			return fail( n < 0 ? errno : EPIPE );
		for( size_t done = 0; done < sizeof reply; done += n )
		{
			pollfd wait{ fd, POLLIN, 0 };
			int rc;
			do
				rc = poll( &wait, 1, 3000 );
			while( rc < 0 && errno == EINTR );
			if( rc <= 0 )
				return fail( rc ? errno : ETIMEDOUT );
			do
				n = read( fd, (char *)&reply + done, sizeof reply - done );
			while( n < 0 && errno == EINTR );
			if( n <= 0 )
				return fail( n ? errno : EPIPE );
		}
		return reply.result;
	}
public:
	explicit Stream( const char *endpoint )
	{
		address.sun_family = AF_UNIX;
		if( endpoint && strlen( endpoint ) < sizeof address.sun_path )
			strcpy( address.sun_path, endpoint );
	}
	~Stream() override { Close(); }
	void Close() override
	{
		if( data >= 0 )
			delete_area( data );
		if( status >= 0 )
			delete_area( status );
		if( fd >= 0 )
			close( fd );
		data = status = fd = -1;
		clock = nullptr;
		offset = 0;
	}
	int Device() const override { return clock ? clock->device : -1; }
	int SelectDevice( int id ) override
	{
		if( fd >= 0 )
			return -EBUSY;
		if( id < -1 || id >= INT32_MAX/audio::deviceUnit )
			return -EINVAL;
		selected = id;
		return 0;
	}
	int SetPeriod( int frames ) override
	{
		if( fd >= 0 )
			return -EBUSY;
		if( frames != 128 && frames != 256 && frames != 512 )
			return -EINVAL;
		requested = frames;
		return 0;
	}
	int Period() const override { return period; }
	int Open( int ) override
	{
		Close();
		if( !address.sun_path[0] )
			return -EINVAL;
		fd = socket( AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0 );
		if( fd < 0 || connect( fd, (sockaddr *)&address, sizeof address ) < 0 )
			return fail( errno );
		int rate = command( audio::Open, requested + ( selected+1 ) * audio::deviceUnit );
		if( rate < 0 )
			return fail( -rate );
		period = reply.period;
		if( ( rate != 48000 && rate != 44100 ) || ( period != 128 && period != 256 && period != 512 ) )
			return fail( EPROTO );
		void *ptr = nullptr;
		data = clone_area( "audio PCM", &ptr, AREA_READ | AREA_WRITE, AREA_NO_LOCK, reply.data );
		if( data < 0 )
			return fail( errno );
		AreaInfo_s info;
		if( get_area_info( data, &info ) < 0 || info.nSize < audio::capacity * 4 )
			return fail( EPROTO );
		samples = (int16_t *)ptr;
		// Fault in the four shared pages before playback. Doing this on
		// the producer keeps first-write faults off the mixer's event loop.
		memset( samples, 0, audio::capacity * 2 * sizeof( *samples ) );
		ptr = nullptr;
		status = clone_area( "audio clock", &ptr, AREA_READ, AREA_NO_LOCK, reply.status );
		if( status < 0 )
			return fail( errno );
		clock = (const audio::Status *)ptr;
		return rate;
	}
	int Position( os::AudioPosition &pos ) override
	{
		if( !clock )
			return -EBADF;
		// If preempted in the middle of publication, let the server
		// finish instead of spinning at the producer's priority.
		for( int i = 0; i < 3; ++i )
		{
			if( clock->read( pos ) )
				return 0;
			int rc = command( audio::Sync );
			if( rc < 0 )
				return rc;
		}
		return -EIO;
	}
	int Write( const int16_t *pcm, int frames ) override
	{
		if( fd < 0 || !pcm || frames < 0 || frames > INT32_MAX/4 )
			return -EINVAL;
		while( frames )
		{
			int n = std::min( frames, period );
			int first = std::min( n, audio::capacity-offset );
			memcpy( samples + offset*2, pcm, first*4 );
			memcpy( samples, pcm + first*2, ( n-first )*4 );
			int rc = command( audio::Push, n );
			if( rc < 0 )
				return rc;
			offset = ( offset+n ) % audio::capacity;
			pcm += n*2;
			frames -= n;
		}
		return 0;
	}
	int Gain( int percent, bool mute, bool master ) override
	{
		if( percent < 0 || percent > 100 )
			return -EINVAL;
		return command( master ? audio::Master : audio::Gain, mute ? 0 : percent );
	}
	int Pause( bool paused ) override { return command( paused ? audio::Pause : audio::Resume ); }
	int Flush() override
	{
		int rc = command( audio::Flush );
		if( !rc )
			offset = 0;
		return rc;
	}
	int Drain() override { return command( audio::Drain ); }
};
}

os::AudioOutput *os::AudioOutput::Shared( const char *path ) { return new( std::nothrow ) Stream( path ); }
os::AudioOutput *os::AudioOutput::Create() { return Shared(); }

int os::PCMConverter::Write( AudioOutput &sink, const int16_t *samples, int frames )
{
	if( !samples || frames < 0 || frames > INT32_MAX/4 || ( channels != 1 && channels != 2 ) ||
	    source < 8000 || source > 96000 || ( target != 48000 && target != 44100 ) )
		return -EINVAL;
	if( source == target && channels == 2 )
		return sink.Write( samples, frames );
	int16_t buffer[1024];
	int used = 0;
	for( int i = 0; i < frames; ++i, samples += channels )
	{
		int16_t next[2] = { samples[0], samples[channels-1] };
		if( !initialized )
		{
			memcpy( previous, next, sizeof next );
			initialized = true;
		}
		// Rational phase survives calls, so small writes cannot accumulate drift.
		phase += target;
		while( phase >= source )
		{
			phase -= source;
			for( int ch = 0; ch < 2; ++ch )
				buffer[2*used+ch] = ( previous[ch]*phase + next[ch]*( target-phase ) ) / target;
			if( ++used == 512 )
			{
				int rc = sink.Write( buffer, used );
				if( rc < 0 )
					return rc;
				used = 0;
			}
		}
		memcpy( previous, next, sizeof next );
	}
	return used ? sink.Write( buffer, used ) : 0;
}
