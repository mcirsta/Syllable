/* Local playback. No UI, device or application server dependency. */
#ifdef PLAYBACK_TRACE
#include "playback_trace.h"
#include <thread>
#include <time.h>
#endif
#include <media/playback.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <new>
#include <cstring>
#include <pthread.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <syllable/sysinfo.h>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/pixdesc.h>
#include <libavformat/avformat.h>
}

using namespace os;

PlaybackFrame::PlaybackFrame() : frame( av_frame_alloc() ) {}
PlaybackFrame::~PlaybackFrame() { av_frame_free( &frame ); }
void PlaybackFrame::Release() { if( frame ) av_frame_unref( frame ); }

static PlaybackFrame::Format audioFormat( int format )
{
	switch( format )
	{
		case AV_SAMPLE_FMT_U8: return PlaybackFrame::Unsigned8;
		case AV_SAMPLE_FMT_S16: return PlaybackFrame::Signed16;
		case AV_SAMPLE_FMT_S16P: return PlaybackFrame::Signed16Planar;
		case AV_SAMPLE_FMT_S32: return PlaybackFrame::Signed32;
		case AV_SAMPLE_FMT_S32P: return PlaybackFrame::Signed32Planar;
		case AV_SAMPLE_FMT_FLT: return PlaybackFrame::Float;
		case AV_SAMPLE_FMT_FLTP: return PlaybackFrame::FloatPlanar;
		default: return PlaybackFrame::Empty;
	}
}

static int audioPlanes( const AVFrame *f )
{
	return av_sample_fmt_is_planar( AVSampleFormat( f->format ) ) ? f->ch_layout.nb_channels : 1;
}

static int audioStride( const AVFrame *f )
{
	return av_get_bytes_per_sample( AVSampleFormat( f->format ) ) * f->ch_layout.nb_channels / audioPlanes( f );
}

PlaybackFrame::Format PlaybackFrame::GetFormat() const
{
	if( !frame || !frame->data[0] )
		return Empty;
	if( frame->nb_samples )
		return audioFormat( frame->format );
	return frame->format == AV_PIX_FMT_YUV420P10LE ? YUV420P10 : YUV420P;
}

const uint8_t *PlaybackFrame::Plane( int index ) const
{
	if( index < 0 || !frame || !frame->data[0] )
		return nullptr;
	if( frame->nb_samples )
		return index < audioPlanes( frame ) ? frame->extended_data[index] : nullptr;
	return index < 3 ? frame->data[index] : nullptr;
}

int PlaybackFrame::Stride( int index ) const
{
	if( !Plane( index ) )
		return 0;
	return frame->nb_samples ? audioStride( frame ) : frame->linesize[index];
}

VideoPicture PlaybackFrame::Picture() const
{
	VideoPicture out;
	if( GetFormat() != YUV420P && GetFormat() != YUV420P10 )
		return out;
	out.depth = GetFormat() == YUV420P10 ? 10 : 8;
	out.width = Width();
	out.height = Height();
	for( int i = 0; i < 3; ++i )
	{
		out.plane[i] = Plane( i );
		out.stride[i] = Stride( i );
	}
	switch( frame->colorspace )
	{
		case AVCOL_SPC_UNSPECIFIED: break;
		case AVCOL_SPC_BT709: out.matrix = VideoPicture::BT709; break;
		case AVCOL_SPC_BT470BG:
		case AVCOL_SPC_SMPTE170M: out.matrix = VideoPicture::BT601; break;
		default: out.matrix = VideoPicture::Unsupported; break;
	}
	if( frame->color_trc == AVCOL_TRC_SMPTE2084 || frame->color_trc == AVCOL_TRC_ARIB_STD_B67 )
		out.matrix = VideoPicture::Unsupported;
	out.fullRange = frame->color_range == AVCOL_RANGE_JPEG || frame->format == AV_PIX_FMT_YUVJ420P;
	AVRational aspect = frame->sample_aspect_ratio;
	if( aspect.num > 0 && aspect.den > 0 )
	{
		out.aspectNum = aspect.num;
		out.aspectDen = aspect.den;
	}
	if( frame->chroma_location != AVCHROMA_LOC_UNSPECIFIED )
		av_chroma_location_enum_to_pos( &out.chromaX, &out.chromaY, frame->chroma_location );
	return out;
}

