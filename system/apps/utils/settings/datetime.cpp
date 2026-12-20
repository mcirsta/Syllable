#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <vector>
#include <gui/admindialog.h>
#include <gui/dropdownmenu.h>
#include <gui/frameview.h>
#include <gui/image.h>
#include <gui/imageview.h>
#include <gui/requesters.h>
#include <gui/spinner.h>
#include <gui/stringview.h>
#include <gui/tabview.h>
#include <util/admin.h>
#include <util/invoker.h>
#include <util/messenger.h>
#include <util/resources.h>

#include "page.h"
#include "resources/Settings.h"

/* The date, the time and the time zone of the system, as 0.6.7's Date & Time
   showed them: a tab with the time, a clock and the date, and one with the
   time zones on a map. What is shown goes on with the clock; a change of the
   time or the date is kept as a difference to it. Apply puts both in force
   through the admin service, which asks for the user's password once for the
   window (docs/admin-service.md). */

#define ZONEINFO "/usr/share/zoneinfo/"

/* 0.6.7's time zones, with the files that are right for them today, and how
   far the map is turned for them: by 1 pixel for 1.4 degrees, 10 for
   Greenwich, so that their place is in the middle */
static const struct
{
	const char* pzName;
	const char* pzZone;
	int nTurn;
} g_asZones[] = {
	{ "(UTC) Coordinated Universal Time", "UTC", 10 },
	{ "(GMT-12:00) International Date Line West", "Etc/GMT+12", 130 },
	{ "(GMT-11:00) Midway Island, American Samoa", "Pacific/Pago_Pago", 125 },
	{ "(GMT-10:00) Hawaii", "Pacific/Honolulu", 120 },
	{ "(GMT-09:00) Alaska", "America/Anchorage", 105 },
	{ "(GMT-08:00) Pacific Time (US & Canada), Tijuana", "America/Los_Angeles", 90 },
	{ "(GMT-07:00) Arizona", "America/Phoenix", 85 },
	{ "(GMT-07:00) Mountain Time (US & Canada)", "America/Denver", 85 },
	{ "(GMT-06:00) Central America", "America/Guatemala", 75 },
	{ "(GMT-06:00) Central Time (US & Canada)", "America/Chicago", 75 },
	{ "(GMT-06:00) Mexico City", "America/Mexico_City", 75 },
	{ "(GMT-06:00) Saskatchewan", "America/Regina", 75 },
	{ "(GMT-05:00) Bogota, Lima, Quito", "America/Bogota", 65 },
	{ "(GMT-05:00) Eastern Time (US & Canada)", "America/New_York", 65 },
	{ "(GMT-05:00) Indiana (East)", "America/Indiana/Indianapolis", 65 },
	{ "(GMT-04:00) Atlantic Time (Canada)", "America/Halifax", 55 },
	{ "(GMT-04:00) Caracas, La Paz", "America/Caracas", 50 },
	{ "(GMT-04:00) Santiago", "America/Santiago", 50 },
	{ "(GMT-03:30) Newfoundland", "America/St_Johns", 48 },
	{ "(GMT-03:00) Brasilia", "America/Sao_Paulo", 48 },
	{ "(GMT-03:00) Buenos Aires", "America/Argentina/Buenos_Aires", 43 },
	{ "(GMT-02:00) Greenland", "America/Nuuk", 47 },
	{ "(GMT-02:00) Mid-Atlantic", "Etc/GMT+2", 30 },
	{ "(GMT-01:00) Azores", "Atlantic/Azores", 20 },
	{ "(GMT-01:00) Cape Verde Is.", "Atlantic/Cape_Verde", 20 },
	{ "(GMT) Monrovia, Reykjavik", "Atlantic/Reykjavik", 26 },
	{ "(GMT) Dublin, Edinburgh, Lisbon, London", "Europe/London", 10 },
	{ "(GMT+01:00) Casablanca", "Africa/Casablanca", 15 },
	{ "(GMT+01:00) Amsterdam, Berlin, Bern, Rome, Stockholm, Vienna", "Europe/Berlin", 5 },
	{ "(GMT+01:00) Brussels, Copenhagen, Madrid, Paris", "Europe/Paris", 5 },
	{ "(GMT+01:00) Belgrade, Bratislava, Budapest, Ljubljana, Prague", "Europe/Prague", 5 },
	{ "(GMT+01:00) Sarajevo, Skopje, Warsaw, Zagreb", "Europe/Warsaw", 5 },
	{ "(GMT+01:00) West Central Africa", "Africa/Lagos", 8 },
	{ "(GMT+02:00) Athens", "Europe/Athens", 245 },
	{ "(GMT+02:00) Bucharest", "Europe/Bucharest", 250 },
	{ "(GMT+02:00) Cairo", "Africa/Cairo", 250 },
	{ "(GMT+02:00) Harare, Pretoria", "Africa/Johannesburg", 240 },
	{ "(GMT+02:00) Helsinki, Kyiv, Riga, Sofia, Tallinn, Vilnius", "Europe/Helsinki", 240 },
	{ "(GMT+02:00) Jerusalem", "Asia/Jerusalem", 240 },
	{ "(GMT+03:00) Baghdad", "Asia/Baghdad", 230 },
	{ "(GMT+03:00) Istanbul, Minsk", "Europe/Istanbul", 245 },
	{ "(GMT+03:00) Kuwait, Riyadh", "Asia/Riyadh", 230 },
	{ "(GMT+03:00) Moscow, St. Petersburg, Volgograd", "Europe/Moscow", 230 },
	{ "(GMT+03:00) Nairobi", "Africa/Nairobi", 235 },
	{ "(GMT+03:30) Tehran", "Asia/Tehran", 235 },
	{ "(GMT+04:00) Abu Dhabi, Muscat", "Asia/Dubai", 230 },
	{ "(GMT+04:00) Baku, Tbilisi, Yerevan", "Asia/Baku", 215 },
	{ "(GMT+04:30) Kabul", "Asia/Kabul", 200 },
	{ "(GMT+05:00) Almaty, Astana", "Asia/Almaty", 200 },
	{ "(GMT+05:00) Islamabad, Karachi, Tashkent", "Asia/Karachi", 210 },
	{ "(GMT+05:30) Chennai, Kolkata, Mumbai, New Delhi", "Asia/Kolkata", 210 },
	{ "(GMT+05:45) Kathmandu", "Asia/Kathmandu", 205 },
	{ "(GMT+06:00) Dhaka", "Asia/Dhaka", 200 },
	{ "(GMT+06:30) Yangon", "Asia/Yangon", 190 },
	{ "(GMT+07:00) Bangkok, Hanoi, Jakarta, Novosibirsk", "Asia/Bangkok", 190 },
	{ "(GMT+08:00) Beijing, Chongqing, Hong Kong, Urumqi", "Asia/Shanghai", 180 },
	{ "(GMT+08:00) Irkutsk, Ulaanbaatar", "Asia/Irkutsk", 180 },
	{ "(GMT+08:00) Kuala Lumpur, Singapore", "Asia/Singapore", 180 },
	{ "(GMT+08:00) Perth", "Australia/Perth", 184 },
	{ "(GMT+08:00) Taipei", "Asia/Taipei", 180 },
	{ "(GMT+09:00) Osaka, Sapporo, Tokyo", "Asia/Tokyo", 167 },
	{ "(GMT+09:00) Seoul", "Asia/Seoul", 176 },
	{ "(GMT+09:00) Yakutsk", "Asia/Yakutsk", 174 },
	{ "(GMT+09:30) Adelaide", "Australia/Adelaide", 167 },
	{ "(GMT+09:30) Darwin", "Australia/Darwin", 173 },
	{ "(GMT+10:00) Brisbane", "Australia/Brisbane", 157 },
	{ "(GMT+10:00) Canberra, Melbourne, Sydney", "Australia/Sydney", 158 },
	{ "(GMT+10:00) Guam, Port Moresby", "Pacific/Guam", 163 },
	{ "(GMT+10:00) Hobart", "Australia/Hobart", 161 },
	{ "(GMT+10:00) Vladivostok", "Asia/Vladivostok", 172 },
	{ "(GMT+11:00) Magadan, Solomon Is., New Caledonia", "Pacific/Noumea", 148 },
	{ "(GMT+12:00) Auckland, Wellington", "Pacific/Auckland", 142 },
	{ "(GMT+12:00) Fiji, Kamchatka, Marshall Is.", "Pacific/Fiji", 139 },
	{ "(GMT+13:00) Nuku'alofa", "Pacific/Tongatapu", 135 },
};
static const int NUM_ZONES = sizeof( g_asZones ) / sizeof( g_asZones[0] );

