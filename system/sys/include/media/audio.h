#ifndef SYLLABLE_MEDIA_AUDIO_H
#define SYLLABLE_MEDIA_AUDIO_H

#include <stdint.h>
#include <atomic>
#include <errno.h>

namespace os
{
// IDs are valid for this boot. A negative ID means automatic selection.
struct AudioDevice
{
	int id = -1;
	uint32_t codec = 0;
	bool hz44100 = false, hz48000 = false;
	bool speakers = false, headphones = false, line = false;
	char name[64]{};
};

// Shared-stream events since Open or Flush. One hardware underrun may
// affect several active streams. Starts and drains are not failures.
struct AudioEvents
{
	uint32_t deviceUnderruns = 0, starvations = 0, emptyStops = 0;
	uint32_t primes = 0, drains = 0;
};

struct AudioPosition
{
	uint64_t played = 0;
	int64_t observedUs = 0; // CLOCK_MONOTONIC
	uint32_t queued = 0, underruns = 0;
	bool running = false;
	AudioEvents events{};
};

// One sink per stream. Calls are serialized. Open returns the negotiated
// sample rate. Write consumes all frames, blocking for space. Other calls
// return zero on success. Failures are negative errno values.
class AudioOutput
{
public:
	virtual ~AudioOutput() = default;
	// Returns the total found. Writes up to capacity records.
	static int Devices( AudioDevice *out, int capacity );
	virtual int SelectDevice( int id ) { return id == -1 ? 0 : -ENOTSUP; }
	virtual int Device() const { return -1; }
	static AudioOutput *Create(); // caller owns the returned object
	static AudioOutput *Shared( const char *endpoint = "/run/audio" );
	virtual int Gain( int percent, bool mute, bool master = false ) { return -ENOTSUP; }
	static AudioOutput *DirectDevice(); // exclusive, for audiod and diagnostics
	// Request a period before Open. The first stream chooses for the group.
	virtual int SetPeriod( int frames ) { return frames == 512 ? 0 : -ENOTSUP; }
	virtual int Period() const { return 512; }
	virtual int Open( int preferredRate ) = 0;
	virtual int Write( const int16_t *stereo, int frames ) = 0;
	virtual int Position( AudioPosition &pos ) = 0;
	virtual int Pause( bool paused ) = 0;
	virtual int Flush() = 0;
	virtual int Drain() = 0;
	virtual void Close() = 0;
	// Optional borrowed POLLOUT handle for the two-period refill point.
	// Valid only while open. Always recheck Position after waking.
	virtual int RefillDescriptor() const { return -1; }
};

// Streaming S16 mono/stereo for simple PCM clients. Use a fresh converter
// after a discontinuity. Players use their own band-limited resampler.
class PCMConverter
{
	int source, channels, target, phase = 0;
	int16_t previous[2]{};
	bool initialized = false;
public:
	PCMConverter( int rate, int count, int outputRate )
		: source( rate ), channels( count ), target( outputRate ) {}
	int Write( AudioOutput &sink, const int16_t *samples, int frames );
};

struct AudioStats
{
	int64_t timeUs = 0; // interpolated, limited to submitted samples
	uint64_t played = 0;
	int rate = 0, error = 0, device = -1, period = 0;
	unsigned recoveries = 0;
	AudioEvents events{};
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
	// Optional cancellation flag must remain alive through Close.
	int Open( const char *path, AudioOutput *borrowed = nullptr, bool paused = false, int stream = -1,
	          const std::atomic<bool> *cancel = nullptr, int device = -1 );
	int Seek( int64_t us, bool paused = false );
	void Close();
	void Pause( bool paused );
	void Volume( int percent, bool muted );
	AudioStats Stats() const;
	bool WaitForEnd( int seconds ) const;
	void WaitForTail( int64_t second = -1 ) const; // returns on EOF, pause or stop
private:
	friend class VideoView;
	// Install before Open. Called outside the audio lock, joined by Close.
	void OnFinish( void (*notify)( void * ), void *context );
	struct State;
	State *state;
};
}
#endif
