#pragma once
#include <media/audio.h>
#include <syllable/areas.h>

namespace audio
{
#ifdef MIX_TRACE
// Private diagnostic mixer only. Notify the reporting process after
// flushing each clip so two writers cannot interleave serial records.
inline int reportPipe[2] = { -1, -1 };
#endif
constexpr int capacity = 4096, limit = 16;
enum Operation : int { Open = 1, Push, Pause, Resume, Flush, Drain, Gain, Master, Sync };
// Only Open uses the upper bits, leaving the hot Push message unchanged.
constexpr int deviceUnit = 1024;
struct Request { int op, value; };
struct Reply { int result, period, data, status; };

// A single writer publishes 32-bit words. Neither a torn i686 timestamp
// nor a client-supplied ring index can reach the clock or DMA engine.
struct Status
{
	int device; // immutable after Open
	static constexpr int fields = 12;
	uint32_t sequence, words[fields];
	void publish( const os::AudioPosition &p )
	{
		uint32_t value[] = { uint32_t( p.played ), uint32_t( p.played >> 32 ),
			uint32_t( p.observedUs ), uint32_t( p.observedUs >> 32 ),
			p.queued, p.underruns, p.running, p.events.deviceUnderruns, p.events.starvations,
			p.events.emptyStops, p.events.primes, p.events.drains };
		static_assert( sizeof value == sizeof words );
		auto seq = __atomic_load_n( &sequence, __ATOMIC_RELAXED );
		__atomic_store_n( &sequence, seq+1, __ATOMIC_RELAXED );
		__atomic_thread_fence( __ATOMIC_RELEASE );
		for( int i = 0; i < fields; ++i )
			__atomic_store_n( words+i, value[i], __ATOMIC_RELAXED );
		__atomic_store_n( &sequence, seq+2, __ATOMIC_RELEASE );
	}
	bool read( os::AudioPosition &p ) const
	{
		uint32_t v[fields];
		auto seq = __atomic_load_n( &sequence, __ATOMIC_ACQUIRE );
		if( seq & 1 )
			return false;
		for( int i = 0; i < fields; ++i )
			v[i] = __atomic_load_n( words+i, __ATOMIC_RELAXED );
		__atomic_thread_fence( __ATOMIC_ACQUIRE );
		if( seq != __atomic_load_n( &sequence, __ATOMIC_RELAXED ) )
			return false;
		p = { v[0] | uint64_t( v[1] ) << 32, int64_t( v[2] | uint64_t( v[3] ) << 32 ),
			v[4], v[5], bool( v[6] ), { v[7], v[8], v[9], v[10], v[11] } };
		return true;
	}
};
int run( int listener, os::AudioOutput &device );
}
