#include <errno.h>
#include <pwd.h>
#include <string.h>
#include <unistd.h>
#include <vector>
#include <gui/admindialog.h>
#include <gui/button.h>
#include <gui/checkbox.h>
#include <gui/requesters.h>
#include <gui/stringview.h>
#include <gui/textview.h>
#include <gui/treeview.h>
#include <util/admin.h>
#include <util/invoker.h>
#include <util/messenger.h>

#include "page.h"
#include "resources/Settings.h"

struct User
{
	os::String zLogin;
	os::String zName;
	os::String zHome;
	uid_t nUser = 0;
	bool bAdmin = false;
};

/* The window for a new user, for the name and the rights of one, or for a
   password. It has the change made itself, and stays open with what was typed
   when that fails. When it closes it sends the message to the target. */
class UserWindow : public os::Window
{
public:
	enum Kind { ADD, EDIT, PASSWORD };

	UserWindow( Kind nKind, const User& sUser, const os::Admin& cAdmin, const os::Messenger& cTarget, int nClosed );
	~UserWindow();

	void HandleMessage( os::Message* pcMessage );

private:
	enum { M_OK = 1, M_CANCEL, M_ASKED };

	os::TextView* AddField( os::LayoutNode* pcParent, const char* pzName, const os::String& zLabel, bool bPassword );
	void ShowError( const os::String& zText );
	void Change();

	Kind m_nKind;
	User m_sUser;
	os::Admin m_cAdmin;
	os::Messenger m_cTarget;
	int m_nClosed;
	bool m_bOwn;		/* one's own password, with the old one */
	bool m_bAsking;		/* the window for the administrator's password is open */

	os::LayoutView* m_pcView;
	os::String m_zFirstLabel;	/* the other fields' labels are as wide */
	/* NULL where the window does not have them */
	os::TextView* m_pcLogin;
	os::TextView* m_pcName;
	os::TextView* m_pcOld;
	os::TextView* m_pcNew;
	os::TextView* m_pcConfirm;
	os::CheckBox* m_pcAdmin;
	os::StringView* m_pcError;
};

static os::String GetText( os::TextView* pcField )
{
	return( pcField != NULL ? pcField->GetBuffer()[0] : os::String() );
}

