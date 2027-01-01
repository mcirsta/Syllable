/* Local playback. No UI, device or application server dependency. */
#include <media/playback.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <new>
#include <cstring>
#include <pthread.h>
#include <sys/resource.h>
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

	int Open( AVFormatContext *file, AVMediaType type, int threads, int selected )
	{
		const AVCodec *decoder = nullptr;
		if( selected < -1 || ( selected >= 0 && ( unsigned( selected ) >= file->nb_streams ||
		    file->streams[selected]->codecpar->codec_type != type ) ) )
			return -EINVAL;
		int stream = av_find_best_stream( file, type, selected, -1, &decoder, 0 );
		if( selected < 0 && ( stream == AVERROR_STREAM_NOT_FOUND || stream == AVERROR_DECODER_NOT_FOUND ) )
			return 0;
		if( stream < 0 )
			return stream;
		index = stream;
		codec = avcodec_alloc_context3( decoder );
		if( !codec )
			return AVERROR( ENOMEM );
		AVStream *st = file->streams[index];
		int status = avcodec_parameters_to_context( codec, st->codecpar );
		if( status < 0 )
			return status;
		codec->pkt_timebase = st->time_base;
		codec->thread_count = threads;
		return avcodec_open2( codec, decoder, nullptr );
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
	static constexpr int capacity = 6;
	AVFrame *queue[capacity] = {};
	int head = 0, count = 0, result = 0;
	int64_t origin = 0, target = 0;
	pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
	pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
	pthread_t worker;
	std::atomic<bool> stop { false }, late { false };
	Tracks tracks = Both;
	bool running = false, finished = false, hasAudio = false;
	bool needKey = false;
	int audioSync = 0;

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
		return entry ? std::string( entry->value, strnlen( entry->value, 512 ) ) : "";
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
		this->tracks = tracks;
		file = avformat_alloc_context();
		if( !file )
			return AVERROR( ENOMEM );
		file->interrupt_callback = { []( void *p ) -> int { return static_cast<Session *>( p )->stop.load(); }, this };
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
		if( !threads )
		{
			system_info info;
			threads = get_system_info( &info ) == 0 ? std::clamp( info.nCPUCount, 1, 4 ) : 1;
		}
		hasAudio = av_find_best_stream( file, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0 ) >= 0;
		describe();
		if( tracks != AudioOnly )
			status = video.Open( file, AVMEDIA_TYPE_VIDEO, threads, videoIndex );
		if( status >= 0 && ( tracks == Both || tracks == AudioOnly ) )
			status = audio.Open( file, AVMEDIA_TYPE_AUDIO, 1, audioIndex );
		if( status < 0 )
			return status;
		info.video = video.index;
		info.audio = audio.index;
		if( tracks == Presentation )
		{
			this->tracks = VideoOnly;
			if( audioIndex < -1 || ( audioIndex >= 0 && ( unsigned( audioIndex ) >= file->nb_streams ||
			    file->streams[audioIndex]->codecpar->codec_type != AVMEDIA_TYPE_AUDIO ) ) )
				return -EINVAL;
			const AVCodec *codec = nullptr;
			int selected = av_find_best_stream( file, AVMEDIA_TYPE_AUDIO, audioIndex, -1, &codec, 0 );
			if( selected >= 0 )
				info.audio = selected;
			else if( audioIndex >= 0 )
				return selected;
			if( !video.codec && info.audio >= 0 )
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
		for( auto &slot : queue )
			if( !( slot = av_frame_alloc() ) )
				return AVERROR( ENOMEM );
		return Start();
	}

	int Start()
	{
		finished = false;
		stop = false;
		result = 0;
		int error = pthread_create( &worker, nullptr, []( void *p ) -> void * {
			Session *s = static_cast<Session *>( p );
			if( s->tracks == AudioOnly )
				setpriority( PRIO_PROCESS, 0, -10 );
			else if( s->tracks == VideoOnly )
				setpriority( PRIO_PROCESS, 0, 5 );
			int status = s->Decode();
			pthread_mutex_lock( &s->lock );
			s->result = status;
			s->finished = true;
			pthread_cond_signal( &s->changed );
			pthread_mutex_unlock( &s->lock );
			return nullptr;
		}, this );
		running = error == 0;
		return -error;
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
		for( auto slot : queue )
			av_frame_unref( slot );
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
		}
		target = us;
		late = false;
		return Start();
	}

	int Next( AVFrame *out )
	{
		pthread_mutex_lock( &lock );
		while( !count && !finished )
			pthread_cond_wait( &changed, &lock );
		int status = result;
		if( count )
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
		while( count == capacity && !stop )
			pthread_cond_wait( &changed, &lock );
		if( !stop )
		{
			av_frame_move_ref( queue[( head + count ) % capacity], decoded );
			++count;
			pthread_cond_signal( &changed );
		}
		pthread_mutex_unlock( &lock );
		return 0;
	}

	/* Drain all available output before the next send. A null packet
	 * at EOF releases delayed frames, including reordered H.264 video. */
	int Feed( Track &track, AVPacket *input )
	{
		int status = avcodec_send_packet( track.codec, input );
		if( status < 0 )
			return status;
		while( !stop )
		{
			status = avcodec_receive_frame( track.codec, decoded );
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

	int Decode()
	{
		while( !stop )
		{
			int status = av_read_frame( file, packet );
			if( status == AVERROR_EOF )
			{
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
					video.codec->skip_frame = late ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
				status = Feed( video, packet );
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
					audioSync = 0;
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

int Playback::Open( const char *path, int threads, Tracks tracks, int videoIndex, int audioIndex )
{
	Close();
	if( !path || !*path || threads < 0 || threads > 16 )
		return AVERROR( EINVAL );
	session = new( std::nothrow ) Session;
	if( !session )
		return AVERROR( ENOMEM );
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

void Playback::CatchUp( bool late )
{
	if( session )
		session->late = late;
}