int PlaybackFrame::Width() const { return frame ? frame->width : 0; }
int PlaybackFrame::Height() const { return frame ? frame->height : 0; }
int PlaybackFrame::Channels() const { return frame ? frame->ch_layout.nb_channels : 0; }
int PlaybackFrame::SampleRate() const { return frame ? frame->sample_rate : 0; }
int PlaybackFrame::Samples() const { return frame ? frame->nb_samples : 0; }
int64_t PlaybackFrame::TimeUs() const { return frame ? frame->pts : INT64_MIN; }
int64_t PlaybackFrame::DurationUs() const { return frame ? frame->duration : 0; }

namespace
{
struct Track
{
	AVCodecContext *codec = nullptr;
	int index = -1;
	int64_t nextTime = 0;
	~Track() { avcodec_free_context( &codec ); }

	int badPackets = 0;
	int64_t correction = 0;
	bool started = false;

	int Open( AVFormatContext *file, int stream, int threads, bool defer = false )
	{
		if( stream < 0 )
			return stream == -1 ? 0 : stream;
		index = stream;
		auto decoder = avcodec_find_decoder( file->streams[index]->codecpar->codec_id );
		codec = avcodec_alloc_context3( decoder );
		if( !codec )
			return AVERROR( ENOMEM );
		AVStream *st = file->streams[index];
		int status = avcodec_parameters_to_context( codec, st->codecpar );
		if( status < 0 )
			return status;
		codec->pkt_timebase = st->time_base;
#ifdef PLAYBACK_TRACE
		if( codec->codec_type == AVMEDIA_TYPE_VIDEO )
		{
			if( const char *n = getenv( "PACE_THREADS" ) )
				threads = std::clamp( atoi( n ), 1, 4 );
			trace::stats.threads = threads;
			codec->get_buffer2 = []( AVCodecContext *ctx, AVFrame *frame, int flags ) {
				auto &span = trace::stats.buffers[trace::resumed.load()];
				trace::Stamp begin;
				int rc = avcodec_default_get_buffer2( ctx, frame, flags );
				span.finish( begin );
				trace::stats.codecNice = getpriority( PRIO_PROCESS, 0 );
				return rc;
			};
		}
#endif
		codec->thread_count = threads;
		return defer ? 0 : avcodec_open2( codec, decoder, nullptr );
	}
};
}

struct Playback::Session
{
	AVFormatContext *file = nullptr;
	Track video, audio;
	MediaInfo info;
	AVPacket *packet = nullptr;
	AVFrame *decoded = nullptr;
	static constexpr int maximum = 6;
	int capacity = maximum, peak = 0;
	AVFrame *queue[maximum] = {};
	int head = 0, count = 0, result = 0;
	int opening = 0;
	int64_t origin = 0, target = 0;
	pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
	pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
	pthread_t worker;
	std::atomic<bool> stop { false };
	const std::atomic<bool> *cancel = nullptr;
	bool interrupted() const { return stop || ( cancel && cancel->load() ); }
	Tracks tracks = Both;
	bool running = false, finished = false, hasAudio = false;
	bool needKey = false;
	int audioSync = 0;
	// One publication per picture. Normal, non-reference discard or
	// a nonnegative audio clock in milliseconds for indexed recovery.
	static constexpr int normal = -2, late = -1;
	std::atomic<int> policy{ normal };
	int64_t resumeDts = AV_NOPTS_VALUE, videoEnd = -1;
	int lastJumpMs = -1000;
	std::atomic<int> damaged{ 0 };

	~Session()
	{
		Stop();
		for( auto &slot : queue )
			av_frame_free( &slot );
		av_frame_free( &decoded );
		av_packet_free( &packet );
		avformat_close_input( &file );
		pthread_cond_destroy( &changed );
		pthread_mutex_destroy( &lock );
	}

