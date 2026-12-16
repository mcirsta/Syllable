/*  Syllable Dock
 *  Copyright (C) 2005 Arno Klenke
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

#include <algorithm>
#include <gui/image.h>
#include <storage/file.h>
#include <util/image.h>
#include <util/message.h>
#include <util/resources.h>
#include "DockMenu.h"
#include "resources/Dock.h"

static const float ICON_SIZE = 24.0f;

/* Reads a picture and gives it the size of the icons. NULL if it cannot be
   read. */
static os::Image* ReadPicture( os::StreamableIO* pcStream )
{
	if( pcStream == NULL )
		return( NULL );
	os::BitmapImage* pcImage = new os::BitmapImage();
	if( pcImage->Load( pcStream ) < 0 )
	{
		delete( pcImage );
		return( NULL );
	}
	if( pcImage->GetSize() != os::Point( ICON_SIZE, ICON_SIZE ) )
		pcImage->SetSize( os::Point( ICON_SIZE, ICON_SIZE ) );
	return( pcImage );
}

/* A picture in the file of the dock */
static os::Image* ReadResource( const char* pzName )
{
	os::Resources cResources( os::this_image() );
	os::ResStream* pcStream = cResources.GetResourceStream( pzName );
	os::Image* pcImage = ReadPicture( pcStream );
	delete( pcStream );
	return( pcImage );
}

/* An item with an icon that is read when the item is drawn for the first time:
   to read a picture takes longer than all the rest of the menu, and most
   categories are not opened. */
class IconItem : public os::MenuItem
{
public:
	IconItem( const os::String& zLabel, os::Message* pcMessage ) : os::MenuItem( zLabel, pcMessage )
	{
		m_bIconRead = false;
	}
	IconItem( os::Menu* pcMenu ) : os::MenuItem( pcMenu, NULL )
	{
		m_bIconRead = false;
	}
	/* The place for the icon is there from the start */
	float GetColumnWidth( int nColumn ) const
	{
		float vWidth = os::MenuItem::GetColumnWidth( nColumn );
		return( nColumn == 0 ? std::max( vWidth, ICON_SIZE + 4 ) : vWidth );
	}
	os::Point GetContentSize()
	{
		os::Point cSize = os::MenuItem::GetContentSize();
		cSize.y = std::max( cSize.y, ICON_SIZE + 4 );
		return( cSize );
	}
	void Draw()
	{
		if( !m_bIconRead )
		{
			m_bIconRead = true;
			SetImage( ReadIcon() );
		}
		os::MenuItem::Draw();
	}
protected:
	/* NULL if there is none */
	virtual os::Image* ReadIcon() = 0;
private:
	bool m_bIconRead;
};

class AppItem : public IconItem
{
public:
	AppItem( os::RegistrarManager* pcManager, const os::String& zName, const os::String& zPath )
	: IconItem( zName, new os::Message( DOCK_OPEN_APP ) )
	{
		m_pcManager = pcManager;
		m_zPath = zPath;
		GetMessage()->AddString( "file/path", zPath );
	}
protected:
	os::Image* ReadIcon()
	{
		os::String zType;
		os::Image* pcImage = NULL;
		if( m_pcManager->GetTypeAndIcon( m_zPath, os::Point( ICON_SIZE, ICON_SIZE ), &zType, &pcImage ) < 0 )
			return( NULL );
		return( pcImage );
	}
private:
	os::RegistrarManager* m_pcManager;
	os::String m_zPath;
};

class CategoryItem : public IconItem
{
public:
	CategoryItem( const os::String& zCategory, os::Menu* pcMenu ) : IconItem( pcMenu )
	{
		m_zCategory = zCategory;
	}
	const os::String& GetCategory() const
	{
		return( m_zCategory );
	}
protected:
	os::Image* ReadIcon()
	{
		os::Image* pcImage = NULL;
		try
		{
			os::File cFile( os::String( SYLLABLE_ICONS "Dock/" ) + m_zCategory + ".png" );
			pcImage = ReadPicture( &cFile );
		} catch( ... )
		{
		}
		return( pcImage != NULL ? pcImage : ReadResource( "folder.png" ) );
	}
private:
	os::String m_zCategory;
};

/* What the dock itself offers */
class ResourceItem : public IconItem
{
public:
	ResourceItem( const os::String& zLabel, int nCode, const char* pzIcon )
	: IconItem( zLabel, new os::Message( nCode ) )
	{
		m_pzIcon = pzIcon;
	}
protected:
	os::Image* ReadIcon()
	{
		return( ReadResource( m_pzIcon ) );
	}
private:
	const char* m_pzIcon;
};

/* The name of a category in the language of the user */
static os::String CategoryLabel( const os::String& zCategory )
{
	if( zCategory == "Other" )
		return( MSG_MENU_CATEGORY_OTHER );
	if( zCategory == "Internet" )
		return( MSG_MENU_CATEGORY_INTERNET );
	if( zCategory == "Media" )
		return( MSG_MENU_CATEGORY_MEDIA );
	if( zCategory == "Office" )
		return( MSG_MENU_CATEGORY_OFFICE );
	if( zCategory == "Development" )
		return( MSG_MENU_CATEGORY_DEVELOPMENT );
	if( zCategory == "Games" )
		return( MSG_MENU_CATEGORY_GAMES );
	if( zCategory == "System Tools" )
		return( MSG_MENU_CATEGORY_SYSTEMTOOLS );
	return( zCategory );
}

DockMenu::DockMenu() : os::Menu( os::Rect(), "dock_menu", os::ITEMS_IN_COLUMN )
{
}

DockMenu::~DockMenu()
{
}

/* The submenu of a category, which is made if it is not there */
os::Menu* DockMenu::GetCategory( const os::String& zCategory )
{
	for( int i = 0; i < GetItemCount(); i++ )
	{
		CategoryItem* pcItem = dynamic_cast<CategoryItem*>( GetItemAt( i ) );
		if( pcItem != NULL && pcItem->GetCategory() == zCategory )
			return( pcItem->GetSubMenu() );
	}
	os::Menu* pcMenu = new os::Menu( os::Rect(), CategoryLabel( zCategory ), os::ITEMS_IN_COLUMN );
	AddItem( new CategoryItem( zCategory, pcMenu ) );
	return( pcMenu );
}

void DockMenu::Update( os::RegistrarManager* pcManager, os::Handler* pcTarget )
{
	/* The thread of a menu that has just closed has this lock until it is
	   done with the items */
	Lock();
	while( GetItemCount() > 0 )
		delete( RemoveItem( 0 ) );

	if( pcManager != NULL )
	{
		/* They come sorted by category and name. The settings are one program
		   and have no submenu. */
		os::RegistrarAppList cList = pcManager->GetAppList();
		for( int i = 0; i < cList.GetCount(); i++ )
		{
			os::Menu* pcMenu = cList.GetCategory( i ) == "Settings" ? this : GetCategory( cList.GetCategory( i ) );
			pcMenu->AddItem( new AppItem( pcManager, cList.GetName( i ), cList.GetPath( i ) ) );
		}
		if( GetItemCount() > 0 )
			AddItem( new os::MenuSeparator() );
	}
	AddItem( new ResourceItem( MSG_MENU_ABOUT_MENU, DOCK_ABOUT, "Syllable.png" ) );
	AddItem( new ResourceItem( MSG_MENU_QUIT_MENU, DOCK_QUIT, "logout.png" ) );
	SetTargetForItems( pcTarget );
	Unlock();
}