UserWindow::UserWindow( Kind nKind, const User& sUser, const os::Admin& cAdmin, const os::Messenger& cTarget, int nClosed )
	: os::Window( os::Rect( 0, 0, 1, 1 ), "user_wnd", "", os::WND_NOT_RESIZABLE | os::WND_NO_DEPTH_BUT | os::WND_NO_ZOOM_BUT ),
	  m_sUser( sUser ), m_cAdmin( cAdmin ), m_cTarget( cTarget )
{
	m_nKind = nKind;
	m_nClosed = nClosed;
	m_bOwn = nKind == PASSWORD && sUser.nUser == getuid() && getuid() != 0;
	m_bAsking = false;
	m_pcLogin = m_pcName = m_pcOld = m_pcNew = m_pcConfirm = NULL;
	m_pcAdmin = NULL;
	SetTitle( nKind == ADD ? MSG_USERS_NEW_TITLE :
			  ( nKind == EDIT ? MSG_USERS_EDIT_TITLE : MSG_USERS_PASSWORD_TITLE ) + " - " + sUser.zLogin );

	m_pcView = new os::LayoutView( GetBounds(), "user", NULL, os::CF_FOLLOW_ALL );
	os::VLayoutNode* pcRoot = new os::VLayoutNode( "user_root" );
	pcRoot->SetBorders( os::Rect( 10, 10, 10, 10 ) );
	if( nKind == ADD )
		m_pcLogin = AddField( pcRoot, "login", MSG_USERS_LOGIN_LABEL, false );
	if( nKind != PASSWORD )
	{
		m_pcName = AddField( pcRoot, "name", MSG_USERS_NAME_LABEL, false );
		m_pcName->Set( sUser.zName.c_str() );
	}
	if( m_bOwn )
		m_pcOld = AddField( pcRoot, "old", MSG_USERS_OLD_PASSWORD, true );
	if( nKind != EDIT )
	{
		m_pcNew = AddField( pcRoot, "new", MSG_USERS_NEW_PASSWORD, true );
		m_pcConfirm = AddField( pcRoot, "confirm", MSG_USERS_CONFIRM_PASSWORD, true );
	}
	if( nKind != PASSWORD )
	{
		m_pcAdmin = new os::CheckBox( os::Rect(), "admin", MSG_USERS_ADMINISTRATOR, NULL );
		m_pcAdmin->SetValue( sUser.bAdmin, false );
		m_pcAdmin->SetTabOrder( os::NEXT_TAB_ORDER );
		pcRoot->AddChild( m_pcAdmin, 0.0f );
	}
	m_pcError = new os::StringView( os::Rect(), "error", "" );
	pcRoot->AddChild( m_pcError, 0.0f );
	pcRoot->AddChild( new os::VLayoutSpacer( "", 8.0f, 8.0f ) );

	os::HLayoutNode* pcButtons = new os::HLayoutNode( "user_buttons", 0.0f );
	os::Button* pcCancel = new os::Button( os::Rect(), "cancel", MSG_FILETYPES_CANCEL, new os::Message( M_CANCEL ) );
	os::Button* pcOk = new os::Button( os::Rect(), "ok", MSG_FILETYPES_OK, new os::Message( M_OK ) );
	pcButtons->AddChild( new os::HLayoutSpacer( "" ) );
	pcButtons->AddChild( pcCancel, 0.0f );
	pcButtons->AddChild( new os::HLayoutSpacer( "", 5.0f, 5.0f ) );
	pcButtons->AddChild( pcOk, 0.0f );
	pcButtons->SameWidth( "cancel", "ok", NULL );
	pcOk->SetTabOrder( os::NEXT_TAB_ORDER );
	pcCancel->SetTabOrder( os::NEXT_TAB_ORDER );
	pcRoot->AddChild( pcButtons );
	m_pcView->SetRoot( pcRoot );
	AddChild( m_pcView );
	ResizeTo( m_pcView->GetPreferredSize( false ) );
	SetDefaultButton( pcOk );
	SetFocusChild( m_pcLogin != NULL ? m_pcLogin : m_pcName != NULL ? m_pcName : m_pcOld != NULL ? m_pcOld : m_pcNew );
}

UserWindow::~UserWindow()
{
	m_cTarget.SendMessage( m_nClosed );
}

os::TextView* UserWindow::AddField( os::LayoutNode* pcParent, const char* pzName, const os::String& zLabel, bool bPassword )
{
	os::HLayoutNode* pcRow = new os::HLayoutNode( os::String( pzName ) + "_row", 0.0f );
	os::TextView* pcField = new os::TextView( os::Rect(), pzName, "" );
	const os::String zLabelName = os::String( pzName ) + "_label";

	pcField->SetPasswordMode( bPassword );
	pcField->SetMinPreferredSize( 24, 1 );
	pcField->SetTabOrder( os::NEXT_TAB_ORDER );
	pcRow->AddChild( new os::StringView( os::Rect(), zLabelName, zLabel ), 0.0f );
	pcRow->AddChild( new os::HLayoutSpacer( "", 5.0f, 5.0f ) );
	pcRow->AddChild( pcField );
	pcParent->AddChild( pcRow );
	pcParent->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
	if( m_zFirstLabel == "" )
		m_zFirstLabel = zLabelName;
	else
		pcParent->SameWidth( m_zFirstLabel.c_str(), zLabelName.c_str(), NULL );
	return( pcField );
}

/* The window gets the size that the text needs */
void UserWindow::ShowError( const os::String& zText )
{
	m_pcError->SetString( zText );
	m_pcView->InvalidateLayout();
	ResizeTo( m_pcView->GetPreferredSize( false ) );
	Flush();
}

