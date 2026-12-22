// hooks that add or remove hooks while they run, and dispatch racing registration from other threads (`test Hooks`, ASAN / TSAN are the point)
#include <limen/utils/hook/hook.h>
#include <limen/engine/object/object.h>
#include <limen/engine/property/property.h>
#include <limen/utils/tests/tests.h>

#include <atomic>
#include <thread>

namespace {
	// two payloads of one size
	struct Said {
		int32_t count = 0;
		static const limen::property::Table& properties() {
			using Self = Said;
			static const auto table = limen::property::table<Self>( "said", { LIMEN_PROPERTY( count, "count", "how many" ) } );
			return table;
		}
	};
	struct Told {
		float weight = 0;
		static const limen::property::Table& properties() {
			using Self = Told;
			static const auto table = limen::property::table<Self>( "told", { LIMEN_PROPERTY( weight, "weight", "how much" ) } );
			return table;
		}
	};
	static_assert( sizeof( Said ) == sizeof( Told ) );
}

TEST(Hooks_RunInRegistrationOrder, {
	limen::stl::vector<int> order;
	auto a = limen::hook::add( "test:Hooks.Order", [&]{ order.emplace_back( 1 ); } );
	auto b = limen::hook::add( "test:Hooks.Order", [&]{ order.emplace_back( 2 ); } );
	auto c = limen::hook::add( "test:Hooks.Order", [&]{ order.emplace_back( 3 ); } );
	auto results = limen::hook::call( "test:Hooks.Order" );
	EXPECT_EQ( results.size(), 3 );
	EXPECT_EQ( order.size(), 3 );
	if ( order.size() == 3 ) { EXPECT_EQ( order[0], 1 ); EXPECT_EQ( order[1], 2 ); EXPECT_EQ( order[2], 3 ); }
	limen::hook::remove( "test:Hooks.Order", a ); limen::hook::remove( "test:Hooks.Order", b ); limen::hook::remove( "test:Hooks.Order", c );
})

// addHook() used to reallocate the vector a dispatch walks
TEST(Hooks_AddDuringCall, {
	int first = 0, second = 0;
	size_t added = 0;
	auto a = limen::hook::add( "test:Hooks.Add", [&]{ ++first; if ( !added ) added = limen::hook::add( "test:Hooks.Add", [&]{ ++second; } ); } );
	limen::hook::call( "test:Hooks.Add" );
	EXPECT_EQ( first, 1 );
	EXPECT_EQ( second, 0 );
	limen::hook::call( "test:Hooks.Add" );
	EXPECT_EQ( first, 2 );
	EXPECT_EQ( second, 1 );
	limen::hook::remove( "test:Hooks.Add", a ); limen::hook::remove( "test:Hooks.Add", added );
})

TEST(Hooks_RemoveDuringCall, {
	int ranA = 0, ranB = 0, ranC = 0;
	size_t b = 0;
	auto a = limen::hook::add( "test:Hooks.Remove", [&]{ ++ranA; limen::hook::remove( "test:Hooks.Remove", b ); } );
	b = limen::hook::add( "test:Hooks.Remove", [&]{ ++ranB; } );
	auto c = limen::hook::add( "test:Hooks.Remove", [&]{ ++ranC; } );
	limen::hook::call( "test:Hooks.Remove" );
	EXPECT_EQ( ranA, 1 );
	EXPECT_EQ( ranB, 0 );
	EXPECT_EQ( ranC, 1 );
	limen::hook::call( "test:Hooks.Remove" );
	EXPECT_EQ( ranB, 0 );
	EXPECT_EQ( ranC, 2 );
	limen::hook::remove( "test:Hooks.Remove", a ); limen::hook::remove( "test:Hooks.Remove", c );
})

// a muted hook is not called; heard again, a notification (a call that says nothing) it missed meanwhile is said to it once, nothing else is
TEST(Hooks_AMutedHookHearsNothingAndHeardAgainANotificationItMissedOnce, {
	int said = 0, told = 0;
	auto a = limen::hook::add( "test:Hooks.Said", [&]( Said& ){ ++said; } );
	auto b = limen::hook::add( "test:Hooks.Told", [&]{ ++told; } );
	limen::hook::mute( "test:Hooks.Said", a, true );
	limen::hook::mute( "test:Hooks.Told", b, true );
	limen::hook::call( "test:Hooks.Said", Said{} );
	limen::hook::call( "test:Hooks.Told" );
	limen::hook::call( "test:Hooks.Told" );
	EXPECT_EQ( said, 0 );
	EXPECT_EQ( told, 0 );
	limen::hook::mute( "test:Hooks.Said", a, false );
	limen::hook::mute( "test:Hooks.Told", b, false );
	EXPECT_EQ( said, 0 );
	EXPECT_EQ( told, 1 );
	limen::hook::call( "test:Hooks.Said", Said{} );
	limen::hook::call( "test:Hooks.Told" );
	EXPECT_EQ( said, 1 );
	EXPECT_EQ( told, 2 );
	limen::hook::remove( "test:Hooks.Said", a );
	limen::hook::remove( "test:Hooks.Told", b );
})

