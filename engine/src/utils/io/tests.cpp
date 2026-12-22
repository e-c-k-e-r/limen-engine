// debug log categories toggled at run time, an off one costs a word test
#include <limen/utils/io/fmt.h>
#include <limen/utils/tests/tests.h>

namespace {
	// puts the categories back as they were, whatever the test did
	struct CategoriesGuard {
		uint32_t saved = limen::io::debugCategories;
		~CategoriesGuard() { limen::io::debugCategories = saved; }
	};
	int evaluated = 0;
	int count() { return ++evaluated; }
}

TEST(Log_EveryCategoryIsNamedAndSwitchesOnItsOwn, {
	CategoriesGuard guard;
	EXPECT_TRUE( limen::io::categoryCount() > 0 );
	for ( size_t i = 0; i < limen::io::categoryCount(); ++i ) {
		limen::stl::string name = limen::io::categoryName( i );
		EXPECT_TRUE( !name.empty() );
		limen::io::debugCategories = ~0u;
		EXPECT_TRUE( limen::io::setCategory( name, false ) );
		size_t off = 0;
		for ( size_t j = 0; j < limen::io::categoryCount(); ++j ) off += limen::io::debugCategories & ( 1u << j ) ? 0 : 1;
		EXPECT_EQ( off, (size_t) 1 ); // that one, and no other
		EXPECT_TRUE( limen::io::setCategory( name, true ) );
		EXPECT_EQ( limen::io::debugCategories, ~0u );
	}
})

TEST(Log_AllAndUnknownNames, {
	CategoriesGuard guard;
	EXPECT_TRUE( limen::io::setCategory( "all", false ) );
	EXPECT_EQ( limen::io::debugCategories, 0u );
	EXPECT_TRUE( limen::io::setCategory( "all", true ) );
	EXPECT_EQ( limen::io::debugCategories, ~0u );
	EXPECT_FALSE( limen::io::setCategory( "not a category", false ) );
	EXPECT_EQ( limen::io::debugCategories, ~0u ); // a refused name changes nothing
	EXPECT_TRUE( limen::io::describeCategories().find( "asset=on" ) != limen::stl::string::npos );
	limen::io::setCategory( "asset", false );
	EXPECT_TRUE( limen::io::describeCategories().find( "asset=off" ) != limen::stl::string::npos );
})

TEST(Log_AnOffCategoryDoesNotEvaluateItsArguments, {
	CategoriesGuard guard;
	evaluated = 0;
	limen::io::setCategory( "asset", false );
	LIMEN_MSG_DEBUG_IN(Asset, "never built {}", count());
	EXPECT_EQ( evaluated, 0 );
	limen::io::setCategory( "asset", true );
	LIMEN_MSG_DEBUG_IN(Asset, "built once {}", count());
	EXPECT_EQ( evaluated, 1 );
	limen::io::setCategory( "all", false );
	LIMEN_MSG_DEBUG("uncategorised is a category too {}", count());
	EXPECT_EQ( evaluated, 1 );
})