/* The time zone in force: the one that /etc/localtime points to, or UTC
   without it. -1 for one that is not in the list. */
static int GetSystemZone()
{
	char zLink[256];
	ssize_t nSize = readlink( "/etc/localtime", zLink, sizeof( zLink ) - 1 );

	if( nSize < 0 )
		return( access( "/etc/localtime", F_OK ) == 0 ? -1 : 0 );
	zLink[nSize] = '\0';
	if( strncmp( zLink, ZONEINFO, strlen( ZONEINFO ) ) != 0 )
		return( -1 );
	for( int i = 0; i < NUM_ZONES; i++ )
		if( strcmp( zLink + strlen( ZONEINFO ), g_asZones[i].pzZone ) == 0 )
			return( i );
	return( -1 );
}

/* The time of the program is that of a zone: of the system, with -1 */
static void UseZone( int nZone )
{
	if( nZone < 0 )
		unsetenv( "TZ" );
	else
		setenv( "TZ", g_asZones[nZone].pzZone, 1 );
	tzset();
}

/* 0.6.7's clock, with its hands */
class ClockView : public os::View
{
public:
	ClockView() : os::View( os::Rect(), "clock" )
	{
		m_nHour = m_nMinute = m_nSecond = 0;
	}

	void SetTime( int nHour, int nMinute, int nSecond )
	{
		m_nHour = nHour;
		m_nMinute = nMinute;
		m_nSecond = nSecond;
		Invalidate();
	}