void UserWindow::Change()
{
	const os::String zNew = GetText( m_pcNew );
	int nResult = 0;

	if( m_bAsking )
		return;
	if( m_pcNew != NULL && zNew == "" )
	{
		ShowError( MSG_USERS_EMPTY );
		return;
	}
	if( m_pcNew != NULL && zNew != GetText( m_pcConfirm ) )
	{
		ShowError( MSG_USERS_DIFFERENT );
		return;
	}
	ShowError( "" );
	if( !m_bOwn && !m_cAdmin.HasProof() )
	{
		os::AdminDialog* pcDialog = new os::AdminDialog( m_cAdmin, os::Messenger( this ), new os::Message( M_ASKED ) );
		m_bAsking = true;
		pcDialog->Show();
		pcDialog->MakeFocus();
		return;
	}
	if( m_bOwn )
		nResult = m_cAdmin.ChangePassword( GetText( m_pcOld ), zNew );
	else if( m_nKind == ADD )
		nResult = m_cAdmin.AddUser( GetText( m_pcLogin ), GetText( m_pcName ), zNew, m_pcAdmin->GetValue().AsBool() );
	else if( m_nKind == EDIT )
		nResult = m_cAdmin.EditUser( m_sUser.zLogin, GetText( m_pcName ), m_pcAdmin->GetValue().AsBool() );
	else
		nResult = m_cAdmin.SetPassword( m_sUser.zLogin, zNew );
	const int nError = errno;

	if( nResult == 0 )
		PostMessage( os::M_QUIT );
	else if( nError == EACCES && !m_bOwn )
		Change();	/* the service has ended with the proof: once more */
	else if( nError == EACCES )
	{
		m_pcOld->Set( "" );
		SetFocusChild( m_pcOld );
		ShowError( MSG_USERS_WRONG );
	}
	else if( nError == EEXIST )
		ShowError( MSG_USERS_TAKEN );
	else if( nError == EBUSY )
		ShowError( MSG_USERS_LAST );
	else if( nError == EINVAL && m_nKind != PASSWORD )
		ShowError( MSG_USERS_NAMES );
	else
		ShowError( os::String().Format( MSG_DATETIME_FAILED.c_str(), strerror( nError ) ) );
}

void UserWindow::HandleMessage( os::Message* pcMessage )
{
	bool bProven = false;

	switch( pcMessage->GetCode() )
	{
		case M_OK:
			Change();
			break;
		case M_CANCEL:
			PostMessage( os::M_QUIT );
			break;
		case M_ASKED:
			m_bAsking = false;
			if( pcMessage->FindBool( "proven", &bProven ) == 0 && bProven )
				Change();
			break;
		default:
			os::Window::HandleMessage( pcMessage );
	}
}

/* The people who can log in, and root */
class UsersPage : public Page
{
public:
	UsersPage();

	void AllAttached();
	void HandleMessage( os::Message* pcMessage );
	void Undo();
	void Default() {}
	void Apply() {}
	void Shown( bool bVisible );
	bool HasButtons() const { return( false ); }

private:
	enum { M_SELECT, M_ADD, M_EDIT, M_PASSWORD, M_DELETE, M_CLOSED, M_ANSWER, M_ASKED };

	const User* GetSelected();
	void SetButtons();
	void Open( UserWindow::Kind nKind, const User& sUser );
	void Delete();

	std::vector<User> m_asUsers;
	os::Admin m_cAdmin;		/* with the proof for all of the page's changes */
	bool m_bAdmin;			/* whether the user of the program is one */
	bool m_bOpen;			/* one of the page's windows is */
	User m_sDelete;

	os::TreeView* m_pcUsers;
	os::Button* m_apcButtons[4];
};