	/* MP4 and Matroska often supply complete decoder configuration.
	 * Probing those streams can decode the first GOP a second time. */
	bool NeedsProbe() const
	{
		if( !file->nb_streams || ( file->ctx_flags & AVFMTCTX_NOHEADER ) )
			return true;
		for( unsigned i = 0; i < file->nb_streams; ++i )
		{
			const AVCodecParameters *p = file->streams[i]->codecpar;
			if( p->codec_type == AVMEDIA_TYPE_VIDEO && ( !p->width || !p->height ||
			    ( ( p->codec_id == AV_CODEC_ID_H264 || p->codec_id == AV_CODEC_ID_HEVC ) && !p->extradata_size ) ) )
				return true;
			if( p->codec_type == AVMEDIA_TYPE_AUDIO && ( !p->sample_rate || !p->ch_layout.nb_channels ||
			    ( p->codec_id == AV_CODEC_ID_AAC && !p->extradata_size ) ) )
				return true;
		}
		return false;
	}

	static std::string tag( AVDictionary *tags, const char *name )
	{
		auto entry = av_dict_get( tags, name, nullptr, 0 );
		if( !entry )
			return {};
		size_t length = strnlen( entry->value, 512 );
		// Avoid splitting a multibyte character at the menu label limit.
		while( length && ( entry->value[length] & 0xc0 ) == 0x80 )
			--length;
		std::string text( entry->value, length );
		for( char &c : text )
			if( static_cast<unsigned char>( c ) < 32 || c == 127 )
				c = ' ';
		return text;
	}

	// Use FFmpeg's ranking when playable. The menu and both readers
	// must agree on attached pictures and unsupported channel layouts.
	int choose( AVMediaType type, int requested ) const
	{
		if( requested < -1 )
			return -EINVAL;
		int best = requested < 0 ? av_find_best_stream( file, type, -1, -1, nullptr, 0 ) : requested;
		int fallback = -1;
		for( auto &t : info.tracks )
		{
			if( t.video != ( type == AVMEDIA_TYPE_VIDEO ) )
				continue;
			if( t.index == best && ( t.supported || requested >= 0 ) )
				return t.supported ? t.index : -ENOTSUP;
			if( t.supported && ( fallback < 0 || ( file->streams[t.index]->disposition & AV_DISPOSITION_DEFAULT ) ) )
				fallback = t.index;
		}
		return requested < 0 ? fallback : -EINVAL;
	}

	void describe()
	{
		info.container = file->iformat->long_name ? file->iformat->long_name : file->iformat->name;
		info.durationUs = file->duration == AV_NOPTS_VALUE ? -1 : file->duration;
		info.title = tag( file->metadata, "title" );
		info.artist = tag( file->metadata, "artist" );
		for( unsigned i = 0; i < file->nb_streams; ++i )
		{
			auto stream = file->streams[i];
			auto p = stream->codecpar;
			if( p->codec_type != AVMEDIA_TYPE_AUDIO && p->codec_type != AVMEDIA_TYPE_VIDEO )
				continue;
			MediaTrack t;
			t.index = i;
			t.video = p->codec_type == AVMEDIA_TYPE_VIDEO;
			t.codec = avcodec_get_name( p->codec_id );
			t.supported = avcodec_find_decoder( p->codec_id ) && !( stream->disposition & AV_DISPOSITION_ATTACHED_PIC );
			t.language = tag( stream->metadata, "language" );
			t.title = tag( stream->metadata, "title" );
			t.width = p->width;
			t.height = p->height;
			t.channels = p->ch_layout.nb_channels;
			t.rate = p->sample_rate;
			if( t.video )
			{
				if( p->format != AV_PIX_FMT_NONE && p->format != AV_PIX_FMT_YUV420P &&
				    p->format != AV_PIX_FMT_YUVJ420P && p->format != AV_PIX_FMT_YUV420P10LE )
					t.supported = false;
				auto fps = av_guess_frame_rate( file, stream, nullptr );
				if( fps.den )
					t.fps = av_q2d( fps );
			}
			else if( t.channels > 2 )
				t.supported = false;
			info.tracks.push_back( std::move( t ) );
		}
	}