	os::Point GetPreferredSize( bool bLargest ) const
	{
		return( os::Point( 100, 100 ) );
	}

	void Paint( const os::Rect& cUpdateRect )
	{
		os::Rect cBounds = GetBounds();
		float fCenterX = ( cBounds.left + cBounds.right ) / 2;
		float fCenterY = ( cBounds.top + cBounds.bottom ) / 2;
		float fSize = std::min( cBounds.Width() + 1, cBounds.Height() + 1 ) / 2.0f;

		FillRect( cBounds, GetParent()->GetBgColor() );
		SetFgColor( 0, 0, 0 );
		/* a dot each 7.5 degrees, a frame each 30 */
		for( int i = 0; i < 48; i++ )
		{
			float fAngle = ( 7.5f * i * ( float )M_PI ) / 180.0f;
			float x = fCenterX + ( fSize - 2.0f ) * sinf( fAngle );
			float y = fCenterY + ( fSize - 2.0f ) * cosf( fAngle );

			if( i % 4 == 0 )
				DrawFrame( os::Rect( x - 1.0f, y - 1.0f, x + 1.0f, y + 1.0f ), os::FRAME_ETCHED );
			else
				DrawLine( os::Point( x, y ), os::Point( x, y ) );
		}
		Hand( 30.0f * ( m_nHour % 12 + m_nMinute / 60.0f ), fCenterX, fCenterY, fSize / 2.0f );
		Hand( 6.0f * ( m_nMinute + m_nSecond / 60.0f ), fCenterX, fCenterY, fSize / 1.25f );
		Hand( 6.0f * m_nSecond, fCenterX, fCenterY, fSize / 2.5f );
	}

private:
	void Hand( float fDegrees, float fCenterX, float fCenterY, float fLength )
	{
		float fAngle = ( fDegrees * ( float )M_PI ) / 180.0f;

		DrawLine( os::Point( fCenterX, fCenterY ),
				  os::Point( fCenterX + fLength * sinf( fAngle ), fCenterY - fLength * cosf( fAngle ) ) );
	}

	int m_nHour, m_nMinute, m_nSecond;
};

/* A day of 0.6.7's calendar, or the name of a weekday above them. A click on
   a day sends its number. */
class DayView : public os::View, public os::Invoker
{
public:
	DayView( const os::String& cText, bool bHeader, os::Message* pcMessage )
		: os::View( os::Rect(), "day" ), os::Invoker( pcMessage )
	{
		m_cText = cText;
		m_bHeader = bHeader;
		m_bSelected = false;
		m_nDay = 0;
	}