UsersPage::UsersPage() : Page( "users" )
{
	const struct
	{
		const char* pzName;
		os::String zLabel;
		int nCode;
	} asButtons[] = { { "user_add", MSG_USERS_ADD, M_ADD }, { "user_edit", MSG_USERS_EDIT, M_EDIT },
					  { "user_password", MSG_USERS_SET_PASSWORD, M_PASSWORD }, { "user_delete", MSG_USERS_DELETE, M_DELETE } };

	m_bAdmin = false;
	m_bOpen = false;

	os::VLayoutNode* pcRoot = new os::VLayoutNode( "users_root" );
	pcRoot->SetBorders( os::Rect( 10, 10, 10, 5 ) );
	m_pcUsers = new os::TreeView( os::Rect(), "users", os::ListView::F_RENDER_BORDER | os::ListView::F_NO_AUTO_SORT |
								os::ListView::F_NO_SORT, 0, os::WID_FULL_UPDATE_ON_RESIZE );
	m_pcUsers->InsertColumn( MSG_USERS_NAME.c_str(), 180 );
	m_pcUsers->InsertColumn( MSG_USERS_LOGIN.c_str(), 120 );
	m_pcUsers->InsertColumn( MSG_USERS_ADMINISTRATOR.c_str(), 100 );
	m_pcUsers->SetSelChangeMsg( new os::Message( M_SELECT ) );
	m_pcUsers->SetTabOrder();
	pcRoot->AddChild( m_pcUsers );
	pcRoot->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
	os::HLayoutNode* pcRow = new os::HLayoutNode( "users_buttons", 0.0f );
	pcRow->AddChild( new os::HLayoutSpacer( "" ) );
	for( int i = 0; i < 4; i++ )
	{
		m_apcButtons[i] = new os::Button( os::Rect(), asButtons[i].pzName, asButtons[i].zLabel, new os::Message( asButtons[i].nCode ) );
		m_apcButtons[i]->SetTabOrder();
		pcRow->AddChild( new os::HLayoutSpacer( "", 5.0f, 5.0f ) );
		pcRow->AddChild( m_apcButtons[i], 0.0f );
	}
	pcRoot->AddChild( pcRow );
	SetRoot( pcRoot );
}

/* A list has the window as its target once all are attached */
void UsersPage::AllAttached()
{
	Page::AllAttached();
	m_pcUsers->SetTarget( this );
	for( os::Button* pcButton : m_apcButtons )
		pcButton->SetTarget( this );
}

const User* UsersPage::GetSelected()
{
	const int nRow = m_pcUsers->GetFirstSelected();

	return( nRow >= 0 && nRow < (int)m_asUsers.size() ? &m_asUsers[nRow] : NULL );
}

/* Everyone may change their own password; the rest is for administrators.
   Root always stays, and so does who is logged in. */
void UsersPage::SetButtons()
{
	const User* psUser = GetSelected();
	const bool bPerson = m_bAdmin && psUser != NULL && psUser->nUser != 0;

	m_apcButtons[0]->SetEnable( m_bAdmin );
	m_apcButtons[1]->SetEnable( bPerson );
	m_apcButtons[2]->SetEnable( psUser != NULL && ( m_bAdmin || psUser->nUser == getuid() ) );
	m_apcButtons[3]->SetEnable( bPerson && psUser->nUser != getuid() );
}

/* Shows the users as the system has them, with the same one selected, or at
   first the one who is logged in */
void UsersPage::Undo()
{
	const User* psSelected = GetSelected();
	const uid_t nSelected = psSelected != NULL ? psSelected->nUser : getuid();
	struct passwd* psEntry;

	m_bAdmin = os::Admin::IsAdministrator();
	m_asUsers.clear();
	setpwent();
	while( ( psEntry = getpwent() ) != NULL )
	{
		/* those in between are the system's own */
		if( psEntry->pw_uid != 0 && ( psEntry->pw_uid < 1000 || psEntry->pw_uid >= 65534 ) )
			continue;
		User sUser;
		sUser.zLogin = psEntry->pw_name;
		sUser.zName = psEntry->pw_gecos;
		sUser.zHome = psEntry->pw_dir;
		sUser.nUser = psEntry->pw_uid;
		m_asUsers.push_back( sUser );
	}
	endpwent();

	m_pcUsers->Clear();
	int nRow = -1;
	int nOwn = 0;
	for( size_t i = 0; i < m_asUsers.size(); i++ )
	{
		User& sUser = m_asUsers[i];
		os::TreeViewStringNode* pcNode = new os::TreeViewStringNode();
		sUser.bAdmin = os::Admin::IsAdministrator( sUser.zLogin );
		pcNode->AppendString( sUser.zName );
		pcNode->AppendString( sUser.zLogin );
		pcNode->AppendString( sUser.bAdmin ? MSG_SCREEN_YES : os::String() );
		m_pcUsers->InsertNode( pcNode, false );
		if( sUser.nUser == nSelected )
			nRow = i;
		if( sUser.nUser == getuid() )
			nOwn = i;
	}
	m_pcUsers->RefreshLayout();
	if( !m_asUsers.empty() )
	{
		if( nRow < 0 )
			nRow = nOwn;	/* the one before was deleted */
		m_pcUsers->Select( nRow );
		m_pcUsers->MakeVisible( nRow, false );
	}
	SetButtons();
}

