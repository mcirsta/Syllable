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
bool endpoint( const char *name, char *path )
{
	if( strncmp( name, "hda_", 4 ) )
		return false;
	const char *end = name + 4 + strspn( name+4, "0123456789" );
	if( end == name+4 || strcmp( end, "_pcm" ) )
		return false;
	return snprintf( path, 300, "/dev/audio/%s", name ) < 300;
}

class Direct final : public AudioOutput
{
	int fd = -1, period = 512, selected = -1, active = -1;
	int command( int cmd, void *arg = nullptr )
	{
		return ioctl( fd, cmd, arg ) < 0 ? -errno : 0;
	}
public:
	~Direct() override { Close(); }
	int RefillDescriptor() const override { return fd; }
	int Device() const override { return active; }
	int SelectDevice( int id ) override
	{
		if( fd >= 0 )
			return -EBUSY;
		if( id < -1 )
			return -EINVAL;
		selected = id;
		return 0;
	}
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
			char path[300];
			if( !endpoint( entry->d_name, path ) )
				continue;
			if( selected >= 0 )
			{
				char wanted[64];
				snprintf( wanted, sizeof wanted, "/dev/audio/hda_%d_pcm", selected );
				if( strcmp( wanted, path ) )
					continue;
			}
			fd = open( path, O_WRONLY | O_CLOEXEC );
			if( fd < 0 )
			{
				result = -errno;
				continue;
			}
			HDAOutputInfo_s info;
			if( ( result = command( HDA_GET_OUTPUT_INFO, &info ) ) < 0 ||
			    ( selected >= 0 && info.device != selected ) )
			{
				Close();
				result = -ENODEV;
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
				if( !( info.rates & ( rate == 44100 ? HDA_44100 : HDA_48000 ) ) )
					continue;
				HDAFormat_s format{ 2, rate, 16 };
				result = command( HDA_SET_FORMAT, &format );
				if( !result )
				{
					active = info.device;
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
		pos = { p.played, p.observed_us, p.queued, p.underruns, bool( p.running ), { p.underruns } };
		return 0;
	}
	int Pause( bool paused ) override { return command( paused ? HDA_PAUSE : HDA_RESUME ); }
	int Flush() override { return command( HDA_CLEAR ); }
	int Drain() override { return command( HDA_DRAIN ); }
	void Close() override
	{
		if( fd >= 0 )
			close( fd );
		fd = active = -1;
	}
};
}

AudioOutput *AudioOutput::DirectDevice() { return new( std::nothrow ) Direct; }

int AudioOutput::Devices( AudioDevice *out, int capacity )
{
	if( capacity < 0 || ( capacity && !out ) )
		return -EINVAL;
	DIR *dir = opendir( "/dev/audio" );
	if( !dir )
		return errno == ENOENT ? 0 : -errno;
	int count = 0;
	while( auto entry = readdir( dir ) )
	{
		char path[300];
		if( !endpoint( entry->d_name, path ) )
			continue;
		int fd = open( path, O_RDONLY | O_CLOEXEC );
		if( fd < 0 )
			continue;
		HDAOutputInfo_s info;
		int rc = ioctl( fd, HDA_GET_OUTPUT_INFO, &info );
		close( fd );
		if( rc < 0 )
			continue;
		if( count < capacity )
		{
			auto &d = out[count];
			d.id = info.device;
			d.codec = info.codec_id;
			d.hz44100 = info.rates & HDA_44100;
			d.hz48000 = info.rates & HDA_48000;
			d.speakers = info.routes & HDA_SPEAKER;
			d.headphones = info.routes & HDA_HEADPHONE;
			d.line = info.routes & HDA_LINE;
			memcpy( d.name, info.name, sizeof d.name );
			d.name[sizeof d.name-1] = 0;
		}
		++count;
	}
	closedir( dir );
	return count;
}