	void SetDay( int nDay, bool bSelected )
	{
		if( nDay == m_nDay && bSelected == m_bSelected )
			return;
		m_nDay = nDay;
		m_bSelected = bSelected;
		m_cText = ( nDay > 0 ) ? os::String().Format( "%d", nDay ) : os::String();
		Invalidate();
	}

	os::Point GetPreferredSize( bool bLargest ) const
	{
		os::font_height sHeight;

		GetFontHeight( &sHeight );
		return( os::Point( GetStringWidth( "MM" ) + 4.0f, ( sHeight.ascender + sHeight.descender ) * 1.5f ) );
	}

	void Paint( const os::Rect& cUpdateRect )
	{
		os::Rect cBounds = GetBounds();
		os::font_height sHeight;
		os::Color32_s sColor = m_bHeader ? GetParent()->GetBgColor() :
			( m_bSelected ? os::Color32_s( 255, 255, 255 ) : get_default_color( os::COL_NORMAL ) );

		GetFontHeight( &sHeight );
		FillRect( cBounds, sColor );
		SetFgColor( 0, 0, 0 );
		SetBgColor( sColor );
		DrawString( os::Point( ( cBounds.Width() + 1.0f - GetStringWidth( m_cText ) ) / 2.0f,
							   ( cBounds.Height() + 1.0f - sHeight.ascender - sHeight.descender ) / 2.0f + sHeight.ascender ),
					m_cText );
	}

	void MouseDown( const os::Point& cPosition, uint32_t nButtons )
	{
		if( m_bHeader || m_nDay == 0 )
			return;
		os::Message cMsg( *GetMessage() );
		cMsg.AddInt32( "day", m_nDay );
		Invoke( &cMsg );
	}

private:
	os::String m_cText;
	bool m_bHeader;
	bool m_bSelected;
	int m_nDay;
};

class DateTimePage : public Page
{
public:
	DateTimePage();
	~DateTimePage();

	void AttachedToWindow();
	void DetachedFromWindow();
	void Shown( bool bVisible );
	void HandleMessage( os::Message* pcMessage );
	void TimerTick( int nID );
	void Undo();
	void Default();
	void Apply();

private:
	enum { M_TIME, M_DAY, M_MONTH, M_YEAR, M_ZONE, M_ASKED };
	enum { TIMER_CLOCK };

	time_t Shown() const;
	void Tick( bool bOn );
	void ShowTime();
	void ShowMap();
	void Change( const struct tm& sShown );
	void PutInForce();
	bool IsEdited( os::View* pcView ) const;

	os::Admin m_cAdmin;
	time_t m_nDifference;		/* of what is shown to the clock, in seconds */
	int m_nZone;				/* shown */
	int m_nSystemZone;
	os::Spinner* m_apcTime[3];	/* hour, minute, second */
	ClockView* m_pcClock;
	os::DropdownMenu* m_pcMonth;
	os::Spinner* m_pcYear;
	DayView* m_apcDays[42];
	os::StringView* m_pcNow;
	os::DropdownMenu* m_pcZone;
	os::ImageView* m_pcMap;
	os::BitmapImage* m_pcWorld;	/* the map as it is in the program */
	os::BitmapImage* m_pcTurned;
	bool m_bTicking;
	bool m_bAsking;				/* the window for the password is open */
};

/* The names follow each other in the catalog, from January and from Sunday */
static os::String MonthName( int nMonth )
{
	return( os::LString( ID_MSG_DATETIME_JANUARY + nMonth ) );
}

static os::String DayName( int nDay, bool bShort )
{
	return( os::LString( ( bShort ? ID_MSG_DATETIME_SU : ID_MSG_DATETIME_SUNDAY ) + nDay ) );
}

static os::Spinner* MakeSpinner( const char* pzName, double vMin, double vMax, int nWidth, int nCode )
{
	os::Spinner* pcSpinner = new os::Spinner( os::Rect(), pzName, 0.0, new os::Message( nCode ) );

	pcSpinner->SetMinMax( vMin, vMax );
	pcSpinner->SetStep( 1.0 );
	pcSpinner->SetFormat( "%.0f" );
	pcSpinner->SetMinPreferredSize( nWidth );
	pcSpinner->SetMaxPreferredSize( nWidth );
	return( pcSpinner );
}