	int Open( const char *path, int threads, Tracks tracks, int videoIndex, int audioIndex )
	{
		if( interrupted() )
			return -ECANCELED;
		struct stat st;
		if( stat( path, &st ) < 0 )
			return -errno;
		if( !S_ISREG( st.st_mode ) )
			return -EINVAL;
		this->tracks = tracks;
		file = avformat_alloc_context();
		if( !file )
			return AVERROR( ENOMEM );
		file->interrupt_callback = { []( void *p ) -> int { return static_cast<Session *>( p )->interrupted(); }, this };
		int status = avformat_open_input( &file, path, nullptr, nullptr );
		if( status < 0 )
			return status;
		if( NeedsProbe() )
		{
			status = avformat_find_stream_info( file, nullptr );
			if( status < 0 )
				return status;
		}
		if( file->start_time != AV_NOPTS_VALUE )
			origin = file->start_time;
		if( file->duration == AV_NOPTS_VALUE )
		{
			for( unsigned i = 0; i < file->nb_streams; ++i )
			{
				AVStream *st = file->streams[i];
				if( st->duration > 0 )
					file->duration = std::max( file->duration, av_rescale_q( st->duration, st->time_base, AV_TIME_BASE_Q ) );
			}
		}
		if( interrupted() )
			return -ECANCELED;
		if( !threads )
		{
			system_info info;
			threads = get_system_info( &info ) == 0 ? std::clamp( info.nCPUCount, 1, 4 ) : 1;
		}
		describe();
		int audioStream = choose( AVMEDIA_TYPE_AUDIO, tracks == VideoOnly ? -1 : audioIndex );
		if( audioStream < -1 )
			return audioStream;
		hasAudio = audioStream >= 0;
		// FFmpeg creates its helpers in avcodec_open2. Open split video on
		// its own worker so they inherit its priority, never the UI's.
		bool defer = tracks == VideoOnly || tracks == Presentation;
		if( tracks != AudioOnly )
			status = video.Open( file, choose( AVMEDIA_TYPE_VIDEO, videoIndex ), threads, defer );
		if( status >= 0 && ( tracks == Both || tracks == AudioOnly ) )
			status = audio.Open( file, audioStream, 1 );
		if( status < 0 )
			return status;
		// A container duration can include another, longer track. Use a
		// complete sample table with a known start and end for this one.
		if( video.codec && !strncmp( file->iformat->name, "mov,", 4 ) )
		{
			auto st = file->streams[video.index];
			if( st->duration > 0 && st->start_time != AV_NOPTS_VALUE && st->nb_frames > 0 &&
			    avformat_index_get_entries_count( st ) == st->nb_frames )
				videoEnd = av_sat_sub64( av_rescale_q( av_sat_add64( st->start_time, st->duration ),
				                            st->time_base, AV_TIME_BASE_Q ), origin );
		}
		info.video = video.index;
		info.audio = audio.index;
		if( tracks == Presentation )
		{
			this->tracks = VideoOnly;
			info.audio = audioStream;
			if( !video.codec && hasAudio )
				return 0;
		}
		if( !video.codec && !audio.codec )
			return AVERROR_DECODER_NOT_FOUND;
		/* Local split readers can let the demuxer skip the other
		 * track without ever waiting on the other decoder. */
		for( unsigned i = 0; i < file->nb_streams; ++i )
			if( int( i ) != video.index && int( i ) != audio.index )
				file->streams[i]->discard = AVDISCARD_ALL;
		packet = av_packet_alloc();
		decoded = av_frame_alloc();
		if( !packet || !decoded )
			return AVERROR( ENOMEM );
		for( int i = 0; i < capacity; ++i )
			if( !( queue[i] = av_frame_alloc() ) )
				return AVERROR( ENOMEM );
		return Start( defer && video.codec );
	}

