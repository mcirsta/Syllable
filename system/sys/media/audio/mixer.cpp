/* One event loop, one device timeline. All mutable accounting is private
 * to the mixer. A client can change its samples, never a queue index. */
#include "protocol.h"
#include <algorithm>
#ifdef MIX_TRACE
#include <cstdio>
#include <cstdlib>
#include <sys/resource.h>
#endif
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

namespace audio
{
namespace
{
int64_t now()
{
	timespec t;
	clock_gettime( CLOCK_MONOTONIC, &t );
	return int64_t( t.tv_sec ) * 1000000 + t.tv_nsec / 1000;
}

#ifdef MIX_TRACE
// One mixer thread. Sample CPU and voluntary switches only at the
// session boundaries so the probe itself does not change the waits.
struct Work
{
	unsigned polls = 0, sockets = 0, timeouts = 0, requests = 0, pushes = 0;
	unsigned positions = 0, published = 0, writes = 0;
	rusage start{};
	static int64_t cpu( const rusage &u )
	{
		return ( u.ru_utime.tv_sec+u.ru_stime.tv_sec )*1000000LL + u.ru_utime.tv_usec+u.ru_stime.tv_usec;
	}
	void begin()
	{
		*this = {};
		if( getrusage( RUSAGE_THREAD, &start ) )
			_exit( 1 );
	}
	void report()
	{
		rusage end{};
		if( getrusage( RUSAGE_THREAD, &end ) )
			_exit( 1 );
		auto elapsed = cpu( end )-cpu( start );
		printf( "mix_work polls=%u sockets=%u timeouts=%u requests=%u pushes=%u positions=%u "
		        "published=%u writes=%u switches=%ld cpu_us=%lld cpu_per_write_us=%.2f\n",
		        polls, sockets, timeouts, requests, pushes, positions, published, writes,
		        end.ru_nvcsw-start.ru_nvcsw, (long long)elapsed, writes ? double( elapsed )/writes : 0. );
	}
} work;
#endif

struct Span
{
	uint64_t start;
	int frames;
};

struct Track
{
	uint64_t sent = 0, taken = 0, played = 0;
	Span spans[8];
	int count = 0;
	os::AudioEvents events;
	bool paused = false, active = false;

	void advance( uint64_t cursor )
	{
		while( count && cursor > spans[0].start )
		{
			auto &s = spans[0];
			int n = std::min<uint64_t>( cursor-s.start, s.frames );
			played += n;
			s.start += n;
			s.frames -= n;
			if( s.frames )
				break;
			memmove( spans, spans+1, --count * sizeof( Span ) );
		}
	}
};

struct Client
{
	int fd = -1, data = -1, status = -1, gain = 100;
	int64_t deadline = 0;
	int16_t *samples = nullptr;
	Status *clock = nullptr;
	Request request{};
	int bytes = 0, pending = 0;
	Track track{};

