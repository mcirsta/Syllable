#ifndef SYLLABLE_MEDIA_VIDEOVIEW_H
#define SYLLABLE_MEDIA_VIDEOVIEW_H

#include <gui/view.h>
#include <media/video.h>
#include <media/audio.h>
#include <media/playback.h>

namespace os
{
struct VideoOptions
{
	VideoConverter::Filter filter = VideoConverter::Area;
	bool serverUpscale = true;
	bool paced = true;
	bool audio = true; // paced playback only. Fall back to silent video if unavailable.
	AudioOutput *output = nullptr; // optional, borrowed through Close
	int videoIndex = -1, audioIndex = -1, audioDevice = -1;
	int64_t startUs = 0;
	bool startPaused = false;
	int frameLimit = 0; // zero plays the whole file
};

struct VideoStats
{
	int displayed = 0, dropped = 0, converted = 0, repaints = 0, rebased = 0;
	int width = 0, height = 0, error = 0;
	int64_t firstUs = 0, lastUs = 0, convertUs = 0, drawUs = 0, positionUs = 0;
	// positionUs is the last picture PTS for A/V sync measurements.
	int64_t playbackUs = 0; // master clock for controls and stream changes
	bool finished = false, paused = false, audioOnly = false;
	AudioStats audio;
	int volume = 100;
	bool muted = false;
};

// Information for the picture being painted, including paused redraws.
struct VideoOverlayFrame
{
	Rect picture;
	int64_t positionUs, frameUs, durationUs; // duration <= 0 if unknown
	int64_t seekUs; // target until a new picture arrives, otherwise -1
	bool paused, finished;
	int volume, audioError;
	bool muted, hasAudio;
	bool audioOnly = false;
	int64_t playbackUs = 0;
};

// One local session per view. Call controls on the window thread
// or under its lock. Only Info, Stats and WaitForEnd may be called independently.
class VideoView : public View
{
public:
	explicit VideoView( const Rect &frame );
	~VideoView() override;
	int Open( const char *path, const VideoOptions &options = {} );
	virtual void Close();
	// Window-thread, nonblocking replacement. Only the last request wins.
	// Keep any borrowed output alive until Stopped, the next Ready or Close.
	enum Change { Opening, Ready, Playing, Paused, Stopped };
	void Load( const char *path, const VideoOptions &options = {} );
	void Stop();
	void Restart();
	virtual void PlaybackChanged( Change change ) {}
	MediaInfo Info() const;
	void Pause( bool paused );
	void Volume( int percent, bool muted );
	void SetActive( bool active ); // forward Window::DesktopActivated
	// While paused, paint one preview and keep audio frozen.
	bool Seek( int64_t us ); // false after completion, reopen to restart
	virtual void PlaybackEnded( int error ) {} // window thread, zero at EOF
	VideoStats Stats() const;
	bool WaitForEnd( int seconds ) const; // never wait on the window thread
	void FrameSized( const Point &delta ) override;
	void DetachedFromWindow() override;
	void Paint( const Rect &update ) override;
	void HandleMessage( Message *message ) override;
protected:
	// Window thread, after video and before the existing Sync. Queue drawing
	// only. Keep shared raster data alive and unmodified until Paint returns.
	virtual void PaintOverlay( const VideoOverlayFrame &frame ) {}
private:
	struct State;
	State *state;
};
}
#endif