	int Start( bool openVideo = false )
	{
		if( interrupted() )
			return -ECANCELED;
		finished = false;
		stop = false;
		result = 0;
		opening = openVideo;
		int error = pthread_create( &worker, nullptr, []( void *p ) -> void * {
			Session *s = static_cast<Session *>( p );
			if( s->tracks == AudioOnly )
				setpriority( PRIO_PROCESS, 0, -10 );
			else if( s->tracks == VideoOnly )
				setpriority( PRIO_PROCESS, 0, 5 );
#ifdef PLAYBACK_TRACE
			( s->tracks == AudioOnly ? trace::stats.audioNice : trace::stats.workerNice ) =
				getpriority( PRIO_PROCESS, 0 );
#endif
			if( s->opening )
			{
				int rc = avcodec_open2( s->video.codec, nullptr, nullptr );
				pthread_mutex_lock( &s->lock );
				s->opening = rc;
				pthread_cond_signal( &s->changed );
				pthread_mutex_unlock( &s->lock );
				if( rc < 0 )
					return nullptr;
			}
			int status = s->Decode();
			pthread_mutex_lock( &s->lock );
			s->result = status;
			s->finished = true;
			pthread_cond_signal( &s->changed );
			pthread_mutex_unlock( &s->lock );
			return nullptr;
		}, this );
		running = error == 0;
		if( !running || !openVideo )
			return -error;
		// Preserve synchronous Open errors. Seeks reuse the open codec.
		pthread_mutex_lock( &lock );
		while( opening > 0 )
			pthread_cond_wait( &changed, &lock );
		int status = opening;
		pthread_mutex_unlock( &lock );
		return status;
	}

	void Stop()
	{
		if( !running )
			return;
		pthread_mutex_lock( &lock );
		stop = true;
		pthread_cond_signal( &changed );
		pthread_mutex_unlock( &lock );
		pthread_join( worker, nullptr );
		running = false;
	}

	int Seek( int64_t us )
	{
		Stop();
		for( int i = 0; i < capacity; ++i )
			av_frame_unref( queue[i] );
		count = head = 0;
		av_frame_unref( decoded );
		stop = false;
		// Decode preroll for overlapping transforms and the MP3 bit reservoir.
		int64_t preroll = 0;
		if( audio.codec && ( audio.codec->codec_id == AV_CODEC_ID_MP3 ||
		    audio.codec->codec_id == AV_CODEC_ID_OPUS || audio.codec->codec_id == AV_CODEC_ID_VORBIS ) )
			preroll = std::min<int64_t>( us, 150000 );
		// MPEG PS and TS seek to PES packets, which may be mid-GOP.
		// Decode from an earlier packet and trim to the requested point.
		needKey = file->iformat->flags & AVFMT_TS_DISCONT;
		audioSync = needKey && audio.codec && ( audio.codec->codec_id == AV_CODEC_ID_MP2 ||
		                                       audio.codec->codec_id == AV_CODEC_ID_MP3 ) ? 8 : 0;
		if( needKey )
			preroll = std::min<int64_t>( us, 2000000 );
		int64_t position = av_sat_add64( us-preroll, origin );
		int status = avformat_seek_file( file, -1, INT64_MIN, position, position, 0 );
		if( status < 0 )
			return status;
		for( Track *track : { &video, &audio } )
		{
			if( track->codec )
				avcodec_flush_buffers( track->codec );
			track->nextTime = us-preroll;
			track->started = false;
			track->badPackets = 0;
			track->correction = 0;
		}
		target = us;
		policy = normal;
		resumeDts = AV_NOPTS_VALUE;
		lastJumpMs = -1000;
		return Start();
	}

	int Next( AVFrame *out )
	{
		pthread_mutex_lock( &lock );
		while( !count && !finished && !interrupted() )
			pthread_cond_wait( &changed, &lock );
		int status = interrupted() ? -ECANCELED : result;
		if( count && status != -ECANCELED )
		{
			av_frame_move_ref( out, queue[head] );
			head = ( head + 1 ) % capacity;
			--count;
			pthread_cond_signal( &changed );
			status = 1;
		}
		pthread_mutex_unlock( &lock );
		return status;
	}

