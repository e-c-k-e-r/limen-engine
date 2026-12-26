#pragma once

#include <limen/config.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/memory/key_map.h>
#include <limen/utils/init/init.h>
#include <functional>

// unit tests: TEST(Name, { EXPECT_*(...) }) registers at static init, and is taken out as its module closes
// run with `test [filter]` or LIMEN_UNIT_TESTS=1
#define LIMEN_EXPECT_(OK, KIND, ...) { \
		bool _ok = (OK); \
		limen::unit_test::expect( _ok ); \
		if ( !_ok ) limen::unit_test::fail( FMT_FORMAT("{}:{}: {}", __FILE__, __LINE__, KIND) + FMT_FORMAT(__VA_ARGS__) ); \
	}

#define EXPECT_TRUE(expr) LIMEN_EXPECT_( (expr), "EXPECT_TRUE", "({}) was false", #expr )
#define EXPECT_FALSE(expr) LIMEN_EXPECT_( !(expr), "EXPECT_FALSE", "({}) was true", #expr )
#define EXPECT_EQ(a,b) { auto _a = (a); auto _b = (b); LIMEN_EXPECT_( _a == _b, "EXPECT_EQ", "({}, {}): {} != {}", #a, #b, _a, _b ) }
#define EXPECT_GT(a,b) { auto _a = (a); auto _b = (b); LIMEN_EXPECT_( _a > _b, "EXPECT_GT", "({}, {}): {} <= {}", #a, #b, _a, _b ) }
#define EXPECT_LT(a,b) { auto _a = (a); auto _b = (b); LIMEN_EXPECT_( _a < _b, "EXPECT_LT", "({}, {}): {} >= {}", #a, #b, _a, _b ) }
#define EXPECT_GE(a,b) { auto _a = (a); auto _b = (b); LIMEN_EXPECT_( _a >= _b, "EXPECT_GE", "({}, {}): {} < {}", #a, #b, _a, _b ) }
#define EXPECT_LE(a,b) { auto _a = (a); auto _b = (b); LIMEN_EXPECT_( _a <= _b, "EXPECT_LE", "({}, {}): {} > {}", #a, #b, _a, _b ) }
#define EXPECT_NEAR(a,b,eps) { auto _a = (a); auto _b = (b); auto _eps = (eps); LIMEN_EXPECT_( std::fabs(_a - _b) <= _eps, "EXPECT_NEAR", "({}, {}, {}): {} vs {}", #a, #b, #eps, _a, _b ) }
#define EXPECT_FLOAT_EQ(a,b) { auto _a = (a); auto _b = (b); LIMEN_EXPECT_( std::fabs(_a - _b) <= 1.0e-4f, "EXPECT_FLOAT_EQ", "({}, {}): {} vs {}", #a, #b, _a, _b ) }

#define TEST(name, ...) \
	void TOKEN_PASTE(UNIT_TEST_, name)(){\
		__VA_ARGS__;\
	};\
	static limen::init::Registration TOKEN_PASTE(STATIC_INITIALIZATION_, __LINE__)( []{\
		limen::unit_test::add( #name, TOKEN_PASTE(UNIT_TEST_, name) );\
	}, []{ limen::unit_test::remove( #name ); });\

// one that runs only when `condition` holds as the tests run (what the renderer in use can do, data that is there), skipped otherwise
#define TEST_WHEN(name, condition, ...) \
	void TOKEN_PASTE(UNIT_TEST_, name)(){\
		__VA_ARGS__;\
	};\
	static limen::init::Registration TOKEN_PASTE(STATIC_INITIALIZATION_, __LINE__)( []{\
		limen::unit_test::add( #name, TOKEN_PASTE(UNIT_TEST_, name), []{ return bool( condition ); } );\
	}, []{ limen::unit_test::remove( #name ); });\

namespace limen {
	namespace unit_test {
		void LIMEN_API add( const limen::stl::string& name, void (*function)(), std::function<bool()> when = {} );
		void LIMEN_API remove( const limen::stl::string& name ); // (a module's, as it closes)
		void LIMEN_API expect( bool ok );
		void LIMEN_API fail( const limen::stl::string& message );

		// runs tests whose name contains `filter` (all when empty), returns the report; `trace` logs each one's name as it starts (a console-less
		// run's crash is then the last named)
		limen::stl::string LIMEN_API execute( const limen::stl::string& filter = "", size_t* failed = NULL, bool trace = false );

		// user://tmp/ takes files and folders, what a test writing its own files needs (not the Dreamcast's: its user:// is its disc)
		bool LIMEN_API writable();
	}
}
