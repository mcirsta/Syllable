/*  Registrar
 *  Copyright (C) 2004 Arno Klenke
 *
 *  This library is free software; you can redistribute it and/or
 *  modify it under the terms of version 2 of the GNU Library
 *  General Public License as published by the Free Software
 *  Foundation.
 *
 *  This library is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *  Library General Public License for more details.
 *
 *  You should have received a copy of the GNU Library General Public
 *  License along with this library; if not, write to the Free
 *  Software Foundation, Inc., 59 Temple Place - Suite 330, Boston,
 *  MA 02111-1307, USA
 */
 
#ifndef _REGISTRAR_H_
#define _REGISTRAR_H_
 
#include <util/application.h>
#include <util/message.h>
#include <util/string.h>
#include <util/settings.h>
#include <util/resources.h>
#include <util/event.h>
#include <syllable/msgport.h>
#include <syllable/threads.h>
#include <storage/directory.h>
#include <storage/file.h>
#include <storage/path.h>
#include <storage/symlink.h>
#include <storage/registrar.h>
#include <storage/nodemonitor.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <limits.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace os
{
	
struct FileType
{
	os::String m_zMimeType;
	os::String m_zIdentifier;
	os::String m_zIcon;
	std::vector<os::String> m_cExtensions;
	std::vector<os::String> m_cHandlers;
	os::String m_zDefaultHandler;
	bool m_bSystem;	/* As the system has it: not in the settings */
};

struct RegistrarClient
{
	port_id m_hPort;
	int64_t m_nProcess;
};

struct RegistrarApp
{
	os::String zPath;
	os::String zName;
	os::String zCategory;
	std::vector<os::String> cMimeTypes;
};

	
struct RegistrarUser
{
	os::String m_zUser;
	std::vector<RegistrarClient> m_cClients;
	std::vector<FileType> m_cTypes;
	std::vector<RegistrarApp> m_cApps;
	bool m_bAppListValid;
	bool m_bChanged;	/* Something is to be saved */
};

class Registrar : public Application
{
public:
	Registrar();
	~Registrar();
	
	bool OkToQuit();
	
	void HandleMessage( Message* pcMessage );
	void TimerTick( int nID );
	
	
private:
	void SaveDatabase( os::String zUser );
	void LoadTypes( os::String zUser, port_id hPort, int64_t nProcess );
	RegistrarUser* GetUser( const os::String& zUser );
	FileType* GetType( const os::String& zUser, const os::String& zMimeType );
	void TypeChanges( const os::String& zUser, FileType* pcType );
	const FileType* FindType( const std::vector<FileType>& cTypes, const os::String& zMimeType );
	std::vector<os::String> HandlersOf( const RegistrarUser* psUser, const FileType* pcType, const os::String& zMimeType );
	void Login( Message* pcMessage );
	void Logout( Message* pcMessage );
	void GetTypeCount( Message* pcMessage );
	void GetType( Message* pcMessage );
	void RegisterType( Message* pcMessage );
	void UnregisterType( Message* pcMessage );
	void RegisterTypeIcon( Message* pcMessage );
	void RegisterTypeExtension( Message* pcMessage );
	void ClearTypeExtensions( Message* pcMessage );
	void RegisterTypeHandler( Message* pcMessage );
	void ClearTypeHandlers( Message* pcMessage );
	void SetDefaultHandler( Message* pcMessage );
	os::String GetAttribute( os::FSNode* pcNode, os::String zAttribute );
	void AddHandlers( Message* pcReply, RegistrarUser* psUser, const FileType* pcType, const os::String& zMimeType );
	void GetTypeAndIcon( Message* pcMessage );
	void GetAppList( Message* pcMessage );
	void UpdateAppList( RegistrarUser* psUser, bool bForce );
	void ProcessKilled( Message* pcMessage );
	
	std::vector<FileType> m_cSystemTypes;	/* As a new system has them */
	std::vector<RegistrarUser> m_cUsers;
	os::NodeMonitor* m_pcAppMonitor;
	os::Event* m_pcAppListEvent;
};
	

};

#endif