DateTimePage::DateTimePage() : Page( "datetime" )
{
	static const char* apzTime[] = { "hour", "minute", "second" };

	m_nDifference = 0;
	m_nSystemZone = GetSystemZone();
	m_nZone = m_nSystemZone;
	m_bTicking = false;
	m_bAsking = false;

	os::VLayoutNode* pcRoot = new os::VLayoutNode( "datetime_root" );
	pcRoot->SetBorders( os::Rect( 10, 10, 10, 5 ) );
	os::TabView* pcTabs = new os::TabView( os::Rect(), "tabs" );

	/* The time, with the clock, and the date */
	os::LayoutView* pcTimeTab = new os::LayoutView( os::Rect(), "time_date" );
	os::VLayoutNode* pcTimeRoot = new os::VLayoutNode( "time_date_root" );
	pcTimeRoot->SetBorders( os::Rect( 5, 5, 5, 5 ) );
	os::HLayoutNode* pcFrames = new os::HLayoutNode( "frames", 1.0f, pcTimeRoot );

	os::VLayoutNode* pcTime = new os::VLayoutNode( "time" );
	pcTime->SetBorders( os::Rect( 5, 5, 5, 5 ) );
	os::HLayoutNode* pcSpinners = new os::HLayoutNode( "spinners", 0.0f, pcTime );
	for( int i = 0; i < 3; i++ )
	{
		pcSpinners->AddChild( m_apcTime[i] = MakeSpinner( apzTime[i], 0, i == 0 ? 23 : 59, 2, M_TIME ) );
		if( i < 2 )
			pcSpinners->AddChild( new os::HLayoutSpacer( "", 5.0f, 5.0f ) );
	}
	pcTime->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
	pcTime->AddChild( m_pcClock = new ClockView() );
	os::FrameView* pcTimeFrame = new os::FrameView( os::Rect(), "time_frame", MSG_DATETIME_TIME );
	pcTimeFrame->SetRoot( pcTime );
	pcFrames->AddChild( pcTimeFrame );
	pcFrames->AddChild( new os::HLayoutSpacer( "", 10.0f, 10.0f ) );

	os::VLayoutNode* pcDate = new os::VLayoutNode( "date" );
	pcDate->SetBorders( os::Rect( 5, 5, 5, 5 ) );
	os::HLayoutNode* pcMonthYear = new os::HLayoutNode( "month_year", 0.0f, pcDate );
	pcMonthYear->AddChild( m_pcMonth = new os::DropdownMenu( os::Rect(), "month" ) );
	for( int i = 0; i < 12; i++ )
		m_pcMonth->AppendItem( MonthName( i ) );
	m_pcMonth->SetReadOnly( true );
	m_pcMonth->SetSelectionMessage( new os::Message( M_MONTH ) );
	pcMonthYear->AddChild( new os::HLayoutSpacer( "", 5.0f, 5.0f ) );
	/* the years of the battery-backed clock */
	pcMonthYear->AddChild( m_pcYear = MakeSpinner( "year", 1970, 2069, 4, M_YEAR ) );
	pcDate->AddChild( new os::VLayoutSpacer( "", 10.0f, 10.0f ) );
	for( int nRow = 0; nRow < 7; nRow++ )
	{
		os::HLayoutNode* pcRow = new os::HLayoutNode( "week", 0.0f, pcDate );
		for( int nDay = 0; nDay < 7; nDay++ )
		{
			if( nRow == 0 )
				pcRow->AddChild( new DayView( DayName( nDay, true ), true, NULL ) );
			else
				pcRow->AddChild( m_apcDays[( nRow - 1 ) * 7 + nDay] = new DayView( "", false, new os::Message( M_DAY ) ) );
			if( nDay < 6 )
				pcRow->AddChild( new os::HLayoutSpacer( "", 2.0f, 2.0f ) );
		}
		pcDate->AddChild( new os::VLayoutSpacer( "", 2.0f, 2.0f ) );
	}
	os::FrameView* pcDateFrame = new os::FrameView( os::Rect(), "date_frame", MSG_DATETIME_DATE );
	pcDateFrame->SetRoot( pcDate );
	pcFrames->AddChild( pcDateFrame );
	pcTimeRoot->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
	pcTimeRoot->AddChild( m_pcNow = new os::StringView( os::Rect(), "now", "", os::ALIGN_CENTER ) );
	m_pcNow->SetMinPreferredSize( 40 );
	pcTimeTab->SetRoot( pcTimeRoot );
	pcTabs->AppendTab( MSG_DATETIME_TIMEDATE, pcTimeTab );

	/* The time zones, with the map */
	os::LayoutView* pcZoneTab = new os::LayoutView( os::Rect(), "time_zone" );
	os::VLayoutNode* pcZoneRoot = new os::VLayoutNode( "time_zone_root" );
	pcZoneRoot->SetBorders( os::Rect( 5, 5, 5, 5 ) );
	pcZoneRoot->AddChild( m_pcZone = new os::DropdownMenu( os::Rect(), "zone" ), 0.0f );
	for( int i = 0; i < NUM_ZONES; i++ )
		m_pcZone->AppendItem( g_asZones[i].pzName );
	m_pcZone->SetReadOnly( true );
	m_pcZone->SetSelectionMessage( new os::Message( M_ZONE ) );
	pcZoneRoot->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
	os::Resources cResources( os::this_image() );
	os::ResStream* pcStream = cResources.GetResourceStream( "timezone.png" );
	m_pcWorld = new os::BitmapImage( pcStream );
	delete( pcStream );
	m_pcTurned = new os::BitmapImage( *m_pcWorld );
	os::HLayoutNode* pcMapRow = new os::HLayoutNode( "map_row", 0.0f, pcZoneRoot );
	pcMapRow->AddChild( new os::HLayoutSpacer( "" ) );
	pcMapRow->AddChild( m_pcMap = new os::ImageView( os::Rect(), "map", m_pcTurned ), 0.0f );
	pcMapRow->AddChild( new os::HLayoutSpacer( "" ) );
	pcZoneRoot->AddChild( new os::VLayoutSpacer( "" ) );
	pcZoneTab->SetRoot( pcZoneRoot );
	pcTabs->AppendTab( MSG_DATETIME_TIMEZONE, pcZoneTab );

	pcRoot->AddChild( pcTabs );
	SetRoot( pcRoot );

	for( int i = 0; i < 3; i++ )
		m_apcTime[i]->SetTabOrder();
	m_pcMonth->SetTabOrder();
	m_pcYear->SetTabOrder();
	m_pcZone->SetTabOrder();
	UseZone( m_nZone );
	ShowTime();
	ShowMap();
}