TEST(Hooks_RemoveSelfDuringCall, {
	int ran = 0;
	size_t self = 0;
	self = limen::hook::add( "test:Hooks.Self", [&]{ ++ran; limen::hook::remove( "test:Hooks.Self", self ); } );
	limen::hook::call( "test:Hooks.Self" );
	limen::hook::call( "test:Hooks.Self" );
	EXPECT_EQ( ran, 1 );
	EXPECT_FALSE( limen::hook::exists( "test:Hooks.Self" ) );
})

TEST(Hooks_NamesGoWhenTheirLastHookDoes, {
	EXPECT_FALSE( limen::hook::exists( "test:Hooks.Names" ) );
	limen::hook::remove( "test:Hooks.Names", 123456789 ); // unknown name / uid: nothing is created
	EXPECT_FALSE( limen::hook::exists( "test:Hooks.Names" ) );
	auto a = limen::hook::add( "test:Hooks.Names", []{} );
	auto b = limen::hook::add( "test:Hooks.Names", []{} );
	EXPECT_TRUE( limen::hook::exists( "test:Hooks.Names" ) );
	limen::hook::remove( "test:Hooks.Names", a );
	EXPECT_TRUE( limen::hook::exists( "test:Hooks.Names" ) );
	limen::hook::remove( "test:Hooks.Names", b );
	EXPECT_FALSE( limen::hook::exists( "test:Hooks.Names" ) );
	EXPECT_EQ( limen::hook::call( "test:Hooks.Names" ).size(), 0 );
})

TEST(Hooks_CallFromInsideAHook, {
	int inner = 0, outer = 0;
	auto a = limen::hook::add( "test:Hooks.Inner", [&]{ ++inner; } );
	auto b = limen::hook::add( "test:Hooks.Outer", [&]{ ++outer; limen::hook::call( "test:Hooks.Inner" ); } );
	limen::hook::call( "test:Hooks.Outer" );
	EXPECT_EQ( outer, 1 );
	EXPECT_EQ( inner, 1 );
	limen::hook::remove( "test:Hooks.Inner", a ); limen::hook::remove( "test:Hooks.Outer", b );
})

// the asset thread dispatches while the main thread adds and removes (no locking at all before)
TEST(Hooks_DispatchWhileOtherThreadsRegister, {
	std::atomic<int> permanentRuns{ 0 };
	auto permanent = limen::hook::add( "test:Hooks.Threads", [&]{ ++permanentRuns; } );
	const int calls = 3000, iterations = 1000;
	std::atomic<bool> go{ false };
	std::thread caller( [&]{ while ( !go ) std::this_thread::yield(); for ( int i = 0; i < calls; ++i ) limen::hook::call( "test:Hooks.Threads" ); } );
	limen::stl::vector<std::thread> churn;
	for ( int t = 0; t < 3; ++t ) churn.emplace_back( [&]{
		while ( !go ) std::this_thread::yield();
		for ( int i = 0; i < iterations; ++i ) {
			auto uid = limen::hook::add( "test:Hooks.Threads", []{} );
			limen::hook::call( "test:Hooks.Threads" );
			limen::hook::remove( "test:Hooks.Threads", uid );
		}
	});
	go = true;
	caller.join();
	for ( auto& thread : churn ) thread.join();
	EXPECT_GE( permanentRuns.load(), calls ); // the churners call too
	limen::hook::remove( "test:Hooks.Threads", permanent );
	EXPECT_FALSE( limen::hook::exists( "test:Hooks.Threads" ) );
})

TEST(Hooks_EntityHookNamesAreTheSameHashAsBefore, {
	const size_t uids[] = { 0, 1, 9, 10, 99, 100, 123456789, 4294967295ull, 18446744073709551615ull };
	for ( size_t uid : uids ) {
		limen::hashed_string base{ limen::stl::string_view( "test:Hooks.Name." ) };
		size_t before = limen::algo::fnv1a( FMT_FORMAT( "{}", uid ), base );
		EXPECT_EQ( (size_t) limen::Object::formatHookName( "test:Hooks.Name.%UID%", uid, false ), before );
	}
})

// matched by type, not size: a payload of another type of the same size reaches none of a name's hooks
TEST(Hooks_TwoTypesOfOneSizeDontCross, {
	int said = 0, counted = -1;
	auto a = limen::hook::add( "test:Hooks.Sized", [&]( Said& payload ){ ++said; counted = payload.count; } );
	EXPECT_EQ( limen::hook::call( "test:Hooks.Sized", Told{ 7.0f } ).size(), 0 );
	EXPECT_EQ( said, 0 );
	limen::hook::call( "test:Hooks.Sized", Said{ 3 } );
	EXPECT_EQ( said, 1 );
	EXPECT_EQ( counted, 3 );
	limen::hook::call( "test:Hooks.Sized" ); // a notification: none of a hook that takes a payload
	EXPECT_EQ( said, 1 );
	limen::hook::remove( "test:Hooks.Sized", a );
})

