#include "protocol.h"
#include <memory>
#include <unistd.h>

int main()
{
	if( !getuid() || !geteuid() )
		return 1;
	std::unique_ptr<os::AudioOutput> device( os::AudioOutput::DirectDevice() );
	return device ? audio::run( 3, *device ) : 1;
}
