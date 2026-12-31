/* The direct backend is used by audiod and explicit device tests. */
#include <media/audio.h>
#include <syllable/hda.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <initializer_list>
#include <new>
#include <sys/ioctl.h>
#include <unistd.h>

using namespace os;
namespace
{
class Direct final : public AudioOutput
{
	int fd = -1, period = 512;
	int command( int cmd, void *arg = nullptr )
	{
		return ioctl( fd, cmd, arg ) < 0 ? -errno : 0;
	}
public:
	~Direct() override { Close(); }
	int SetPeriod( int frames ) override
	{
		if( fd >= 0 )
			return -EBUSY;
		if( frames != 512 && frames != 256 && frames != 128 )
			return -EINVAL;
		period = frames;
		return 0;
	}
	int Period() const override { return period; }
	int Open( int preferred ) override
	{
		Close();
		DIR *dir = opendir( "/dev/audio" );
		if( !dir )
			return -ENODEV;
		int result = -ENODEV;
		while( auto entry = readdir( dir ) )
		{
			const char *name = entry->d_name;
			if( strncmp( name, "hda_", 4 ) || !strstr( name, "_pcm" ) )
				continue;
			char path[300];
			snprintf( path, sizeof path, "/dev/audio/%s", name );
			fd = open( path, O_WRONLY | O_CLOEXEC );
			if( fd < 0 )
			{
				result = -errno;
				continue;
			}
			if( period != 512 && ( result = command( HDA_SET_PERIOD, &period ) ) < 0 )
			{
				Close();
				continue;
			}
			int first = preferred == 44100 ? 44100 : 48000;
			for( int rate : { first, first == 48000 ? 44100 : 48000 } )
			{
				if( rate != 44100 && rate != 48000 )
					continue;
				HDAFormat_s format{ 2, rate, 16 };
				result = command( HDA_SET_FORMAT, &format );
				if( !result )
				{
					closedir( dir );
					return rate;
				}
			}
			Close();
		}
		closedir( dir );
		return result;
	}
	int Write( const int16_t *samples, int frames ) override
	{
		if( !samples || frames < 0 || frames > INT32_MAX/4 )
			return -EINVAL;
		while( frames )
		{
			ssize_t n = write( fd, samples, frames * 4 );
			if( n < 0 && errno == EINTR )
				continue;
			if( n <= 0 || n % 4 )
				return n < 0 ? -errno : -EIO;
			samples += n/2;
			frames -= n/4;
		}
		return 0;
	}
	int Position( AudioPosition &pos ) override
	{
		HDAPosition_s p;
		int rc = command( HDA_POSITION, &p );
		if( rc < 0 || p.errors )
			return rc < 0 ? rc : -EIO;
		pos = { p.played, p.observed_us, p.queued, p.underruns, bool( p.running ) };
		return 0;
	}
	int Pause( bool paused ) override { return command( paused ? HDA_PAUSE : HDA_RESUME ); }
	int Flush() override { return command( HDA_CLEAR ); }
	int Drain() override { return command( HDA_DRAIN ); }
	void Close() override
	{
		if( fd >= 0 )
			close( fd );
		fd = -1;
	}
};
}

AudioOutput *AudioOutput::DirectDevice() { return new( std::nothrow ) Direct; }
