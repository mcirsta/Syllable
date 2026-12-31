#ifndef SYLLABLE_MEDIA_AUDIO_H
#define SYLLABLE_MEDIA_AUDIO_H

#include <stdint.h>

namespace os
{
struct AudioPosition
{
	uint64_t played = 0;
	int64_t observedUs = 0; // CLOCK_MONOTONIC
	uint32_t queued = 0, underruns = 0;
	bool running = false;
};

// One sink per stream. Calls are serialized. Open returns the negotiated
// sample rate. Write consumes all frames, blocking for space. Other calls
// return zero on success. Failures are negative errno values.
class AudioOutput
{
public:
	virtual ~AudioOutput() = default;
	static AudioOutput *Create(); // caller owns the returned object
	static AudioOutput *DirectDevice(); // exclusive, for audiod and diagnostics
	virtual int Open( int preferredRate ) = 0;
	virtual int Write( const int16_t *stereo, int frames ) = 0;
	virtual int Position( AudioPosition &pos ) = 0;
	virtual int Pause( bool paused ) = 0;
	virtual int Flush() = 0;
	virtual int Drain() = 0;
	virtual void Close() = 0;
};

struct AudioStats
{
	int64_t timeUs = 0; // interpolated, limited to submitted samples
	uint64_t played = 0;
	int rate = 0, error = 0;
	uint32_t queued = 0, underruns = 0;
	bool started = false, finished = false, paused = false;
};

// Local, headless audio player and master clock. Serialize Open, Seek and
// Close on the owner thread. Controls and snapshots are thread safe.
class AudioSession
{
public:
	AudioSession();
	~AudioSession();
	AudioSession( const AudioSession & ) = delete;
	AudioSession &operator=( const AudioSession & ) = delete;
	int Open( const char *path, AudioOutput *borrowed = nullptr, bool paused = false );
	int Seek( int64_t us, bool paused = false );
	void Close();
	void Pause( bool paused );
	void Volume( int percent, bool muted );
	AudioStats Stats() const;
	bool WaitForEnd( int seconds ) const;
	void WaitForTail() const; // returns on EOF, pause or stop
private:
	struct State;
	State *state;
};
}
#endif
