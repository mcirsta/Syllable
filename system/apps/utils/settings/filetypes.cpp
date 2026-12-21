#include <algorithm>
#include <vector>
#include <strings.h>
#include <gui/button.h>
#include <gui/filerequester.h>
#include <gui/frameview.h>
#include <gui/image.h>
#include <gui/imagebutton.h>
#include <gui/inputbox.h>
#include <gui/stringview.h>
#include <gui/textview.h>
#include <gui/treeview.h>
#include <storage/file.h>
#include <storage/registrar.h>
#include <util/messenger.h>

#include "page.h"
#include "resources/Settings.h"

/* A type of files. The programs are the ones that open it: the first nOwn have
   been added here, the others are applications that say so themselves. */
struct TypeInfo
{
	os::String zMimeType;
	os::String zName;
	os::String zIcon;
	std::vector<os::String> azExtensions;
	std::vector<os::String> azPrograms;
	std::vector<os::String> azProgramNames;
	size_t nOwn = 0;
	os::String zDefault;

	bool operator==( const TypeInfo& sType ) const
	{
		return( zMimeType == sType.zMimeType && zName == sType.zName && zIcon == sType.zIcon && azExtensions == sType.azExtensions &&
				azPrograms == sType.azPrograms && nOwn == sType.nOwn && zDefault == sType.zDefault );
	}
};

/* The types of files that the registrar knows, and what opens them */
class FileTypesPage : public Page
{
public:
	FileTypesPage();
	~FileTypesPage();

	void AllAttached();
	void HandleMessage( os::Message* pcMessage );
	void Undo();
	void Default();
	void Apply();

private:
	enum { M_TYPE, M_ICON, M_ICON_CHOSEN, M_ADD_EXTENSION, M_REMOVE_EXTENSION, M_PROGRAM, M_ADD_PROGRAM, M_PROGRAM_CHOSEN, M_REMOVE_PROGRAM,
		M_ADD_TYPE, M_REMOVE_TYPE };

	std::vector<TypeInfo> ReadTypes( bool bSystem );
	void ShowTypes( const os::String& zSelected );
	void ShowType( int nType );
	void TakeName();
	void AddExtension( os::String zExtension );
	void AddProgram( const os::String& zProgram );
	void AddType( const os::String& zMimeType );
	void OpenRequester( os::FileRequester** ppcRequester, const char* pzPath, int nCode );

	os::RegistrarManager* m_pcManager;	/* NULL without the registrar */
	/* What is shown, what is in force and what a new system has */
	std::vector<TypeInfo> m_asTypes;
	std::vector<TypeInfo> m_asInForce;
	std::vector<TypeInfo> m_asSystem;
	int m_nType;	/* The selected one, -1 if there is none */

	os::TreeView* m_pcTypes;
	os::ImageButton* m_pcIcon;
	os::StringView* m_pcMimeType;
	os::TextView* m_pcName;
	os::TreeView* m_pcExtensions;
	os::TextView* m_pcExtension;
	os::TreeView* m_pcPrograms;
	std::vector<os::Button*> m_apcButtons;
	os::Button* m_pcRemoveProgram;
	os::Button* m_pcRemoveType;
	/* Windows, which are made when they are first needed */
	os::FileRequester* m_pcIconRequester;
	os::FileRequester* m_pcProgramRequester;
	os::InputBox* m_pcTypeBox;
};

/* The icon of a type in that size. Without one it is that of any file. */
static os::Image* LoadIcon( const os::String& zIcon, float vSize )
{
	for( const os::String& zFile : { zIcon, os::String( SYLLABLE_ICONS "file.png" ) } )
		try
		{
			os::File cFile( zFile );
			os::BitmapImage cImage;
			if( cImage.Load( &cFile ) == 0 )
				return( new os::BitmapImage( cImage, os::Point( vSize, vSize ) ) );
		} catch( ... )
		{
		}
	return( new os::BitmapImage() );
}

static const TypeInfo* FindType( const std::vector<TypeInfo>& asTypes, const os::String& zMimeType )
{
	for( const TypeInfo& sType : asTypes )
		if( sType.zMimeType == zMimeType )
			return( &sType );
	return( NULL );
}

