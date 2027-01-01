/* Keep FFmpeg's own pool, stride, padding and lifetime rules. Only change
 * how a large zero-filled plane is obtained on a pool miss. */
#include <sys/mman.h>
#include <cstdint>
extern "C" {
#include <libavutil/buffer.h>
}

static void releasePlane( void *size, uint8_t *data )
{
	munmap( data, reinterpret_cast<size_t>( size ) );
}

static AVBufferRef *allocatePlane( size_t size )
{
	void *data = mmap( nullptr, size, PROT_READ | PROT_WRITE,
	                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_POPULATE, -1, 0 );
	if( data == MAP_FAILED )
		return av_buffer_allocz( size );
	auto ref = av_buffer_create( static_cast<uint8_t *>( data ), size, releasePlane,
	                             reinterpret_cast<void *>( size ), 0 );
	if( !ref )
		munmap( data, size );
	return ref;
}

using Allocate = AVBufferRef *(*)( size_t );
extern "C" AVBufferPool *__real_av_buffer_pool_init( size_t, Allocate );
extern "C" __attribute__((visibility("hidden")))
AVBufferPool *__wrap_av_buffer_pool_init( size_t size, Allocate alloc )
{
	if( alloc == av_buffer_allocz && size >= 128*1024 && size <= 4*1024*1024 )
		alloc = allocatePlane;
	return __real_av_buffer_pool_init( size, alloc );
}