	int Publish( Track &track )
	{
		bool sound = &track == &audio;
		if( sound ? ( audioFormat( decoded->format ) == PlaybackFrame::Empty || decoded->sample_rate <= 0 ||
		              decoded->ch_layout.nb_channels < 1 || decoded->ch_layout.nb_channels > 2 ) :
		    ( decoded->format != AV_PIX_FMT_YUV420P && decoded->format != AV_PIX_FMT_YUVJ420P &&
		      decoded->format != AV_PIX_FMT_YUV420P10LE ) )
			return AVERROR( ENOTSUP );
		if( !sound )
			decoded->sample_aspect_ratio = av_guess_sample_aspect_ratio( file, file->streams[track.index], decoded );
		AVRational base = file->streams[track.index]->time_base;
		int64_t pts = decoded->best_effort_timestamp;
		decoded->pts = pts == AV_NOPTS_VALUE ? track.nextTime :
			av_sat_sub64( av_rescale_q( pts, base, AV_TIME_BASE_Q ), origin );
		if( pts != AV_NOPTS_VALUE && ( file->iformat->flags & AVFMT_TS_DISCONT ) )
		{
			// Retain ordinary gaps for the audio silence filler. A restarted
			// transport clock or a jump beyond its limit starts a new span.
			decoded->pts = av_sat_add64( decoded->pts, track.correction );
			int64_t delta = av_sat_sub64( decoded->pts, track.nextTime );
			if( track.started && ( delta < -1000000 || delta > 60000000 ) )
			{
				track.correction = av_sat_sub64( track.correction, delta );
				decoded->pts = track.nextTime;
			}
		}
		track.started = true;
		decoded->duration = sound ? av_rescale( decoded->nb_samples, AV_TIME_BASE, decoded->sample_rate ) :
			av_rescale_q( decoded->duration, base, AV_TIME_BASE_Q );
		if( decoded->duration <= 0 && !sound )
		{
			AVRational rate = av_guess_frame_rate( file, file->streams[track.index], decoded );
			if( rate.num > 0 && rate.den > 0 )
				decoded->duration = av_rescale( rate.den, AV_TIME_BASE, rate.num );
		}
		track.nextTime = av_sat_add64( decoded->pts, decoded->duration );
		if( decoded->pts < target )
		{
			if( !sound || track.nextTime <= target )
				return 0;
			/* Retain the tail of the audio frame that straddles the seek.
			 * Move only the plane views. AVBufferRefs own the allocation. */
			int skip = av_rescale( target - decoded->pts, decoded->sample_rate, AV_TIME_BASE );
			if( skip >= decoded->nb_samples )
				return 0;
			for( int ch = 0; ch < audioPlanes( decoded ); ++ch )
			{
				decoded->extended_data[ch] += skip * audioStride( decoded );
				if( ch < AV_NUM_DATA_POINTERS )
					decoded->data[ch] = decoded->extended_data[ch];
			}
			decoded->nb_samples -= skip;
			decoded->pts = target;
			decoded->duration = track.nextTime - target;
		}
		pthread_mutex_lock( &lock );
		while( count == capacity && !interrupted() )
			pthread_cond_wait( &changed, &lock );
		if( !interrupted() )
		{
			av_frame_move_ref( queue[( head + count ) % capacity], decoded );
			peak = std::max( peak, ++count );
			pthread_cond_signal( &changed );
		}
		pthread_mutex_unlock( &lock );
		return 0;
	}

	/* Drain all available output before the next send. A null packet
	 * at EOF releases delayed frames, including reordered H.264 video. */
	int Feed( Track &track, AVPacket *input )
	{
#ifdef PLAYBACK_TRACE
		auto &timing = &track == &video ? trace::stats.video : trace::stats.audio;
		auto &span = trace::stats.submit[trace::resumed.load()];
		trace::Stamp begin;
		auto start = trace::now();
#endif
		int status = avcodec_send_packet( track.codec, input );
#ifdef PLAYBACK_TRACE
		timing.send.add( trace::now()-start );
		if( &track == &video )
			span.finish( begin );
#endif
		if( status < 0 )
			return status;
		while( !interrupted() )
		{
#ifdef PLAYBACK_TRACE
			start = trace::now();
#endif
			status = avcodec_receive_frame( track.codec, decoded );
#ifdef PLAYBACK_TRACE
			timing.receive.add( trace::now()-start );
			if( !status )
			{
				++timing.frames;
				if( &track == &video && trace::drained.load() )
					++trace::stats.postDrain;
			}
#endif
			if( status == AVERROR( EAGAIN ) || status == AVERROR_EOF )
				return 0;
			if( status < 0 )
				return status;
			status = Publish( track );
			av_frame_unref( decoded );
			if( status < 0 )
				return status;
		}
		return 0;
	}

