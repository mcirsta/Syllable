#ifndef SYLLABLE_MEDIA_PLAYBACK_H
#define SYLLABLE_MEDIA_PLAYBACK_H

#include <stdint.h>
#include <atomic>
#include <string>
#include <vector>
#include <media/video.h>

struct AVFrame;

namespace os
{
/* Reuse one frame per consumer slot. Its planes remain valid across
 * further reads, seeks and closing the decoder, until reuse or Release. */
class PlaybackFrame
{
public:
	PlaybackFrame();
	~PlaybackFrame();
	PlaybackFrame( const PlaybackFrame & ) = delete;
	PlaybackFrame &operator=( const PlaybackFrame & ) = delete;

	enum Format { Empty, YUV420P, YUV420P10, FloatPlanar, Float, Signed16, Signed16Planar, Signed32, Signed32Planar, Unsigned8 };
	Format GetFormat() const;
	// Packed audio has one plane. Stride is bytes per sample frame in that plane.
	const uint8_t *Plane( int index ) const;
	int Stride( int index ) const;
	VideoPicture Picture() const; // borrowed until Release or the next Next
	int Width() const;
	int Height() const;
	int Channels() const;
	int SampleRate() const;
	int Samples() const;
	int64_t TimeUs() const;
	int64_t DurationUs() const;
	void Release();

private:
	friend class Playback;
	friend class AudioSession;
	AVFrame *frame;
};

// File stream numbers (not per-type ordinals). Snapshots own all strings.
struct MediaTrack
{
	int index = -1;
	bool video = false, supported = false;
	std::string codec, title, language;
	int width = 0, height = 0, channels = 0, rate = 0;
	double fps = 0;
};

struct MediaInfo
{
	std::string container, title, artist;
	int64_t durationUs = -1;
	int video = -1, audio = -1;
	std::vector<MediaTrack> tracks;
};

/* Single consumer. Serialize these calls. The decoder worker sleeps when
 * its bounded queue fills. Open and Seek return zero or a negative error. */
class Playback
{
public:
	Playback();
	~Playback();
	Playback( const Playback & ) = delete;
	Playback &operator=( const Playback & ) = delete;

	// Presentation opens video when present and permits an audio-only
	// file without starting an unused decoder. AudioSession owns audio.
	enum Tracks { Both, VideoOnly, AudioOnly, Presentation };
	// Queue depth zero selects the default. Override with 1..6 frames.
	// Optional cancellation flag must remain alive through Close.
	int Open( const char *path, int videoThreads = 0, Tracks tracks = Both,
	          int videoIndex = -1, int audioIndex = -1, int queueDepth = 0,
	          const std::atomic<bool> *cancel = nullptr );
	struct Buffer { int capacity, queued, peak, damaged; };
	Buffer Queued() const;
#ifdef PLAYBACK_TRACE
	int PrimeVideo();
#endif
	const MediaInfo &Info() const; // valid until Close
	bool HasAudio() const;
	// VideoOnly may omit non-reference pictures. Supply the audio clock
	// only for sustained lateness where indexed recovery is useful.
	void CatchUp( bool late, int64_t clockUs = -1 );
	int64_t VideoEndUs() const; // selected, fully indexed track or -1
	int64_t DurationUs() const;
	int Next( PlaybackFrame &frame ); // 1 for a frame, 0 at EOF, negative on failure
	int Seek( int64_t timeUs );
	void Close();

private:
	struct Session;
	Session *session = nullptr;
};
}

#endif