DateTimePage::~DateTimePage()
{
	m_pcMap->SetImage( NULL );
	delete( m_pcTurned );
	delete( m_pcWorld );
}

void DateTimePage::AttachedToWindow()
{
	Page::AttachedToWindow();
	for( int i = 0; i < 3; i++ )
		m_apcTime[i]->SetTarget( this );
	m_pcMonth->SetTarget( this );
	m_pcYear->SetTarget( this );
	m_pcZone->SetTarget( this );
	for( int i = 0; i < 42; i++ )
		m_apcDays[i]->SetTarget( this );
	Tick( true );
}

void DateTimePage::DetachedFromWindow()
{
	Tick( false );
	Page::DetachedFromWindow();
}

/* The page shows the time each second while it is shown, and is still while
   another one is */
void DateTimePage::Shown( bool bVisible )
{
	if( bVisible )
		ShowTime();
	Tick( bVisible );
}

void DateTimePage::Tick( bool bOn )
{
	if( bOn && !m_bTicking )
		GetLooper()->AddTimer( this, TIMER_CLOCK, 1000000, false );
	else if( !bOn && m_bTicking )
		GetLooper()->RemoveTimer( this, TIMER_CLOCK );
	m_bTicking = bOn;
}

time_t DateTimePage::Shown() const
{
	return( time( NULL ) + m_nDifference );
}

/* Whether the user types into the view: it is not changed under them */
bool DateTimePage::IsEdited( os::View* pcView ) const
{
	for( os::View* pcFocus = GetWindow() ? GetWindow()->GetFocusChild() : NULL; pcFocus != NULL; pcFocus = pcFocus->GetParent() )
		if( pcFocus == pcView )
			return( true );
	return( false );
}