static void AddRow( os::TreeView* pcList, const os::String& zText, os::Image* pcIcon )
{
	os::TreeViewStringNode* pcNode = new os::TreeViewStringNode();

	pcNode->AppendString( zText );
	if( pcIcon != NULL )
		pcNode->SetIcon( pcIcon );
	pcList->InsertNode( pcNode, false );
}

FileTypesPage::FileTypesPage() : Page( "filetypes" )
{
	m_nType = -1;
	m_pcIconRequester = NULL;
	m_pcProgramRequester = NULL;
	m_pcTypeBox = NULL;
	try
	{
		m_pcManager = os::RegistrarManager::Get();
	} catch( ... )
	{
		m_pcManager = NULL;
	}

	auto AddButton = [this]( os::LayoutNode* pcParent, const char* pzName, const os::String& zLabel, int nCode ) {
		os::Button* pcButton = new os::Button( os::Rect(), pzName, zLabel, new os::Message( nCode ) );
		pcButton->SetTabOrder();
		pcParent->AddChild( new os::HLayoutSpacer( "", 5.0f, 5.0f ) );
		pcParent->AddChild( pcButton, 0.0f );
		m_apcButtons.push_back( pcButton );
		return( pcButton );
	};

	os::HLayoutNode* pcRoot = new os::HLayoutNode( "filetypes_root" );
	pcRoot->SetBorders( os::Rect( 10, 10, 10, 5 ) );
	m_pcTypes = new os::TreeView( os::Rect(), "types", os::ListView::F_RENDER_BORDER | os::ListView::F_NO_HEADER |
									os::ListView::F_NO_AUTO_SORT, 0, os::WID_FULL_UPDATE_ON_RESIZE );
	m_pcTypes->InsertColumn( "", 1 );
	m_pcTypes->SetSelChangeMsg( new os::Message( M_TYPE ) );
	m_pcTypes->SetTabOrder();
	pcRoot->AddChild( m_pcTypes, 1.0f )->ExtendMinSize( os::Point( 125, 0 ) );
	pcRoot->AddChild( new os::HLayoutSpacer( "", 5.0f, 5.0f ) );
	os::VLayoutNode* pcType = new os::VLayoutNode( "type", 2.0f );

	/* The icon, the mime type and the name */
	os::FrameView* pcFrame = new os::FrameView( os::Rect(), "general", MSG_FILETYPES_GENERAL );
	os::HLayoutNode* pcGeneral = new os::HLayoutNode( "general_node" );
	pcGeneral->SetBorders( os::Rect( 5, 5, 5, 5 ) );
	m_pcIcon = new os::ImageButton( os::Rect(), "icon", "", new os::Message( M_ICON ), LoadIcon( "", 48 ), os::ImageButton::IB_TEXT_BOTTOM,
									true, false, true );
	m_pcIcon->SetTabOrder();
	pcGeneral->AddChild( m_pcIcon, 0.0f );
	pcGeneral->AddChild( new os::HLayoutSpacer( "", 5.0f, 5.0f ) );
	os::VLayoutNode* pcNode = new os::VLayoutNode( "names" );
	os::HLayoutNode* pcRow = new os::HLayoutNode( "mimetype_row" );
	pcRow->AddChild( new os::StringView( os::Rect(), "mimetype_label", MSG_FILETYPES_MIMETYPE ), 0.0f );
	pcRow->AddChild( new os::HLayoutSpacer( "", 5.0f, 5.0f ) );
	m_pcMimeType = new os::StringView( os::Rect(), "mimetype", "" );
	pcRow->AddChild( m_pcMimeType );
	pcNode->AddChild( pcRow );
	pcNode->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
	pcRow = new os::HLayoutNode( "name_row" );
	pcRow->AddChild( new os::StringView( os::Rect(), "name_label", MSG_FILETYPES_NAME ), 0.0f );
	pcRow->AddChild( new os::HLayoutSpacer( "", 5.0f, 5.0f ) );
	m_pcName = new os::TextView( os::Rect(), "name", "" );
	m_pcName->SetTabOrder( os::NEXT_TAB_ORDER );
	pcRow->AddChild( m_pcName );
	pcNode->AddChild( pcRow );
	pcNode->SameWidth( "mimetype_label", "name_label", NULL );
	pcGeneral->AddChild( pcNode );
	pcFrame->SetRoot( pcGeneral );
	pcType->AddChild( pcFrame, 0.0f );

	/* The extensions */
	pcFrame = new os::FrameView( os::Rect(), "extensions_frame", MSG_FILETYPES_EXTENSIONS );
	pcNode = new os::VLayoutNode( "extensions_node" );
	pcNode->SetBorders( os::Rect( 5, 5, 5, 5 ) );
	m_pcExtensions = new os::TreeView( os::Rect(), "extensions", os::ListView::F_RENDER_BORDER | os::ListView::F_NO_HEADER |
									os::ListView::F_NO_AUTO_SORT, 0, os::WID_FULL_UPDATE_ON_RESIZE );
	m_pcExtensions->InsertColumn( "", 1 );
	m_pcExtensions->SetTabOrder();
	pcNode->AddChild( m_pcExtensions );
	pcNode->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
	pcRow = new os::HLayoutNode( "extensions_row", 0.0f );
	m_pcExtension = new os::TextView( os::Rect(), "extension", "" );
	m_pcExtension->SetTabOrder( os::NEXT_TAB_ORDER );
	pcRow->AddChild( m_pcExtension );
	AddButton( pcRow, "extension_add", MSG_FILETYPES_ADD, M_ADD_EXTENSION );
	AddButton( pcRow, "extension_remove", MSG_FILETYPES_REMOVE, M_REMOVE_EXTENSION );
	pcRow->SameWidth( "extension_add", "extension_remove", NULL );
	pcNode->AddChild( pcRow );
	pcFrame->SetRoot( pcNode );
	pcType->AddChild( pcFrame );

	/* The programs. The selected one opens the files. */
	pcFrame = new os::FrameView( os::Rect(), "programs_frame", MSG_FILETYPES_PROGRAMS );
	pcNode = new os::VLayoutNode( "programs_node" );
	pcNode->SetBorders( os::Rect( 5, 5, 5, 5 ) );
	m_pcPrograms = new os::TreeView( os::Rect(), "programs", os::ListView::F_RENDER_BORDER | os::ListView::F_NO_AUTO_SORT |
									os::ListView::F_NO_SORT, 0, os::WID_FULL_UPDATE_ON_RESIZE );
	m_pcPrograms->InsertColumn( MSG_FILETYPES_DEFAULT_PROGRAM.c_str(), 1 );
	m_pcPrograms->SetSelChangeMsg( new os::Message( M_PROGRAM ) );
	m_pcPrograms->SetTabOrder();
	pcNode->AddChild( m_pcPrograms );
	pcNode->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
	pcRow = new os::HLayoutNode( "programs_row", 0.0f );
	pcRow->AddChild( new os::HLayoutSpacer( "" ) );
	AddButton( pcRow, "program_add", MSG_FILETYPES_ADD_PROGRAM, M_ADD_PROGRAM );
	m_pcRemoveProgram = AddButton( pcRow, "program_remove", MSG_FILETYPES_REMOVE_PROGRAM, M_REMOVE_PROGRAM );
	pcNode->AddChild( pcRow );
	pcFrame->SetRoot( pcNode );
	pcType->AddChild( pcFrame );

	pcType->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
	pcRow = new os::HLayoutNode( "types_row", 0.0f );
	pcRow->AddChild( new os::HLayoutSpacer( "" ) );
	AddButton( pcRow, "type_add", MSG_FILETYPES_ADD_TYPE, M_ADD_TYPE );
	m_pcRemoveType = AddButton( pcRow, "type_remove", MSG_FILETYPES_REMOVE_TYPE, M_REMOVE_TYPE );
	pcType->AddChild( pcRow );
	pcRoot->AddChild( pcType );
	SetRoot( pcRoot );
}

