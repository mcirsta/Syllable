// Manual pacetrace only. Each metric has one writer. Report after Close
// joins the view and both decoders. No logging on the frame path.
#pragma once
#include <chrono>
#include <cstdint>
#include <cstdio>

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
	Metric next, conversion, lateDecode, latePaint, wake, ahead, behind;
	int64_t start = 0, audioStart = 0, second = -1000;
	void report() const
	{
		video.report( "video", start );
		audio.report( "audio", start );
		printf( "delivery audio_ms=%.1f second_ms=%.1f", audioStart ? (audioStart-start)/1e3 : 0., second/1e3 );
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
