#ifndef APPSETTINGS_H
#define APPSETTINGS_H

#include <util/settings.h>
#include <util/string.h>

/* What the login remembers: who logged in last, and the keymap that each user
   had then. Without a file, as on a CD, it remembers nothing. */
class AppSettings
{
public:
	AppSettings();
	~AppSettings();

	os::String GetActiveUser();
	/* Who logs in now */
	void SetActiveUser( const os::String& zUser );
	/* The user may have chosen another keymap in the session, which has ended
	   if there was one: the one in use now is theirs */
	void EndSession( const os::String& zKeymap );

	/* "" if it is not known */
	os::String FindKeymapForUser( const os::String& zUser );
	void SetKeymapForUser( const os::String& zUser, const os::String& zKeymap );

	void Save();
private:
	os::Settings* m_pcSettings;
};

#endif