FileTypesPage::~FileTypesPage()
{
	if( m_pcManager != NULL )
		m_pcManager->Put();
}

/* A list has the window as its target once all are attached */
void FileTypesPage::AllAttached()
{
	Page::AllAttached();
	m_pcTypes->SetTarget( this );
	m_pcIcon->SetTarget( this );
	m_pcPrograms->SetTarget( this );
	for( os::Button* pcButton : m_apcButtons )
		pcButton->SetTarget( this );
}

/* The types of the user, or those of a new system, by their names */
std::vector<TypeInfo> FileTypesPage::ReadTypes( bool bSystem )
{
	std::vector<TypeInfo> asTypes;
	const int nCount = m_pcManager != NULL ? m_pcManager->GetTypeCount( bSystem ) : 0;

	for( int i = 0; i < nCount; i++ )
	{
		os::RegistrarFileType cType = m_pcManager->GetType( i, bSystem );
		TypeInfo sType;
		sType.zMimeType = cType.GetMimeType();
		sType.zName = cType.GetIdentifier();
		sType.zIcon = cType.GetIcon();
		for( int j = 0; j < cType.GetExtensionCount(); j++ )
			sType.azExtensions.push_back( cType.GetExtension( j ) );
		for( int j = 0; j < cType.GetHandlerCount(); j++ )
		{
			sType.azPrograms.push_back( cType.GetHandler( j ) );
			sType.azProgramNames.push_back( cType.GetHandlerName( j ) );
		}
		sType.nOwn = cType.GetOwnHandlerCount();
		sType.zDefault = cType.GetDefaultHandler();
		/* There are few: std::sort() for this struct would be 24 KB of code */
		size_t nPlace = asTypes.size();
		while( nPlace > 0 && strcasecmp( sType.zName.c_str(), asTypes[nPlace - 1].zName.c_str() ) < 0 )
			nPlace--;
		asTypes.insert( asTypes.begin() + nPlace, sType );
	}
	return( asTypes );
}