void DateTimePage::ShowTime()
{
	time_t nShown = Shown();
	struct tm sShown;
	int anTime[3];

	localtime_r( &nShown, &sShown );
	anTime[0] = sShown.tm_hour;
	anTime[1] = sShown.tm_min;
	anTime[2] = sShown.tm_sec;
	for( int i = 0; i < 3; i++ )
		if( !IsEdited( m_apcTime[i] ) && m_apcTime[i]->GetValue().AsInt32() != anTime[i] )
			m_apcTime[i]->SetValue( anTime[i], false );
	m_pcClock->SetTime( sShown.tm_hour, sShown.tm_min, sShown.tm_sec );
	if( m_pcMonth->GetSelection() != sShown.tm_mon )
		m_pcMonth->SetSelection( sShown.tm_mon, false );
	if( !IsEdited( m_pcYear ) && m_pcYear->GetValue().AsInt32() != sShown.tm_year + 1900 )
		m_pcYear->SetValue( sShown.tm_year + 1900, false );

	/* the weeks of the month, from Sunday on */
	struct tm sFirst = sShown;
	sFirst.tm_mday = 1;
	sFirst.tm_hour = 12;
	sFirst.tm_isdst = -1;
	mktime( &sFirst );
	struct tm sNext = sFirst;
	sNext.tm_mon++;
	sNext.tm_isdst = -1;
	mktime( &sNext );
	const int nDays = ( int )( ( mktime( &sNext ) - mktime( &sFirst ) + 43200 ) / 86400 );
	for( int i = 0; i < 42; i++ )
	{
		int nDay = i - sFirst.tm_wday + 1;
		m_apcDays[i]->SetDay( ( nDay >= 1 && nDay <= nDays ) ? nDay : 0, nDay == sShown.tm_mday );
	}

	char zTime[16];
	char zZone[16];
	strftime( zTime, sizeof( zTime ), "%H:%M:%S", &sShown );
	strftime( zZone, sizeof( zZone ), "%Z", &sShown );
	m_pcNow->SetString( os::String().Format( "%s %d %s %d, %s %s", DayName( sShown.tm_wday, false ).c_str(),
						sShown.tm_mday, MonthName( sShown.tm_mon ).c_str(), sShown.tm_year + 1900, zTime, zZone ) );
	if( m_pcZone->GetSelection() != m_nZone )
		m_pcZone->SetSelection( m_nZone, false );
}

/* 0.6.7's map, turned so that the time zone is in the middle, where it is
   coloured */
void DateTimePage::ShowMap()
{
	*m_pcTurned = *m_pcWorld;
	if( m_nZone >= 0 )
	{
		os::Bitmap* pcBitmap = m_pcTurned->LockBitmap();
		uint8_t* pRaster = pcBitmap->LockRaster();
		const int nRow = pcBitmap->GetBytesPerRow();
		const int nWidth = ( int )pcBitmap->GetBounds().Width() + 1;
		const int nHeight = ( int )pcBitmap->GetBounds().Height() + 1;
		const int nTurn = g_asZones[m_nZone].nTurn % nWidth;
		std::vector<uint8_t> cLine( nWidth * 4 );

		/* not the frame of the picture */
		for( int y = 1; y < nHeight - 1; y++ )
		{
			uint8_t* p = pRaster + y * nRow;
			memcpy( &cLine[0], p, nWidth * 4 );
			memcpy( p + nTurn * 4, &cLine[0], ( nWidth - nTurn ) * 4 );
			memcpy( p, &cLine[( nWidth - nTurn ) * 4], nTurn * 4 );
			for( int x = nWidth / 2 - 3; x < nWidth / 2 + 7; x++ )
			{
				int nShade = std::min( p[x * 4] + p[x * 4 + 1] + p[x * 4 + 2], 255 );
				p[x * 4] = 0;
				p[x * 4 + 1] = nShade;
				p[x * 4 + 2] = nShade;
			}
		}
		pcBitmap->UnlockRaster();
		m_pcTurned->UnlockBitmap();
	}
	m_pcMap->SetImage( m_pcTurned );
	m_pcMap->Invalidate();
}

/* The user has changed what is shown to sShown */
void DateTimePage::Change( const struct tm& sShown )
{
	struct tm sNew = sShown;
	sNew.tm_isdst = -1;
	time_t nNew = mktime( &sNew );

	if( nNew != ( time_t )-1 )
		m_nDifference = nNew - time( NULL );
	ShowTime();
}

