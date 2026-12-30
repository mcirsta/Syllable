// cxx_test: the C++ library of our GCC (libstdc++ for i386-linux-musl) on
// Syllable. Strings, containers, an exception thrown through a function, a
// virtual call, a static object built before main(), a thread, and the time
// zones of /usr/share/zoneinfo, which the C library reads too.
#include <cfenv>
#include <chrono>
#include <random>
#include <ctime>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

struct Shape
{
	virtual ~Shape() {}
	virtual int area() const = 0;
};

struct Square : Shape
{
	int side;
	explicit Square( int s ) : side( s ) {}
	int area() const override { return side * side; }
};

static std::string g_built = "not built";

struct Early
{
	Early() { g_built = "built"; }
};

static Early g_early;

static int deep( int n )
{
	if( n == 0 )
		throw std::runtime_error( "from deep" );
	return deep( n - 1 ) + 1;
}

int main()
{
	std::cout << "static object " << g_built << std::endl;

	std::vector<int> v;
	for( int i = 1; i <= 10; ++i )
		v.push_back( i * i );
	int sum = 0;
	for( int x : v )
		sum += x;
	std::cout << "vector sum " << sum << std::endl;

	std::map<std::string, int> m;
	m["three"] = 3;
	m["one"] = 1;
	m["two"] = 2;
	std::string keys;
	for( auto &e : m )
		keys += e.first + ",";
	std::cout << "map keys " << keys << std::endl;

	Square sq( 7 );
	Shape *s = &sq;
	std::cout << "virtual area " << s->area() << std::endl;

	try
	{
		deep( 5 );
		std::cout << "no exception" << std::endl;
	}
	catch( const std::exception &e )
	{
		std::cout << "caught " << e.what() << std::endl;
	}

	// On processors without hardware randomness this must use the OS.
	std::random_device random;
	(void)random();
	if( std::fesetround( FE_DOWNWARD ) )
		return 1;
	int from_thread = 0;
	std::thread t( [&from_thread] {
		if( std::fegetround() == FE_DOWNWARD && !std::fesetround( FE_UPWARD ) )
			from_thread = 42;
	} );
	t.join();
	if( std::fegetround() != FE_DOWNWARD || std::fesetround( FE_TONEAREST ) )
		return 1;
	std::cout << "thread gave " << from_thread << std::endl;

	// the image has no /etc/localtime and the test sets no TZ: UTC
	using namespace std::chrono;
	const sys_seconds noon = sys_days{ year{ 2026 } / July / 1 } + 12h;
	const time_zone *zone = locate_zone( "Europe/Bucharest" );
	const sys_info info = zone->get_info( noon );
	std::cout << "time zones " << ( get_tzdb().version.empty() ? "of no version" : "of a version" )
		  << ", " << zone->name() << " in July " << info.abbrev << " "
		  << duration_cast<minutes>( info.offset ).count() << " min, current "
		  << current_zone()->name() << std::endl;
	setenv( "TZ", "America/New_York", 1 );
	tzset();
	const time_t when = noon.time_since_epoch().count();
	struct tm tm;
	localtime_r( &when, &tm );
	char text[32];
	strftime( text, sizeof( text ), "%H:%M %Z", &tm );
	std::cout << "C library: New York " << text << std::endl;
	return 0;
}