/* Shows m_asTypes, with that type selected or the first one if it is not there */
void FileTypesPage::ShowTypes( const os::String& zSelected )
{
	int nSelected = m_asTypes.empty() ? -1 : 0;

	m_pcExtension->Set( "" );
	m_pcTypes->Clear();
	for( uint i = 0; i < m_asTypes.size(); i++ )
	{
		AddRow( m_pcTypes, m_asTypes[i].zName, LoadIcon( m_asTypes[i].zIcon, 24 ) );
		if( m_asTypes[i].zMimeType == zSelected )
			nSelected = i;
	}
	m_pcTypes->RefreshLayout();
	if( nSelected >= 0 )
	{
		m_pcTypes->Select( nSelected );
		m_pcTypes->MakeVisible( nSelected, false );
	}
	ShowType( nSelected );
}

void FileTypesPage::ShowType( int nType )
{
	const TypeInfo sType = nType >= 0 ? m_asTypes[nType] : TypeInfo();

	m_nType = nType;
	m_pcIcon->SetImage( LoadIcon( sType.zIcon, 48 ) );
	m_pcIcon->Invalidate();
	m_pcMimeType->SetString( sType.zMimeType );
	m_pcName->Set( sType.zName.c_str() );
	m_pcExtensions->Clear();
	for( const os::String& zExtension : sType.azExtensions )
		AddRow( m_pcExtensions, zExtension, NULL );
	m_pcExtensions->RefreshLayout();
	m_pcPrograms->Clear();
	for( uint i = 0; i < sType.azPrograms.size(); i++ )
	{
		os::String zTemp;
		os::Image* pcIcon = NULL;
		m_pcManager->GetTypeAndIcon( sType.azPrograms[i], os::Point( 24, 24 ), &zTemp, &pcIcon );
		AddRow( m_pcPrograms, sType.azProgramNames[i], pcIcon );
	}
	m_pcPrograms->RefreshLayout();
	const size_t nDefault = std::find( sType.azPrograms.begin(), sType.azPrograms.end(), sType.zDefault ) - sType.azPrograms.begin();
	if( nDefault < sType.azPrograms.size() )
		m_pcPrograms->Select( nDefault );
	m_pcRemoveProgram->SetEnable( nDefault < sType.nOwn );
	m_pcRemoveType->SetEnable( nType >= 0 && FindType( m_asSystem, sType.zMimeType ) == NULL );
}

/* What is in the field for the name belongs to the type that is shown */
void FileTypesPage::TakeName()
{
	if( m_nType < 0 || m_asTypes[m_nType].zName == m_pcName->GetBuffer()[0] )
		return;
	m_asTypes[m_nType].zName = m_pcName->GetBuffer()[0];
	static_cast<os::TreeViewStringNode*>( m_pcTypes->GetRow( m_nType ) )->SetString( 0, m_asTypes[m_nType].zName );
	m_pcTypes->RefreshLayout();
}

