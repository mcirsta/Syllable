#ifndef SYLLABLE_MEDIA_PLAYBACK_H
#define SYLLABLE_MEDIA_PLAYBACK_H

#include <stdint.h>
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

	enum Format { Empty, YUV420P, FloatPlanar };
	Format GetFormat() const;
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
	AVFrame *frame;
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

	enum Tracks { Both, VideoOnly, AudioOnly };
	int Open( const char *path, int videoThreads = 0, Tracks tracks = Both );
	bool HasAudio() const;
	void CatchUp( bool late ); // VideoOnly may omit non-reference pictures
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