	// Recover only from isolated data errors in an established stream.
	// An unresolved damaged tail, I/O errors and failed opens stay fatal.
	int packetResult( Track &track, int status )
	{
		if( status == AVERROR_INVALIDDATA || ( status >= 0 && ( packet->flags & AV_PKT_FLAG_CORRUPT ) ) )
		{
			if( !track.started || ++track.badPackets > 8 )
				return AVERROR_INVALIDDATA;
			++damaged;
			return 0;
		}
		track.badPackets = 0;
		return status;
	}

	// Stay on the video reader and scan packets, never seek the audio
	// clock or restart a worker. Only abandon references if an indexed
	// random access point is close to the clock and saves real work.
	bool bypass( int ms )
	{
		if( resumeDts == AV_NOPTS_VALUE )
		{
			if( ms-lastJumpMs < 500 || videoEnd <= 0 ||
			    packet->dts == AV_NOPTS_VALUE || video.badPackets )
				return false;
			auto st = file->streams[video.index];
			auto at = av_sat_add64( origin, int64_t( ms )*1000 );
			// A future keyframe would extend a short freeze even when
			// the CPU could catch up from the preceding keyframe.
			auto key = avformat_index_get_entry_from_timestamp( st,
				av_rescale_q( at, AV_TIME_BASE_Q, st->time_base ), AVSEEK_FLAG_BACKWARD );
			if( !key || !( key->flags & AVINDEX_KEYFRAME ) || ( key->flags & AVINDEX_DISCARD_FRAME ) ||
			    av_sat_sub64( at, av_rescale_q( key->timestamp, st->time_base, AV_TIME_BASE_Q ) ) > 1000000 ||
			    av_rescale_q( av_sat_sub64( key->timestamp, packet->dts ), st->time_base, AV_TIME_BASE_Q ) < 250000 )
				return false;
			resumeDts = key->timestamp;
			lastJumpMs = ms;
		}
		if( packet->dts < resumeDts || !( packet->flags & AV_PKT_FLAG_KEY ) )
		{
#ifdef PLAYBACK_TRACE
			++trace::stats.bypassed;
#endif
			return true;
		}
		avcodec_flush_buffers( video.codec );
		resumeDts = AV_NOPTS_VALUE;
#ifdef PLAYBACK_TRACE
		++trace::stats.jumps;
#endif
		return false;
	}

	int Decode()
	{
		while( !interrupted() )
		{
#ifdef PLAYBACK_TRACE
			auto &timing = tracks == AudioOnly ? trace::stats.audio : trace::stats.video;
			trace::reads = &timing.read;
			auto start = trace::now();
#endif
			int status = av_read_frame( file, packet );
#ifdef PLAYBACK_TRACE
			trace::reads = nullptr;
			timing.demux.add( trace::now()-start );
#endif
			if( status == AVERROR_EOF )
			{
				if( file->pb && file->pb->error < 0 && file->pb->error != AVERROR_EOF )
					return file->pb->error;
				if( video.badPackets || audio.badPackets || resumeDts != AV_NOPTS_VALUE )
					return AVERROR_INVALIDDATA;
				for( Track *track : { &video, &audio } )
					if( track->codec && ( status = Feed( *track, nullptr ) ) < 0 )
						return status;
				return 0;
			}
			if( status < 0 )
				return status;
			if( packet->stream_index == video.index )
			{
				// A PES boundary can precede the next sequence header.
				if( needKey && !( packet->flags & AV_PKT_FLAG_KEY ) )
				{
					av_packet_unref( packet );
					continue;
				}
				needKey = false;
				if( tracks == VideoOnly )
				{
					int mode = policy.load( std::memory_order_relaxed );
					bool skipping = resumeDts != AV_NOPTS_VALUE;
					if( skipping && ( packet->flags & AV_PKT_FLAG_CORRUPT ) )
					{
						av_packet_unref( packet );
						return AVERROR_INVALIDDATA;
					}
					if( ( skipping || mode >= 0 ) && !( packet->flags & AV_PKT_FLAG_CORRUPT ) && bypass( mode ) )
					{
						av_packet_unref( packet );
						continue;
					}
					video.codec->skip_frame = mode == normal ? AVDISCARD_DEFAULT : AVDISCARD_NONREF;
				}
#ifdef PLAYBACK_TRACE
				if( timing.send.count == 30 && getenv( "PACE_STALL" ) )
				{
					trace::stats.stall = trace::now();
					std::this_thread::sleep_for( std::chrono::milliseconds( 1700 ) );
				}
				if( video.codec->skip_frame == AVDISCARD_NONREF )
					++timing.late;
#endif
				status = packetResult( video, Feed( video, packet ) );
			}
			else if( packet->stream_index == audio.index )
			{
				status = Feed( audio, packet );
				// PES can start partway through a frame. Let the MPEG
				// audio parser resynchronize, but only at seek startup.
				if( audioSync && status == AVERROR_INVALIDDATA )
				{
					--audioSync;
					status = 0;
				}
				else
				{
					audioSync = 0;
					status = packetResult( audio, status );
				}
			}
			av_packet_unref( packet );
			if( status < 0 )
				return status;
		}
		return 0;
	}
};

