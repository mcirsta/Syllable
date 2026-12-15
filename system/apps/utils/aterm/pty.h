#ifndef _PTY_H_
#define _PTY_H_

/*
 *  aterm - x-term like terminal emulator for AtheOS
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#include <string>
#include <sys/types.h>

#include <util/locker.h>
#include <util/thread.h>

#include <gui/point.h>

/**
 * The pseudo terminal that the shell runs on, and the thread that brings
 * what the shell prints to the window.
 *
 * The thread sleeps until there is something to read. It draws the first
 * output at once and then at most every DRAW_INTERVAL, so that a program
 * that prints a lot does not wait for the drawing of each line.
 */
class Pty:public os::Thread
{
      public:
	Pty();
	~Pty();

	bool Open();
	pid_t StartShell( char **apzArgv );
	void SetSize( const os::IPoint & cChars, const os::IPoint & cPixels );
	void Write( const char *pBuffer, size_t nSize );
	void Write( const char *pzString );
	void Stop();

	virtual int32_t Run();

      private:
	enum
	{ DRAW_INTERVAL = 40 };	/* milliseconds */

	void Wake();
	void WritePending();

	int m_nMaster;
	int m_nSlave;
	int m_anWake[2];

	os::Locker m_cLock;	/* of what follows */
	std::string m_cPending;	/* what the terminal had no space for */
	bool m_bStop;
};

int64_t get_milliseconds();

#endif // _PTY_H_
