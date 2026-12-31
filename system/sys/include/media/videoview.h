#ifndef SYLLABLE_MEDIA_VIDEOVIEW_H
#define SYLLABLE_MEDIA_VIDEOVIEW_H

#include <gui/view.h>
#include <media/video.h>

namespace os
{
struct VideoOptions
{
	VideoConverter::Filter filter = VideoConverter::Area;
	bool serverUpscale = true;
	bool paced = true;
	int frameLimit = 0; // zero plays the whole file
};

struct VideoStats
{
	int displayed = 0, dropped = 0, converted = 0, repaints = 0, rebased = 0;
	int width = 0, height = 0, error = 0;
	int64_t firstUs = 0, lastUs = 0, convertUs = 0, drawUs = 0, positionUs = 0;
	bool finished = false;
};

// One local silent session per view. Call controls on the window thread
// or under its lock. Only Stats and WaitForEnd may be called independently.
class VideoView : public View
{
public:
	explicit VideoView( const Rect &frame );
	~VideoView() override;
	int Open( const char *path, const VideoOptions &options = {} );
	void Close();
	void Pause( bool paused );
	void SetActive( bool active ); // forward Window::DesktopActivated
	bool Seek( int64_t us ); // false after completion, reopen to restart
	virtual void PlaybackEnded( int error ) {} // window thread, zero at EOF
	VideoStats Stats() const;
	bool WaitForEnd( int seconds ) const; // never wait on the window thread
	void FrameSized( const Point &delta ) override;
	void DetachedFromWindow() override;
	void Paint( const Rect &update ) override;
	void HandleMessage( Message *message ) override;
private:
	struct State;
	State *state;
};
}
#endif
