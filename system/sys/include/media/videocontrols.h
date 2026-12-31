#ifndef SYLLABLE_MEDIA_VIDEOCONTROLS_H
#define SYLLABLE_MEDIA_VIDEOCONTROLS_H

#include <media/videoview.h>

namespace os
{
// Optional transport bar. The player owns window policy and commands.
// Like VideoView controls, use these methods under the window lock.
class VideoControls : public VideoView
{
public:
	enum Visibility { Hidden, Automatic, Visible };
	enum Action { PlayPause, SeekTo, Fullscreen, StopAudio };

	explicit VideoControls( const Rect &frame );
	~VideoControls() override;
	void Close() override;
	void SetControls( Visibility mode );
	void RevealControls();
	float ControlsReveal() const;
	void MouseDown( const Point &pos, uint32_t buttons ) override;
	void MouseMove( const Point &pos, int code, uint32_t buttons, Message *data ) override;
	void MouseUp( const Point &pos, uint32_t buttons, Message *data ) override;
	void TimerTick( int id ) override;
	void FrameSized( const Point &delta ) override;

protected:
	virtual void ControlInvoked( Action action, int64_t timeUs ) = 0;
	void PaintOverlay( const VideoOverlayFrame &frame ) override;
	// Also usable by players with a custom transition, from 0 to 1.
	void DrawControls( const VideoOverlayFrame &frame, float reveal );

private:
	struct Bar;
	Bar *bar;
	void UpdateBar();
	void Animate( bool show );
};
}
#endif