	void closeClient()
	{
		if( data >= 0 )
			delete_area( data );
		if( status >= 0 )
			delete_area( status );
		close( fd );
		*this = Client{};
	}
	int share()
	{
		ucred cred;
		socklen_t size = sizeof cred;
		if( getsockopt( fd, SOL_SOCKET, SO_PEERCRED, &cred, &size ) < 0 )
			return -errno;
		void *ptr = nullptr;
		data = create_area( "audio PCM", &ptr, capacity*4, AREA_READ | AREA_WRITE, AREA_NO_LOCK );
		if( data < 0 || grant_area( data, cred.pid, AREA_READ | AREA_WRITE ) < 0 )
			return -errno;
		samples = (int16_t *)ptr;
		ptr = nullptr;
		status = create_area( "audio clock", &ptr, 4096, AREA_READ | AREA_WRITE, AREA_NO_LOCK );
		if( status < 0 || grant_area( status, cred.pid, AREA_READ ) < 0 )
			return -errno;
		clock = (Status *)ptr;
		deadline = 0;
		return 0;
	}
	bool reply( int result, int period )
	{
		Reply r{ result, period, data, status };
		pending = 0;
		return send( fd, &r, sizeof r, MSG_NOSIGNAL | MSG_DONTWAIT ) == sizeof r;
	}
	void publish( const os::AudioPosition &hw )
	{
		auto &t = track;
		t.advance( hw.played );
		bool running = hw.running && t.count && t.spans[0].start <= hw.played;
		auto &e = t.events;
#ifdef MIX_TRACE
		++work.published;
#endif
		clock->publish( { t.played, hw.observedUs, uint32_t( t.sent-t.played ),
		                  e.deviceUnderruns + e.starvations + e.emptyStops, running, e } );
	}
	int available( int period ) const
	{
		if( track.paused )
			return 0;
		int n = track.sent - track.taken;
		// Prime each new stream independently. A fast producer can fill
		// all three hardware slots before a new peer gets a second turn.
		if( pending == Drain )
			return std::min( n, period );
		return n >= ( track.active ? period : 3*period ) ? period : 0;
	}
};

struct Mixer
{
	os::AudioOutput &device;
	Client clients[limit]{};
	int rate = 0, period = 512, master = 100, refill = -1;
	os::AudioPosition hw{};
#ifdef MIX_TRACE
	// Private benchmark mixer, one device session per clip. Keep console
	// writes out of the event loop until the last stream has closed.
	struct Timing
	{
		int64_t wake = 0, pushGap = 0, lastPush = 0, observed = 0;
		unsigned low = UINT32_MAX, late = 0, empty = 0, jumps = 0;
		uint64_t advance = 0;
		unsigned ready = 0, prior = 0;
		int64_t gapDelay = 0, gapAt = 0, lastAge = 0;
		int64_t pollStart = 0, requested = 0, returned = 0;
		int64_t gapBefore = -1, gapWait = -1, gapExcess = 0;
		unsigned gapStep = 0;
		int64_t lead = 0;
		struct Gap
		{
			int64_t at, interval, before, wait, excess;
			unsigned queued, step;
			bool ready;
		} gap[8]{};
		// In the registration control the PCM writer never signals POLLIN.
		bool registerOnly = getenv( "PACE_REGISTER" ) != nullptr;
		bool irq = false;
		unsigned waits = 0, signals = 0, expired = 0;
		bool early = getenv( "PACE_EARLY" ) != nullptr;
		void report( int period, int rate, unsigned gaps )
		{
			printf( "refill_irq enabled=%d waits=%u signals=%u expired=%u\n", irq, waits, signals, expired );
			printf( "refills hz=%d period=%d low=%u below_period=%u late_us=%lld "
			        "push_gap_us=%lld observe_gap_us=%lld advance=%llu leaps=%u gaps=%u empty=%u "
			        "ready_at_gap=%u last_queue=%u last_gap_us=%lld gap_at_us=%lld push_age_us=%lld nice=%d early=%d "
			        "max_lead_us=%lld gap_step=%u before_poll_us=%lld poll_us=%lld excess_us=%lld\n",
			        rate, period, low == UINT32_MAX ? 0 : low, late, (long long)wake,
			        (long long)pushGap, (long long)observed, (unsigned long long)advance, jumps, gaps, empty,
			        ready, prior, (long long)gapDelay, (long long)gapAt, (long long)lastAge,
			        getpriority( PRIO_PROCESS, 0 ), early, (long long)lead, gapStep, (long long)gapBefore,
			        (long long)gapWait, (long long)gapExcess );
			for( unsigned i = 0; i < gaps && i < 8; ++i )
			{
				auto &g = gap[i];
				printf( "gap id=%u at_us=%lld interval_us=%lld queue=%u step=%u ready=%d "
				        "before_us=%lld wait_us=%lld excess_us=%lld\n",
				        i+1, (long long)g.at, (long long)g.interval, g.queued, g.step, g.ready,
				        (long long)g.before, (long long)g.wait, (long long)g.excess );
			}
			fflush( stdout );
			if( reportPipe[1] >= 0 && write( reportPipe[1], "!", 1 ) != 1 )
				_exit( 1 );
			*this = {};
		}
	} timing;
#endif

