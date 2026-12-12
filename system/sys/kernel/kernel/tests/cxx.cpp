// cxx_test: the C++ library of our GCC (libstdc++ for i386-linux-musl) on
// Syllable. Strings, containers, an exception thrown through a function, a
// virtual call, a static object built before main(), and a thread.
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

	int from_thread = 0;
	std::thread t( [&from_thread] { from_thread = 42; } );
	t.join();
	std::cout << "thread gave " << from_thread << std::endl;
	return 0;
}
