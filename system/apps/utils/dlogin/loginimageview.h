#ifndef LOGIN_IMAGE_VIEW_H
#define LOGIN_IMAGE_VIEW_H

#include <gui/image.h>
#include <gui/view.h>

/* A picture in the file of the program. NULL if it is not there. */
os::BitmapImage* LoadPicture( const char* pzName );

/* The background, as large as the screen */
class LoginImageView : public os::View
{
public:
	LoginImageView( const os::Rect& cRect );
	~LoginImageView();

	void Paint( const os::Rect& cRect );
private:
	os::BitmapImage* m_pcImage;
};

#endif
