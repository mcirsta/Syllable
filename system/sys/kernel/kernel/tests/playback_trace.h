// Manual pacetrace only. Each metric has one writer. Report after Close
// joins the view and both decoders. No logging on the frame path.
#pragma once
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <sys/resource.h>
#include <syllable/sysinfo.h>
#include <atomic>

namespace trace
{
inline int64_t now()
{
	using namespace std::chrono;
	return duration_cast<microseconds>( steady_clock::now().time_since_epoch() ).count();
}

struct Metric
{
	int count = 0;
	int64_t total = 0, peak = 0, at = 0;
	void add( int64_t elapsed )
	{
		++count;
		total += elapsed;
		if( elapsed > peak )
		{
			peak = elapsed;
			at = now();
		}
	}
	void print( const char *name, int64_t start ) const
	{
		printf( " %s=%d/%.1f/%.1f@%.1f", name, count, total/1e3, peak/1e3, at ? (at-start)/1e3 : 0. );
	}
};

// Separate decoder-side startup from steady playback. Wall time includes
// waits on other threads. Fault deltas cover the whole guest, not one task.
inline std::atomic<bool> resumed;
inline std::atomic<int64_t> drained;
struct Stamp
{
	int64_t time = now();
	rusage usage{};
	unsigned faults;
	Stamp()
	{
		getrusage( RUSAGE_THREAD, &usage );
		system_info info;
		get_system_info( &info );
		faults = info.nPageFaults;
	}
	int64_t cpu() const
	{
		return ( usage.ru_utime.tv_sec+usage.ru_stime.tv_sec )*1000000LL
		       + usage.ru_utime.tv_usec+usage.ru_stime.tv_usec;
	}
};

struct Span
{
	Metric wall;
	int64_t cpu = 0;
	unsigned faults = 0, sleeps = 0;
	void finish( const Stamp &begin )
	{
		Stamp end;
		auto elapsed = end.time-begin.time;
		if( elapsed > wall.peak )
		{
			cpu = end.cpu()-begin.cpu();
			faults = end.faults-begin.faults;
			sleeps = end.usage.ru_nvcsw-begin.usage.ru_nvcsw;
		}
		wall.add( elapsed );
	}
	void print( const char *name, int64_t start ) const
	{
		wall.print( name, start );
		printf( "/%.1f/%u/%u", cpu/1e3, faults, sleeps );
	}
};

struct Decoder
{
	Metric demux, read, send, receive;
	int late = 0, frames = 0;
	void report( const char *name, int64_t start ) const
	{
		printf( "decoder %s frames=%d nonref_policy_packets=%d", name, frames, late );
		demux.print( "demux", start );
		read.print( "read", start );
		send.print( "send", start );
		receive.print( "receive", start );
		puts( "" );
	}
};

struct Stats
{
	Decoder video, audio;
	// FFmpeg serializes video get_buffer2 callbacks. The other fields
	// belong to the packet worker, feeder and view respectively.
	Span buffers[2], submit[2], writes;
	Metric audioNext, pushGap, waits[2];
	int workerNice = 0, codecNice = 0, feederNice = 0, audioNice = 0;
	int threads = 0, partial = 0;
	int jumps = 0, bypassed = 0, postDrain = 0;
	int64_t stall = 0, completed = 0;
	int64_t lastPush = 0;
	Metric next, conversion, lateDecode, latePaint, wake, ahead, behind;
	// First video picture only. View worker writes, test reads after Close.
	int64_t worker = 0, opened = 0, session = 0, decoded = 0;
	int64_t allocating = 0, raster = 0, converted = 0;
	int64_t start = 0, audioStart = 0, second = -1000;
	int64_t prime = 0;
	int primed = -1;
	void report() const
	{
		printf( "latency start_us=%lld threads=%d nice=%d,%d,%d,%d partial=%d", (long long)start, threads, workerNice,
		        codecNice, audioNice, feederNice, partial );
		for( int i = 0; i < 2; ++i )
		{
			buffers[i].print( i ? "buffer" : "initial_buffer", start );
			submit[i].print( i ? "submit" : "initial_submit", start );
			waits[i].print( i ? "wait" : "initial_wait", start );
		}
		writes.print( "writes", start );
		pushGap.print( "push_gap", start );
		audioNext.print( "audio_wait", start );
		puts( "" );
		auto end = drained.load();
		printf( "backlog stall=%d jumps=%d bypassed=%d decoded_after=%d audio_end_ms=%.1f finish_ms=%.1f tail_ms=%.1f\n",
		        stall != 0, jumps, bypassed, postDrain, end ? (end-start)/1e3 : -1.,
		        (completed-start)/1e3, end ? (completed-end)/1e3 : -1. );
		video.report( "video", start );
		audio.report( "audio", start );
		printf( "delivery audio_ms=%.1f second_ms=%.1f", audioStart ? (audioStart-start)/1e3 : 0., second/1e3 );
		printf( " prime_ms=%.1f primed=%d", prime/1e3, primed );
		next.print( "next", start );
		conversion.print( "convert_all", start );
		lateDecode.print( "drop_before", start );
		latePaint.print( "drop_after", start );
		wake.print( "wake_late", start );
		ahead.print( "clock_ahead", start );
		behind.print( "clock_behind", start );
		puts( "" );
	}
};
inline Stats stats;
inline thread_local Metric *reads;
}