/* "*.txt" and ".txt" are "txt". An extension belongs to one type only. */
void FileTypesPage::AddExtension( os::String zExtension )
{
	const size_t nDot = zExtension.const_str().rfind( '.' );
	if( nDot != std::string::npos )
		zExtension = zExtension.const_str().substr( nDot + 1 );
	zExtension = zExtension.Lower();
	if( zExtension == "" || m_nType < 0 )
		return;
	for( TypeInfo& sType : m_asTypes )
		sType.azExtensions.erase( std::remove( sType.azExtensions.begin(), sType.azExtensions.end(), zExtension ), sType.azExtensions.end() );
	m_asTypes[m_nType].azExtensions.push_back( zExtension );
	m_pcExtension->Set( "" );
	ShowType( m_nType );
	m_pcExtensions->MakeVisible( m_asTypes[m_nType].azExtensions.size() - 1, false );
}

void FileTypesPage::AddProgram( const os::String& zProgram )
{
	if( m_nType < 0 )
		return;
	TypeInfo& sType = m_asTypes[m_nType];
	if( std::find( sType.azPrograms.begin(), sType.azPrograms.end(), zProgram ) != sType.azPrograms.end() )
		return;
	sType.azPrograms.insert( sType.azPrograms.begin() + sType.nOwn, zProgram );
	sType.azProgramNames.insert( sType.azProgramNames.begin() + sType.nOwn, os::Path( zProgram ).GetLeaf() );
	sType.nOwn++;
	if( sType.azPrograms.size() == 1 )
		sType.zDefault = zProgram;
	ShowType( m_nType );
}

void FileTypesPage::AddType( const os::String& zMimeType )
{
	if( zMimeType == "" || m_pcManager == NULL )
		return;
	if( FindType( m_asTypes, zMimeType ) == NULL )
	{
		TypeInfo sType;
		sType.zMimeType = zMimeType;
		sType.zName = MSG_FILETYPES_NEW_TYPE;
		m_asTypes.push_back( sType );
	}
	ShowTypes( zMimeType );
}

void FileTypesPage::OpenRequester( os::FileRequester** ppcRequester, const char* pzPath, int nCode )
{
	if( *ppcRequester == NULL )
	{
		*ppcRequester = new os::FileRequester( os::FileRequester::LOAD_REQ, new os::Messenger( this ), pzPath, os::FileRequester::NODE_FILE,
												false, new os::Message( nCode ) );
		( *ppcRequester )->CenterInWindow( GetWindow() );
	}
	if( !( *ppcRequester )->IsVisible() )
		( *ppcRequester )->Show();
	( *ppcRequester )->MakeFocus();
}

void FileTypesPage::HandleMessage( os::Message* pcMessage )
{
	os::String zText;
	int nRow;

	switch( pcMessage->GetCode() )
	{
		case M_TYPE:
			nRow = m_pcTypes->GetFirstSelected();
			if( nRow >= 0 && nRow != m_nType )
			{
				TakeName();
				m_pcExtension->Set( "" );
				ShowType( nRow );
			}
			break;
		case M_ICON:
			if( m_nType >= 0 )
				OpenRequester( &m_pcIconRequester, SYLLABLE_ICONS "filetypes/", M_ICON_CHOSEN );
			break;
		case M_ICON_CHOSEN:
			if( m_nType >= 0 && pcMessage->FindString( "file/path", &zText ) == 0 )
			{
				TakeName();
				m_asTypes[m_nType].zIcon = zText;
				ShowTypes( m_asTypes[m_nType].zMimeType );
			}
			break;
		case M_ADD_EXTENSION:
			TakeName();
			AddExtension( m_pcExtension->GetBuffer()[0] );
			break;
		case M_REMOVE_EXTENSION:
			nRow = m_pcExtensions->GetFirstSelected();
			if( nRow >= 0 )
			{
				TakeName();
				m_asTypes[m_nType].azExtensions.erase( m_asTypes[m_nType].azExtensions.begin() + nRow );
				ShowType( m_nType );
			}
			break;
		case M_PROGRAM:
			nRow = m_pcPrograms->GetFirstSelected();
			if( nRow >= 0 )
			{
				m_asTypes[m_nType].zDefault = m_asTypes[m_nType].azPrograms[nRow];
				m_pcRemoveProgram->SetEnable( nRow < (int)m_asTypes[m_nType].nOwn );
			}
			break;
		case M_ADD_PROGRAM:
			if( m_nType >= 0 )
				OpenRequester( &m_pcProgramRequester, "/usr/bin/", M_PROGRAM_CHOSEN );
			break;
		case M_PROGRAM_CHOSEN:
			if( pcMessage->FindString( "file/path", &zText ) == 0 )
			{
				TakeName();
				AddProgram( zText );
			}
			break;
		case M_REMOVE_PROGRAM:
			nRow = m_pcPrograms->GetFirstSelected();
			if( nRow >= 0 && nRow < (int)m_asTypes[m_nType].nOwn )
			{
				TypeInfo& sType = m_asTypes[m_nType];
				TakeName();
				sType.azPrograms.erase( sType.azPrograms.begin() + nRow );
				sType.azProgramNames.erase( sType.azProgramNames.begin() + nRow );
				sType.nOwn--;
				sType.zDefault = sType.azPrograms.empty() ? "" : sType.azPrograms[0];
				ShowType( m_nType );
			}
			break;
		case M_ADD_TYPE:
			if( m_pcTypeBox == NULL )
				m_pcTypeBox = new os::InputBox( new os::Messenger( this ), MSG_FILETYPES_NEW_TITLE, MSG_FILETYPES_MIMETYPE, "", MSG_FILETYPES_OK,
												MSG_FILETYPES_CANCEL );
			m_pcTypeBox->Lock();
			m_pcTypeBox->SetInputText( "" );
			m_pcTypeBox->CenterInWindow( GetWindow() );
			m_pcTypeBox->Unlock();
			if( !m_pcTypeBox->IsVisible() )
				m_pcTypeBox->Show();
			m_pcTypeBox->MakeFocus();
			break;
		case os::M_BOX_REQUESTED:
		{
			os::Variant cValue;
			pcMessage->FindVariant( "value", &cValue );
			TakeName();
			AddType( cValue.AsString() );
			break;
		}
		case M_REMOVE_TYPE:
			if( m_nType >= 0 )
			{
				m_asTypes.erase( m_asTypes.begin() + m_nType );
				ShowTypes( "" );
			}
			break;
		default:
			Page::HandleMessage( pcMessage );
	}
}

