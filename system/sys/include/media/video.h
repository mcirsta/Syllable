#ifndef SYLLABLE_MEDIA_VIDEO_H
#define SYLLABLE_MEDIA_VIDEO_H

#include <stdint.h>
#include <stddef.h>

namespace os
{
// Borrowed YUV420P or low 10 bits of each little-endian word. Each plane points at its first displayed row.
struct VideoPicture
{
	enum Matrix { Unspecified, BT601, BT709, Unsupported };
	int width = 0, height = 0;
	const uint8_t *plane[3] = {};
	int stride[3] = {};
	Matrix matrix = Unspecified;
	bool fullRange = false;
	int aspectNum = 1, aspectDen = 1;
	// Chroma sample location in 1/256 luma pixels from the top left.
	int chromaX = 0, chromaY = 128;
	int depth = 8;

	// Return the largest square-pixel picture fitting the given box.
	bool Fit( int &w, int &h ) const;
};

// One converter per producer. Filter coordinates and row storage are
// reused until the input or output geometry changes.
class VideoConverter
{
public:
	enum Format { RGB32, RGB565 };
	enum Filter { Nearest, Bilinear, Area };
	VideoConverter();
	~VideoConverter();
	VideoConverter( const VideoConverter & ) = delete;
	VideoConverter &operator=( const VideoConverter & ) = delete;
	int Convert( const VideoPicture &src, uint8_t *dst, size_t bytes, int pitch,
	             int w, int h, Format format = RGB32, Filter filter = Area );
private:
	struct Plan;
	Plan *plan = nullptr;
};
}
#endif
