
/*  libatheos.so - the highlevel API library for AtheOS
 *  Copyright (C) 2001  Kurt Skauen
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

#include <dlfcn.h>
#include <stdio.h>

#include <string.h>

#include <translation/translator.h>
#include <util/locker.h>
#include <util/message.h>
#include <util/messenger.h>
#include <storage/directory.h>

#include <vector>
#include <new>

using namespace os;


/* where the translators are */
#define TRANSLATOR_DIR	"/usr/lib/syllable/translators/"

/* The formats that are known by the first bytes of a file. For such a picture
 * only its own translator is loaded; for other data all of them are, and each
 * is asked. */
static const struct
{
	const char *pzName;
	const char *pzType;
	const char *pMagic;
	size_t nMagicSize;
} g_asKnownFormats[] =
{
	{ "png", "image/png", "\x89PNG\r\n\x1a\n", 8 },
	{ "jpeg", "image/jpeg", "\xff\xd8\xff", 3 }
};


struct Plugin
{
	String m_cName;
	void* m_hLibrary;
	  std::vector < TranslatorNode * >m_cNodes;
};

struct TranslatorFactory::Internal
{
	Internal() : m_cLock( "translator_factory" )
	{
		m_bAllLoaded = false;
	}
	void Load( const String &cName );
	void LoadAll();
	void LoadMissing()
	{
		if( !m_bAllLoaded )
		{
			LoadAll();
		}
	}
	int Find( const String &cSrcType, const String &cDstType, const void *pData, size_t nLen, Translator ** ppcTrans );

	Locker m_cLock;
	bool m_bAllLoaded;
	std::vector < Plugin * >m_cPlugins;
	std::vector < TranslatorNode * >m_cNodes;
};

TranslatorFactory::TranslatorFactory()
{
	m = new Internal;
}

TranslatorFactory::~TranslatorFactory()
{
	delete m;
}

typedef int get_translator_count();
typedef TranslatorNode *get_translator_node( int nIndex );

/* Loads one translator, unless it is loaded already. */
void TranslatorFactory::Internal::Load( const String &cName )
{
	for( uint i = 0; i < m_cPlugins.size(); ++i )
	{
		if( m_cPlugins[i]->m_cName == cName )
		{
			return;
		}
	}

	String cPath( TRANSLATOR_DIR );

	cPath += cName;

	void* hLib = dlopen( cPath.c_str(), RTLD_NOW | RTLD_LOCAL );

	if( hLib == NULL )
	{
		fprintf( stderr, "failed to load translator %s\n", cPath.c_str() );
		return;
	}
	get_translator_count *pGetTransCount;
	get_translator_node *pGetTrans;

	pGetTransCount = ( get_translator_count * )dlsym( hLib, "get_translator_count" );
	if( pGetTransCount == NULL )
	{
		fprintf( stderr, "Translator %s does not export entry point get_translator_count()\n", cName.c_str() );
		dlclose( hLib );
		return;
	}
	pGetTrans = ( get_translator_node * )dlsym( hLib, "get_translator_node" );
	if( pGetTrans == NULL )
	{
		fprintf( stderr, "Translator %s does not export entry point get_translator_node()\n", cName.c_str() );
		dlclose( hLib );
		return;
	}
	int nTransCount = pGetTransCount();

	if( nTransCount == 0 )
	{
		dlclose( hLib );
		return;
	}
	Plugin *pcPlugin = new Plugin;

	pcPlugin->m_cName = cName;
	pcPlugin->m_hLibrary = hLib;
	m_cPlugins.push_back( pcPlugin );

	for( int i = 0; i < nTransCount; ++i )
	{
		TranslatorNode *pcNode = pGetTrans( i );

		if( pcNode != NULL )
		{
			pcPlugin->m_cNodes.push_back( pcNode );
			m_cNodes.push_back( pcNode );
		}
	}
}

void TranslatorFactory::Internal::LoadAll()
{
	m_bAllLoaded = true;
	try
	{
		Directory cDir( TRANSLATOR_DIR );

		String cName;

		while( cDir.GetNextEntry( &cName ) == 1 )
		{
			if( cName == "." || cName == ".." )
			{
				continue;
			}
			Load( cName );
		}
	}
	catch( ... )
	{
	}
}

/* Asks the translators that are loaded. */
int TranslatorFactory::Internal::Find( const String &cSrcType, const String &cDstType, const void *pData, size_t nLen, Translator ** ppcTrans )
{
	float vBestQuality = -1000.0f;
	TranslatorNode *pcBestTrans = NULL;
	int nError = ERR_UNKNOWN_FORMAT;

	for( uint i = 0; i < m_cNodes.size(); ++i )
	{
		TranslatorNode *pcNode = m_cNodes[i];
		TranslatorInfo sInfo = pcNode->GetTranslatorInfo();

		if( !( sInfo.dest_type == cDstType ) )
		{
			continue;
		}

		int nResult = pcNode->Identify( cSrcType, cDstType, pData, nLen );

		if( nResult == 0 )
		{
			if( sInfo.quality > vBestQuality )
			{
				vBestQuality = sInfo.quality;
				pcBestTrans = pcNode;
			}
		}
		else if( nResult == ERR_NOT_ENOUGH_DATA )
		{
			nError = ERR_NOT_ENOUGH_DATA;
		}
	}
	if( pcBestTrans != NULL )
	{
		*ppcTrans = pcBestTrans->CreateTranslator();
		if( *ppcTrans != NULL )
		{
			nError = 0;
		}
		else
		{
			nError = ERR_NO_MEM;
		}
	}
	return ( nError );
}