void FileTypesPage::Undo()
{
	const os::String zSelected = m_nType >= 0 ? m_asTypes[m_nType].zMimeType : "";

	m_asInForce = ReadTypes( false );
	m_asSystem = ReadTypes( true );
	m_asTypes = m_asInForce;
	ShowTypes( zSelected );
}

void FileTypesPage::Default()
{
	const os::String zSelected = m_nType >= 0 ? m_asTypes[m_nType].zMimeType : "";

	m_asTypes = m_asSystem;
	ShowTypes( zSelected );
}

void FileTypesPage::Apply()
{
	/* The Enter key applies too: an extension in the field is meant to be added */
	TakeName();
	AddExtension( m_pcExtension->GetBuffer()[0] );
	for( const TypeInfo& sType : m_asInForce )
		if( FindType( m_asTypes, sType.zMimeType ) == NULL )
			m_pcManager->UnregisterType( sType.zMimeType );
	for( const TypeInfo& sType : m_asTypes )
	{
		const TypeInfo* psInForce = FindType( m_asInForce, sType.zMimeType );
		const TypeInfo* psSystem = FindType( m_asSystem, sType.zMimeType );
		if( psInForce != NULL && *psInForce == sType )
			continue;
		if( psSystem != NULL && *psSystem == sType )
		{
			/* What the user has had of this type is forgotten */
			m_pcManager->UnregisterType( sType.zMimeType );
			continue;
		}
		m_pcManager->RegisterType( sType.zMimeType, sType.zName, true );
		if( sType.zIcon != "" )
			m_pcManager->RegisterTypeIcon( sType.zMimeType, os::Path( sType.zIcon ), true );
		m_pcManager->ClearTypeExtensions( sType.zMimeType );
		for( const os::String& zExtension : sType.azExtensions )
			m_pcManager->RegisterTypeExtension( sType.zMimeType, zExtension );
		m_pcManager->ClearTypeHandlers( sType.zMimeType );
		for( size_t i = 0; i < sType.nOwn; i++ )
			m_pcManager->RegisterTypeHandler( sType.zMimeType, os::Path( sType.azPrograms[i] ) );
		if( sType.zDefault != "" )
			m_pcManager->SetDefaultHandler( sType.zMimeType, os::Path( sType.zDefault ) );
	}
	Undo();
}

Page* CreateFileTypesPage()
{
	return( new FileTypesPage() );
}