void DateTimePage::Undo()
{
	m_nDifference = 0;
	m_nSystemZone = GetSystemZone();
	m_nZone = m_nSystemZone;
	UseZone( m_nZone );
	ShowTime();
	ShowMap();
}

void DateTimePage::Default()
{
	m_nDifference = 0;
	m_nZone = 0;
	UseZone( m_nZone );
	ShowTime();
	ShowMap();
}

void DateTimePage::Apply()
{
	if( ( m_nDifference == 0 && m_nZone == m_nSystemZone ) || m_bAsking )
		return;
	if( !m_cAdmin.HasProof() )
	{
		os::AdminDialog* pcDialog = new os::AdminDialog( m_cAdmin, os::Messenger( this, GetLooper() ),
														 new os::Message( M_ASKED ) );
		m_bAsking = true;
		pcDialog->Show();
		pcDialog->MakeFocus();
		return;
	}
	PutInForce();
}

/* The admin service sets what is shown */
void DateTimePage::PutInForce()
{
	int nError = 0;

	if( m_nZone >= 0 && m_nZone != m_nSystemZone && m_cAdmin.SetTimeZone( g_asZones[m_nZone].pzZone ) < 0 )
		nError = errno;
	if( nError == 0 && m_nDifference != 0 )
	{
		struct timespec sNow;
		clock_gettime( CLOCK_REALTIME, &sNow );
		if( m_cAdmin.SetTime( ( ( bigtime_t )sNow.tv_sec + m_nDifference ) * 1000000 + sNow.tv_nsec / 1000 ) < 0 )
			nError = errno;
	}
	/* the service has lost the proof, when it has been started anew */
	if( nError == EACCES && !m_cAdmin.HasProof() )
	{
		Apply();
		return;
	}
	if( nError != 0 )
	{
		os::Alert* pcAlert = new os::Alert( MSG_DATETIME, os::String().Format( MSG_DATETIME_FAILED.c_str(), strerror( nError ) ),
											os::Alert::ALERT_WARNING, 0, MSG_DATETIME_OK.c_str(), NULL );
		pcAlert->Go( new os::Invoker() );
	}
	Undo();
}

void DateTimePage::TimerTick( int nID )
{
	ShowTime();
}

void DateTimePage::HandleMessage( os::Message* pcMessage )
{
	time_t nShown = Shown();
	struct tm sShown;
	int32_t nDay;

	localtime_r( &nShown, &sShown );
	switch( pcMessage->GetCode() )
	{
	case M_TIME:
		sShown.tm_hour = m_apcTime[0]->GetValue().AsInt32();
		sShown.tm_min = m_apcTime[1]->GetValue().AsInt32();
		sShown.tm_sec = m_apcTime[2]->GetValue().AsInt32();
		Change( sShown );
		break;
	case M_DAY:
		if( pcMessage->FindInt32( "day", &nDay ) == 0 )
		{
			sShown.tm_mday = nDay;
			Change( sShown );
		}
		break;
	case M_MONTH:
	case M_YEAR:
	{
		/* the same day, or the last of a shorter month */
		int nWanted = sShown.tm_mday;
		sShown.tm_mon = m_pcMonth->GetSelection();
		sShown.tm_year = m_pcYear->GetValue().AsInt32() - 1900;
		for( sShown.tm_mday = nWanted; sShown.tm_mday > 28; sShown.tm_mday-- )
		{
			struct tm sTry = sShown;
			sTry.tm_isdst = -1;
			mktime( &sTry );
			if( sTry.tm_mday == sShown.tm_mday )
				break;
		}
		Change( sShown );
		break;
	}
	case M_ZONE:
		m_nZone = m_pcZone->GetSelection();
		UseZone( m_nZone );
		ShowTime();
		ShowMap();
		break;
	case M_ASKED:
	{
		bool bProven = false;

		m_bAsking = false;
		if( pcMessage->FindBool( "proven", &bProven ) == 0 && bProven )
			PutInForce();
		break;
	}
	default:
		Page::HandleMessage( pcMessage );
		break;
	}
}

Page* CreateDateTimePage()
{
	return( new DateTimePage() );
}
