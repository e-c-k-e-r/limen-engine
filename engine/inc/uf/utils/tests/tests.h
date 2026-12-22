#pragma once

#include <uf/config.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/memory/key_map.h>
#include <uf/utils/singletons/pre_main.h>
#include <functional>

// unit tests: TEST(Name, { EXPECT_*(...) }) registers at static init
// run with `test [filter]` or UF_UNIT_TESTS=1
#define UF_EXPECT_(OK, KIND, ...) { \
		bool _ok = (OK); \
		uf::unit_test::expect( _ok ); \
		if ( !_ok ) uf::unit_test::fail( FMT_FORMAT("{}:{}: {}", __FILE__, __LINE__, KIND) + FMT_FORMAT(__VA_ARGS__) ); \
	}

#define EXPECT_TRUE(expr) UF_EXPECT_( (expr), "EXPECT_TRUE", "({}) was false", #expr )
#define EXPECT_FALSE(expr) UF_EXPECT_( !(expr), "EXPECT_FALSE", "({}) was true", #expr )
#define EXPECT_EQ(a,b) { auto _a = (a); auto _b = (b); UF_EXPECT_( _a == _b, "EXPECT_EQ", "({}, {}): {} != {}", #a, #b, _a, _b ) }
#define EXPECT_GT(a,b) { auto _a = (a); auto _b = (b); UF_EXPECT_( _a > _b, "EXPECT_GT", "({}, {}): {} <= {}", #a, #b, _a, _b ) }
#define EXPECT_LT(a,b) { auto _a = (a); auto _b = (b); UF_EXPECT_( _a < _b, "EXPECT_LT", "({}, {}): {} >= {}", #a, #b, _a, _b ) }
#define EXPECT_GE(a,b) { auto _a = (a); auto _b = (b); UF_EXPECT_( _a >= _b, "EXPECT_GE", "({}, {}): {} < {}", #a, #b, _a, _b ) }
#define EXPECT_LE(a,b) { auto _a = (a); auto _b = (b); UF_EXPECT_( _a <= _b, "EXPECT_LE", "({}, {}): {} > {}", #a, #b, _a, _b ) }
#define EXPECT_NEAR(a,b,eps) { auto _a = (a); auto _b = (b); auto _eps = (eps); UF_EXPECT_( std::fabs(_a - _b) <= _eps, "EXPECT_NEAR", "({}, {}, {}): {} vs {}", #a, #b, #eps, _a, _b ) }
#define EXPECT_FLOAT_EQ(a,b) { auto _a = (a); auto _b = (b); UF_EXPECT_( std::fabs(_a - _b) <= 1.0e-4f, "EXPECT_FLOAT_EQ", "({}, {}): {} vs {}", #a, #b, _a, _b ) }

#define TEST(name, ...) \
	void TOKEN_PASTE(UNIT_TEST_, name)(){\
		__VA_ARGS__;\
	};\
	static uf::StaticInitialization TOKEN_PASTE(STATIC_INITIALIZATION_, __LINE__)( []{\
		uf::unit_test::add( #name, TOKEN_PASTE(UNIT_TEST_, name) );\
	});\

// one that runs only when `condition` holds as the tests run (what the renderer in use can do, data that is there), skipped otherwise
#define TEST_WHEN(name, condition, ...) \
	void TOKEN_PASTE(UNIT_TEST_, name)(){\
		__VA_ARGS__;\
	};\
	static uf::StaticInitialization TOKEN_PASTE(STATIC_INITIALIZATION_, __LINE__)( []{\
		uf::unit_test::add( #name, TOKEN_PASTE(UNIT_TEST_, name), []{ return bool( condition ); } );\
	});\

namespace uf {
	namespace unit_test {
		void UF_API add( const uf::stl::string& name, void (*function)(), std::function<bool()> when = {} );
		void UF_API expect( bool ok );
		void UF_API fail( const uf::stl::string& message );

		// runs tests whose name contains `filter` (all when empty), returns the report
		uf::stl::string UF_API execute( const uf::stl::string& filter = "", size_t* failed = NULL );
	}
}