Playback::Playback() = default;
Playback::~Playback() { Close(); }
void Playback::Close()
{
	delete session;
	session = nullptr;
}

#ifdef PLAYBACK_TRACE
// Test whether more decoded pictures at resume justify delaying playback.
int Playback::PrimeVideo()
{
	auto &s = *session;
	timespec until;
	clock_gettime( CLOCK_REALTIME, &until );
	until.tv_nsec += 80000000;
	if( until.tv_nsec >= 1000000000 )
	{
		until.tv_nsec -= 1000000000;
		++until.tv_sec;
	}
	pthread_mutex_lock( &s.lock );
	while( s.count < std::min( 2, s.capacity ) && !s.finished && !s.interrupted() )
		if( pthread_cond_timedwait( &s.changed, &s.lock, &until ) )
			break;
	int queued = s.count;
	pthread_mutex_unlock( &s.lock );
	return queued;
}
#endif

Playback::Buffer Playback::Queued() const
{
	if( !session )
		return {};
	pthread_mutex_lock( &session->lock );
	Buffer result{ session->capacity, session->count, session->peak, session->damaged.load() };
	pthread_mutex_unlock( &session->lock );
	return result;
}

int Playback::Open( const char *path, int threads, Tracks tracks, int videoIndex, int audioIndex, int queueDepth,
                    const std::atomic<bool> *cancel )
{
	Close();
	if( !path || !*path || threads < 0 || threads > 16 || queueDepth < 0 || queueDepth > Session::maximum )
		return AVERROR( EINVAL );
	session = new( std::nothrow ) Session;
	if( !session )
		return AVERROR( ENOMEM );
	session->cancel = cancel;
	// Split video has its own consumer. Keep more headroom for small PCM
	// blocks and for consumers interleaving audio and video on one queue.
	session->capacity = queueDepth ? queueDepth :
		( tracks == VideoOnly || tracks == Presentation ? 3 : Session::maximum );
	int status;
	try { status = session->Open( path, threads, tracks, videoIndex, audioIndex ); }
	catch( const std::bad_alloc & ) { status = -ENOMEM; }
	if( status < 0 )
		Close();
	return status;
}

const MediaInfo &Playback::Info() const
{
	static const MediaInfo empty;
	return session ? session->info : empty;
}

bool Playback::HasAudio() const { return session && session->hasAudio; }

int64_t Playback::DurationUs() const
{
	return session && session->file->duration != AV_NOPTS_VALUE ? session->file->duration : -1;
}

int Playback::Next( PlaybackFrame &out )
{
	out.Release();
	if( !session || !session->running )
		return AVERROR( EINVAL );
	return out.frame ? session->Next( out.frame ) : AVERROR( ENOMEM );
}

int Playback::Seek( int64_t us )
{
	if( !session || !session->running || us < 0 || ( DurationUs() >= 0 && us > DurationUs() ) )
		return AVERROR( EINVAL );
	return session->Seek( us );
}

void Playback::CatchUp( bool late, int64_t clockUs )
{
	if( session )
	{
		int mode = !late ? Session::normal : clockUs >= 0 && clockUs <= 86400000000LL ?
		           int( clockUs/1000 ) : Session::late;
		session->policy.store( mode, std::memory_order_relaxed );
	}
}

int64_t Playback::VideoEndUs() const
{
	return session ? session->videoEnd : -1;
}
