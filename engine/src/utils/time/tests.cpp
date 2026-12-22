#include <limen/utils/time/time.h>
#include <limen/utils/tests/tests.h>

#include <cmath>

TEST(Time_ConversionsAgreeWithPow, {
	for ( int e = -10; e <= 10; ++e ) {
		EXPECT_TRUE( limen::time_detail::pow10d( e ) == std::pow( (int) 10, e ) );
		EXPECT_TRUE( limen::time_detail::pow10f( e ) == std::pow( 10.0f, (float) e ) );
	}
	// outside the table the answer is still right
	EXPECT_NEAR( limen::time_detail::pow10d( 12 ), 1.0e12, 1.0e-3 );
	EXPECT_NEAR( limen::time_detail::pow10d( -12 ), 1.0e-12, 1.0e-24 );
})

TEST(Time_UnitsConvertBetweenEachOther, {
	pod::Time<long long> ns( 3000000, pod::Time<long long>::nanoseconds );
	EXPECT_EQ( ns.asMicroseconds(), 3000 );
	EXPECT_EQ( ns.asMilliseconds(), 3 );
	EXPECT_EQ( ns.asSeconds(), 0 );
	EXPECT_EQ( ns.asNanoseconds(), 3000000 );
	EXPECT_NEAR( ns.asFloat(), 0.003f, 1.0e-6f );
	EXPECT_NEAR( ns.asDouble(), 0.003, 1.0e-9 );

	pod::Time<long long> s( 2, pod::Time<long long>::seconds );
	EXPECT_EQ( s.asMilliseconds(), 2000 );
	EXPECT_EQ( s.asMicroseconds(), 2000000 );
	EXPECT_EQ( s.asNanoseconds(), 2000000000 );
})