// a name's payload is its first hook's: a hook of another type, or of nothing, is refused
TEST(Hooks_ASecondTypeForANameIsRefused, {
	int said = 0, told = 0, nothing = 0;
	auto a = limen::hook::add( "test:Hooks.Typed", [&]( Said& ){ ++said; } );
	auto b = limen::hook::add( "test:Hooks.Typed", [&]( Told& ){ ++told; } );
	auto c = limen::hook::add( "test:Hooks.Typed", [&]{ ++nothing; } );
	EXPECT_TRUE( a != 0 );
	EXPECT_EQ( b, 0 );
	EXPECT_EQ( c, 0 );
	const auto payload = limen::hook::payloadOf( "test:Hooks.Typed" );
	EXPECT_TRUE( payload.known );
	EXPECT_TRUE( payload.type.same( limen::hook::typeOf<Said>() ) );
	EXPECT_TRUE( payload.described && payload.described->properties == &Said::properties() );
	limen::hook::call( "test:Hooks.Typed", Said{} );
	EXPECT_EQ( said, 1 );
	EXPECT_EQ( told + nothing, 0 );
	limen::hook::remove( "test:Hooks.Typed", a );
	// its type goes with its last hook
	EXPECT_FALSE( limen::hook::payloadOf( "test:Hooks.Typed" ).known );
	auto d = limen::hook::add( "test:Hooks.Typed", [&]( Told& ){ ++told; } );
	EXPECT_TRUE( d != 0 );
	limen::hook::remove( "test:Hooks.Typed", d );
	// a name of notifications takes no payload
	auto e = limen::hook::add( "test:Hooks.Typed", [&]{ ++nothing; } );
	EXPECT_EQ( limen::hook::add( "test:Hooks.Typed", [&]( Said& ){ ++said; } ), 0 );
	EXPECT_EQ( limen::hook::call( "test:Hooks.Typed", Said{} ).size(), 0 );
	limen::hook::call( "test:Hooks.Typed" );
	EXPECT_EQ( nothing, 1 );
	limen::hook::remove( "test:Hooks.Typed", e );
})

// a declared name has its type before any hook of it, and keeps it without them; made from its table as a script's or the console's payload is
TEST(Hooks_DeclaredBeforeItsHooks, {
	EXPECT_TRUE( limen::hook::declare<Said>( "test:Hooks.Declared" ) );
	EXPECT_TRUE( limen::hook::declare<Said>( "test:Hooks.Declared" ) );
	EXPECT_FALSE( limen::hook::declare<Told>( "test:Hooks.Declared" ) );
	auto payload = limen::hook::payloadOf( "test:Hooks.Declared" );
	EXPECT_TRUE( payload.known && payload.described );
	EXPECT_FALSE( limen::hook::exists( "test:Hooks.Declared" ) );
	if ( payload.described ) {
		auto made = payload.described->make();
		EXPECT_TRUE( made.is<Said>() );
		int heard = 0;
		EXPECT_EQ( limen::hook::add( "test:Hooks.Declared", [&]( Told& ){ ++heard; } ), 0 );
		auto a = limen::hook::add( "test:Hooks.Declared", [&]( Said& said ){ heard = said.count; said.count = 9; } );
		made.get<Said>().count = 4;
		limen::hook::call( "test:Hooks.Declared", made );
		EXPECT_EQ( heard, 4 );
		EXPECT_EQ( made.get<Said>().count, 9 ); // what a hook writes, its caller sees
		limen::hook::remove( "test:Hooks.Declared", a );
		EXPECT_TRUE( limen::hook::payloadOf( "test:Hooks.Declared" ).known );
	}
	EXPECT_TRUE( limen::hook::described( LIMEN_USERDATA_CTTI(Said) ) == payload.described );
})

// a hook of any type (a script's) hears every call, and sets no name's type
TEST(Hooks_AnyTypeHearsEveryPayload, {
	limen::stl::vector<size_t> sizes;
	auto any = limen::hook::add( "test:Hooks.Any", [&]( const pod::Hook::userdata_t& payload ) -> pod::Hook::userdata_t { sizes.emplace_back( payload.size() ); return {}; }, pod::Hook::Type{ .any = true } );
	EXPECT_FALSE( limen::hook::payloadOf( "test:Hooks.Any" ).known );
	limen::hook::call( "test:Hooks.Any" );
	limen::hook::call( "test:Hooks.Any", Said{} );
	auto typed = limen::hook::add( "test:Hooks.Any", [&]( Told& ){} );
	EXPECT_TRUE( typed != 0 );
	limen::hook::call( "test:Hooks.Any", Said{} ); // refused now: its hooks take a Told
	limen::hook::call( "test:Hooks.Any", Told{} );
	EXPECT_EQ( sizes.size(), 3 );
	if ( sizes.size() == 3 ) { EXPECT_EQ( sizes[0], 0 ); EXPECT_EQ( sizes[1], sizeof( Said ) ); EXPECT_EQ( sizes[2], sizeof( Told ) ); }
	limen::hook::remove( "test:Hooks.Any", any ); limen::hook::remove( "test:Hooks.Any", typed );
})