	int streams() const
	{
		int n = 0;
		for( auto &c : clients )
			n += c.clock != nullptr;
		return n;
	}
	void drop( Client &c )
	{
		c.closeClient();
		if( rate && !streams() )
		{
#ifdef MIX_TRACE
			work.report();
			timing.report( period, rate, hw.underruns );
#endif
			device.Close();
			rate = 0;
			refill = -1;
			hw = {};
		}
	}
	int command( Client &c )
	{
		auto [op, value] = c.request;
		auto &t = c.track;
		if( !c.clock )
		{
			int selected = value / deviceUnit - 1;
			value %= deviceUnit;
			if( op != Open || ( value != 512 && value != 256 && value != 128 ) )
				return -EINVAL;
			if( !rate )
			{
				int rc = device.SelectDevice( selected );
				if( rc < 0 )
					return rc;
				rc = device.SetPeriod( value );
				if( rc < 0 || ( rc = device.Open( 48000 ) ) < 0 )
					return rc;
				rate = rc;
				period = device.Period();
				refill = device.RefillDescriptor();
#ifdef MIX_TRACE
				work.begin();
				if( getenv( "PACE_TIMER" ) )
					refill = -1;
				timing.irq = refill >= 0 && !timing.registerOnly;
#endif
			}
			else if( selected >= 0 && selected != device.Device() )
				return -EBUSY;
			int rc = c.share();
			if( rc >= 0 )
				c.clock->device = device.Device();
			return rc < 0 ? rc : rate;
		}
		switch( op )
		{
			case Sync:
				break;
			case Push:
				if( value <= 0 || value > period || t.sent-t.played+value > capacity )
					return -EINVAL;
				if( t.paused )
					return -EAGAIN;
#ifdef MIX_TRACE
				if( timing.lastPush && hw.running )
					timing.pushGap = std::max( timing.pushGap, hw.observedUs-timing.lastPush );
				timing.lastPush = hw.observedUs;
#endif
				t.sent += value;
				if( t.sent-t.played > uint64_t( 5*period ) )
					c.pending = Push;
				break;
			case Pause:
				t.paused = true;
				t.active = false;
				if( t.count )
					c.pending = Pause;
				break;
			case Resume:
				t.paused = false;
				break;
			case Flush:
				t = {};
				if( streams() == 1 )
				{
					hw = {};
					return device.Flush();
				}
				break;
			case Drain:
				if( t.paused && t.sent != t.played )
					return -EAGAIN;
				t.active = false;
				if( t.sent != t.played )
				{
					++t.events.drains;
					c.pending = Drain;
				}
				break;
			case Gain:
			case Master:
				if( value < 0 || value > 100 )
					return -EINVAL;
				( op == Master ? master : c.gain ) = value;
				break;
			default:
				return -EINVAL;
		}
		return 0;
	}
	void receive( Client &c )
	{
		int n = recv( c.fd, (char *)&c.request+c.bytes, sizeof( Request )-c.bytes, MSG_DONTWAIT );
		if( n < 0 && ( errno == EAGAIN || errno == EINTR ) )
			return;
		if( n <= 0 || c.pending )
			return drop( c );
		c.bytes += n;
		if( c.bytes != sizeof( Request ) )
			return;
		c.bytes = 0;
#ifdef MIX_TRACE
		++work.requests;
		work.pushes += c.request.op == Push;
#endif
		int rc = command( c );
		if( c.clock )
			c.publish( hw );
		if( !c.pending && ( !c.reply( rc, period ) || !c.clock ) )
			drop( c );
	}
	bool update()
	{
		uint32_t old = hw.underruns;
		bool running = hw.running;
#ifdef MIX_TRACE
		auto previous = hw;
		work.positions += rate != 0;
#endif
		if( rate && device.Position( hw ) < 0 )
			return false;
#ifdef MIX_TRACE
		if( running && hw.played >= previous.played )
		{
			timing.observed = std::max( timing.observed, hw.observedUs-previous.observedUs );
			auto step = hw.played-previous.played;
			// Compare device progress with elapsed guest time between samples.
			auto lead = int64_t( step )*1000000/rate - ( hw.observedUs-previous.observedUs );
			timing.lead = std::max( timing.lead, lead );
			timing.advance = std::max( timing.advance, step );
			timing.jumps += step > unsigned( period );
			if( hw.underruns > old )
			{
				auto ready = timing.ready;
				timing.empty += !hw.running && !hw.queued;
				timing.prior = previous.queued;
				timing.gapStep = step;
				timing.gapBefore = timing.pollStart ? timing.pollStart-previous.observedUs : -1;
				timing.gapWait = timing.pollStart ? timing.requested : -1;
				timing.gapExcess = timing.pollStart ? timing.returned-timing.pollStart-timing.requested : 0;
				timing.gapAt = hw.observedUs;
				timing.lastAge = hw.observedUs-timing.lastPush;
				timing.gapDelay = hw.observedUs-previous.observedUs;
				for( const auto &c : clients )
					if( c.clock && c.available( period ) )
					{
						++timing.ready;
						break;
					}
				if( old < 8 )
					timing.gap[old] = { timing.gapAt, timing.gapDelay, timing.gapBefore,
					                    timing.gapWait, timing.gapExcess, timing.prior,
					                    timing.gapStep, timing.ready != ready };
			}
		}
		timing.pollStart = 0;
#endif
		for( auto &c : clients )
		{
			if( !c.clock )
				continue;
			auto &t = c.track;
			if( t.active && ( hw.underruns > old || ( running && !hw.running && !hw.queued ) ) )
			{
				if( hw.underruns > old )
					t.events.deviceUnderruns += hw.underruns-old;
				else
					++t.events.emptyStops;
				t.active = false;
			}
			c.publish( hw );
			if( ( c.pending == Push && t.sent-t.played <= uint64_t( 5*period ) ) ||
			    ( c.pending == Drain && t.sent == t.played ) || ( c.pending == Pause && !t.count ) )
				if( !c.reply( 0, period ) )
					drop( c );
		}
		return true;
	}
	// Normally replenish at two periods. If a peer is late, let its next
	// Push or Drain wake us before inserting silence. Keep at least one
	// period in reserve and never wait for a new or paused stream.
	int refillTarget( Client *const *map, int count ) const
	{
		bool ready = false, missing = false;
		for( int i = 1; i < count; ++i )
		{
			const auto &c = *map[i];
			if( c.available( period ) )
				ready = true;
			else if( c.track.active && !c.pending )
				missing = true;
		}
#ifdef MIX_TRACE
		if( ready && !missing && timing.early )
			return 3*period;
#endif
		return ready ? ( missing ? period : 2*period ) : 0;
	}
	bool finishing() const
	{
		for( auto &c : clients )
			if( c.track.active )
				return false;
		return true;
	}
	int mix()
	{
		int16_t out[1024];
		int32_t sums[1024];
		Client *single = nullptr;
		int inputs = 0;
		for( auto &c : clients )
			if( c.available( period ) )
			{
				++inputs;
				single = &c;
			}
		bool unity = inputs == 1 && single->gain == 100 && master == 100;
		if( !unity )
			memset( sums, 0, 2*period*sizeof( int32_t ) );
		for( auto &c : clients )
		{
			auto &t = c.track;
			int n = c.available( period );
			if( !n )
			{
				if( t.active && !c.pending )
				{
					++t.events.starvations;
					t.active = false;
				}
				continue;
			}
			if( t.count >= 8 )
				return -EIO;
			t.spans[t.count++] = { hw.played+hw.queued, n };
			int start = t.taken % capacity;
			t.taken += n;
			if( !t.active && c.pending != Drain )
				++t.events.primes;
			t.active = c.pending != Drain;
			if( unity )
			{
				int first = std::min( n, capacity-start );
				memcpy( out, c.samples+start*2, first*4 );
				memcpy( out+first*2, c.samples, ( n-first )*4 );
				memset( out+n*2, 0, ( period-n )*4 );
			}
			else
			{
				for( int i = 0; i < 2*n; ++i )
					sums[i] += c.samples[( start*2+i ) % ( 2*capacity )] * c.gain;
			}
		}
		// 16 * 32768 * 100 fits int32. Apply the master once, then clip.
		if( !unity )
			for( int i = 0; i < 2*period; ++i )
				out[i] = std::clamp( int( int64_t( sums[i] ) * master / 10000 ), -32768, 32767 );
#ifdef MIX_TRACE
		if( hw.running )
		{
			timing.low = std::min( timing.low, hw.queued );
			timing.late += hw.queued < unsigned( period );
		}
		++work.writes;
#endif
		return device.Write( out, period );
	}
};
}

int run( int listener, os::AudioOutput &device )
{
	Mixer m{ device };
	for( ;; )
	{
		pollfd fds[limit+2] = { { listener, POLLIN, 0 } };
		Client *map[limit+1];
		int count = 1;
		int64_t time = now(), delay = -1;
		for( auto &c : m.clients )
		{
			if( c.fd < 0 )
				continue;
			if( c.deadline && c.deadline <= time )
			{
				m.drop( c );
				continue;
			}
			if( c.deadline )
				delay = std::min( delay < 0 ? INT64_MAX : delay, c.deadline-time );
			map[count] = &c;
			fds[count++] = { c.fd, POLLIN, 0 };
		}
		if( count == 1 )
			delay = 10000000;
		// Wait for a socket or the next output deadline. No device timer
		// runs with empty queues, including when all streams are paused.
		int target = m.refillTarget( map, count );
		if( m.hw.queued || target )
		{
			int remaining = int( m.hw.queued ) - target;
			delay = remaining > 0 && m.hw.running ? ( int64_t( remaining )*1000000+m.rate-1 )/m.rate : 0;
			if( !target && m.hw.running )
				delay = std::min( int( m.hw.queued ), m.period )*1000000/m.rate + 1;
		}
		// The device position can already be old after publishing status
		// and replying to clients. An expired wait still needs a fresh
		// position before the refill decision.
		bool refresh = delay != 0 && m.rate;
		if( refresh && delay > 0 && m.hw.running && time > m.hw.observedUs )
			delay = std::max<int64_t>( 0, delay - ( time-m.hw.observedUs ) );
		timespec timeout{ long( delay/1000000 ), long( delay%1000000 )*1000 };
		// The driver signals at two periods. A missing peer uses the
		// lower one-period target, so arming it then would spin.
		bool watch = m.refill >= 0 && delay > 0 && m.hw.running && target == 2*m.period;
		if( watch )
			fds[count] = { m.refill, POLLOUT, 0 };
#ifdef MIX_TRACE
		if( watch && m.timing.registerOnly )
			fds[count].events = POLLIN;
		auto pollStart = now();
#endif
		int rc = ppoll( fds, count+watch, delay < 0 ? nullptr : &timeout, nullptr );
#ifdef MIX_TRACE
		++work.polls;
		work.timeouts += rc == 0;
		if( rc > 0 )
			for( int i = 1; i < count; ++i )
				work.sockets += fds[i].revents != 0;
		if( watch )
		{
			++m.timing.waits;
			m.timing.signals += rc > 0 && ( fds[count].revents & POLLOUT );
			m.timing.expired += rc == 0;
		}
		if( refresh && m.hw.running )
		{
			m.timing.pollStart = pollStart;
			m.timing.requested = delay;
			m.timing.returned = now();
			if( !rc && delay )
				m.timing.wake = std::max( m.timing.wake, m.timing.returned-pollStart-delay );
		}
#endif
		if( rc < 0 )
		{
			if( errno == EINTR )
				continue;
			return 1;
		}
		if( !rc && count == 1 )
			return 0;
		// With more than two periods queued, a socket alone cannot
		// require a refill. Keep the original sample and its deadline.
		// The next wait still rechecks on expiry or device readiness.
		if( refresh && ( !watch || !rc || fds[count].revents ) && !m.update() )
			return 1;
		// A backend with unconditional write readiness cannot provide
		// a low-water event. Fall back to the deadline for this open.
		if( watch && fds[count].revents && m.hw.running && m.hw.queued > unsigned( target ) )
			m.refill = -1;
		for( int i = 1; i < count; ++i )
			if( fds[i].revents && map[i]->fd >= 0 )
				m.receive( *map[i] );
		if( fds[0].revents & POLLIN )
		{
			int fd = accept4( listener, nullptr, nullptr, SOCK_CLOEXEC );
			if( fd >= 0 )
			{
				Client *free = nullptr;
				for( auto &c : m.clients )
					if( c.fd < 0 )
					{
						free = &c;
						break;
					}
				if( free )
				{
					free->fd = fd;
					free->deadline = now()+3000000;
				}
				else
				{
					Client extra;
					extra.fd = fd;
					extra.reply( -EBUSY, 0 );
					close( fd );
				}
			}
		}
		target = m.refillTarget( map, count );
		if( target )
		{
			if( m.hw.running && m.hw.queued > unsigned( target ) )
				continue;
			if( m.mix() < 0 )
				return 1;
			// A full period extends the sampled queue by exactly
			// this much. Never extrapolate playback or move the
			// deadline origin. Resample before another write.
			if( m.refill >= 0 && m.hw.running && m.hw.queued > unsigned( m.period ) &&
			    m.hw.queued <= unsigned( 2*m.period ) )
			{
				m.hw.queued += m.period;
				continue;
			}
		}
		else
		{
			if( !m.hw.queued || ( m.hw.running && !m.finishing() ) )
				continue;
			if( m.device.Drain() < 0 )
				return 1;
		}
		if( !m.update() )
			return 1;
	}
}
}
