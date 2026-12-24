#include <limen/utils/time/time.h>
#include <limen/utils/tests/tests.h>

#include <cmath>

// powers of ten are the nearest numbers to them, as written (not std::pow: the Dreamcast's is not correctly rounded)
TEST(Time_ConversionsAgreeWithPow, {
	const double exact[] = { 1e-10, 1e-9, 1e-8, 1e-7, 1e-6, 1e-5, 1e-4, 1e-3, 1e-2, 1e-1, 1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10 };
	const float exactf[] = { 1e-10f, 1e-9f, 1e-8f, 1e-7f, 1e-6f, 1e-5f, 1e-4f, 1e-3f, 1e-2f, 1e-1f, 1e0f, 1e1f, 1e2f, 1e3f, 1e4f, 1e5f, 1e6f, 1e7f, 1e8f, 1e9f, 1e10f };
	for ( int e = -10; e <= 10; ++e ) {
		EXPECT_TRUE( limen::time_detail::pow10d( e ) == exact[e + 10] );
		EXPECT_TRUE( limen::time_detail::pow10f( e ) == exactf[e + 10] );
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