void TranslatorFactory::LoadAll()
{
	AutoLocker cLocker( &m->m_cLock );

	m->LoadAll();
}

status_t TranslatorFactory::FindTranslator( const String &cSrcType, const String &cDstType, const void *pData, size_t nLen, Translator ** ppcTrans )
{
	AutoLocker cLocker( &m->m_cLock );

	for( uint i = 0; i < sizeof( g_asKnownFormats ) / sizeof( g_asKnownFormats[0] ); ++i )
	{
		const char *pzType = g_asKnownFormats[i].pzType;
		size_t nMagicSize = g_asKnownFormats[i].nMagicSize;

		if( cSrcType == pzType || cDstType == pzType || ( pData != NULL && nLen >= nMagicSize && memcmp( pData, g_asKnownFormats[i].pMagic, nMagicSize ) == 0 ) )
		{
			m->Load( g_asKnownFormats[i].pzName );

			int nError = m->Find( cSrcType, cDstType, pData, nLen, ppcTrans );

			if( nError != ERR_UNKNOWN_FORMAT )
			{
				return ( nError );
			}
		}
	}
	m->LoadMissing();
	return ( m->Find( cSrcType, cDstType, pData, nLen, ppcTrans ) );
}

int TranslatorFactory::GetTranslatorCount()
{
	AutoLocker cLocker( &m->m_cLock );

	m->LoadMissing();
	return ( m->m_cNodes.size() );
}

TranslatorNode *TranslatorFactory::GetTranslatorNode( int nIndex )
{
	AutoLocker cLocker( &m->m_cLock );

	m->LoadMissing();
	return ( m->m_cNodes[nIndex] );
}

TranslatorInfo TranslatorFactory::GetTranslatorInfo( int nIndex )
{
	return ( GetTranslatorNode( nIndex )->GetTranslatorInfo() );
}

Translator *TranslatorFactory::CreateTranslator( int nIndex )
{
	return ( GetTranslatorNode( nIndex )->CreateTranslator() );
}

TranslatorFactory *TranslatorFactory::GetDefaultFactory()
{
	static TranslatorFactory *pcFactory = new TranslatorFactory();

	return ( pcFactory );
}


struct Translator::Internal
{
	Internal()
	{
		m_pcDataTarget = NULL;
		m_nBufSize = 0;
		m_pnBuffer = NULL;
	}
	~Internal()
	{
		if( m_pnBuffer )
			delete[]m_pnBuffer;
	}
	void ResizeBuffer( uint32_t nNewSize )
	{
		uint8_t *tmp = new uint8_t[nNewSize];

		if( m_pnBuffer != NULL )
		{
			memcpy( tmp, m_pnBuffer, m_nBufSize );
		}
		m_nBufSize = nNewSize;
		delete[]m_pnBuffer;
		m_pnBuffer = tmp;
	}
	Messenger m_cMsgTarget;
	Message m_cMessage;
	DataReceiver *m_pcDataTarget;
	bool m_bSendData;

//    std::vector<uint8_t> m_cBuffer;
	uint8_t *m_pnBuffer;
	uint32_t m_nBufSize;
};




Translator::Translator()
{
	m = new Internal;
}

Translator::~Translator()
{
	delete m;
}

void Translator::SetMessage( const Message & cMsg )
{
	m->m_cMessage = cMsg;
}

void Translator::SetTarget( const Messenger & cTarget, bool bSendData )
{
	m->m_cMsgTarget = cTarget;
	m->m_bSendData = bSendData;
}

void Translator::SetTarget( DataReceiver * pcTarget )
{
	m->m_pcDataTarget = pcTarget;
}

status_t Translator::AddData( const void *pData, size_t nLen, bool bFinal )
{
//    size_t nOldSize = m->m_cBuffer.size();
	size_t nOldSize = m->m_nBufSize;

	m->ResizeBuffer( nOldSize + nLen );
//    m->m_cBuffer.resize( nOldSize + nLen );
//    memcpy( (void*)(m->m_cBuffer.begin() + nOldSize), pData, nLen );
	memcpy( m->m_pnBuffer + nOldSize, pData, nLen );

	return ( DataAdded( m->m_pnBuffer, m->m_nBufSize, bFinal ) );
//    return( DataAdded( m->m_cBuffer.c_str(), m->m_cBuffer.size(), bFinal ) );
}

status_t Translator::DataAdded( void *pData, size_t nLen, bool bFinal )
{
	return ( 0 );
}

void Translator::Invoke( void *pData, size_t nSize, bool bFinal )
{
	if( m->m_cMsgTarget.IsValid() )
	{
		Message cMsg( m->m_cMessage );

		cMsg.AddInt32( "size", nSize );
		cMsg.AddBool( "final", bFinal );

		if( m->m_bSendData )
		{
			cMsg.AddData( "data", T_ANY_TYPE, pData, nSize );
		}
		m->m_cMsgTarget.SendMessage( &cMsg );
	}
	if( m->m_pcDataTarget != NULL )
	{
		m->m_pcDataTarget->DataReady( pData, nSize, bFinal );
	}
}


TranslatorNode::TranslatorNode()
{
	m = NULL;
}

TranslatorNode::~TranslatorNode()
{
}