void UsersPage::Shown( bool bVisible )
{
	if( bVisible )
		Undo();
}

void UsersPage::Open( UserWindow::Kind nKind, const User& sUser )
{
	UserWindow* pcWindow = new UserWindow( nKind, sUser, m_cAdmin, os::Messenger( this, GetLooper() ), M_CLOSED );

	m_bOpen = true;
	pcWindow->CenterInWindow( GetWindow() );
	pcWindow->Show();
	pcWindow->MakeFocus();
}

/* Deletes m_sDelete, after the question */
void UsersPage::Delete()
{
	if( !m_cAdmin.HasProof() )
	{
		os::AdminDialog* pcDialog = new os::AdminDialog( m_cAdmin, os::Messenger( this, GetLooper() ), new os::Message( M_ASKED ) );
		m_bOpen = true;
		pcDialog->Show();
		pcDialog->MakeFocus();
		return;
	}
	if( m_cAdmin.DeleteUser( m_sDelete.zLogin ) != 0 )
	{
		const int nError = errno;
		if( nError == EACCES )
		{
			Delete();	/* the service has ended with the proof: once more */
			return;
		}
		os::Alert* pcAlert = new os::Alert( MSG_USERS, nError == EBUSY ? MSG_USERS_LAST :
											os::String().Format( MSG_DATETIME_FAILED.c_str(), strerror( nError ) ),
											os::Alert::ALERT_WARNING, 0, MSG_DATETIME_OK.c_str(), NULL );
		pcAlert->Go( new os::Invoker() );
	}
	Undo();
}

void UsersPage::HandleMessage( os::Message* pcMessage )
{
	const User* psUser = GetSelected();
	bool bProven = false;
	int32_t nButton;

	switch( pcMessage->GetCode() )
	{
		case M_SELECT:
			SetButtons();
			break;
		case M_ADD:
			if( !m_bOpen )
				Open( UserWindow::ADD, User() );
			break;
		case M_EDIT:
			if( !m_bOpen && psUser != NULL )
				Open( UserWindow::EDIT, *psUser );
			break;
		case M_PASSWORD:
			if( !m_bOpen && psUser != NULL )
				Open( UserWindow::PASSWORD, *psUser );
			break;
		case M_CLOSED:
			m_bOpen = false;
			Undo();
			break;
		case M_DELETE:
		{
			if( m_bOpen || psUser == NULL )
				break;
			m_sDelete = *psUser;
			m_bOpen = true;
			os::Alert* pcQuestion = new os::Alert( MSG_USERS, os::String().Format( MSG_USERS_DELETE_TEXT.c_str(), m_sDelete.zLogin.c_str(),
												m_sDelete.zHome.c_str() ), os::Alert::ALERT_QUESTION,
												os::WND_NOT_RESIZABLE | os::WND_NO_ZOOM_BUT | os::WND_NO_DEPTH_BUT | os::WND_NO_CLOSE_BUT,
												MSG_SCREEN_YES.c_str(), MSG_SCREEN_NO.c_str(), NULL );
			pcQuestion->Go( new os::Invoker( new os::Message( M_ANSWER ), this ) );
			break;
		}
		case M_ANSWER:
			m_bOpen = false;
			if( pcMessage->FindInt32( "which", &nButton ) == 0 && nButton == 0 )
				Delete();
			break;
		case M_ASKED:
			m_bOpen = false;
			if( pcMessage->FindBool( "proven", &bProven ) == 0 && bProven )
				Delete();
			break;
		default:
			Page::HandleMessage( pcMessage );
	}
}

Page* CreateUsersPage()
{
	return( new UsersPage() );
}
