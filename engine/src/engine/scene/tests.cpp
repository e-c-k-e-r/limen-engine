#include <limen/engine/scene/awake.h>
#include <limen/engine/object/object.h>
#include <limen/utils/tests/tests.h>

namespace {
	typedef limen::stl::vector<uint32_t> Entries;
	limen::stl::vector<const limen::Component::WakeToken*> tokensOf( limen::Object& a, limen::Object& b, limen::Object& c ) {
		return { a.wakeBlock(), b.wakeBlock(), c.wakeBlock() };
	}
	bool sleepingAt0( limen::Object& o ) { return o.sleeping( 0 ); }
}

TEST(Awake_AParkedEntityIsNotVisitedUntilItIsWoken, {
	limen::scene::Awake awake;
	limen::Object a, b, c;
	awake.reset( tokensOf( a, b, c ) );
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 1, 2 } ) );

	a.sleepAt( 0, a.wakeToken() ); c.sleepAt( 0, c.wakeToken() ); // a and c have nothing to do, b does
	limen::Object* objects[] = { &a, &b, &c };
	awake.park( [&]( size_t i ){ return sleepingAt0( *objects[i] ); } );
	EXPECT_TRUE( awake.entries() == (Entries{ 1 } ) );

	awake.drain();
	EXPECT_TRUE( awake.entries() == (Entries{ 1 } ) ); // nothing was woken

	c.wake();
	awake.drain();
	EXPECT_TRUE( awake.entries() == (Entries{ 1, 2 } ) );
	a.wake();
	awake.drain();
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 1, 2 } ) );
})

TEST(Awake_WakingAnEntityThatIsNotParkedQueuesNothing, {
	limen::scene::Awake awake;
	limen::Object a, b, c;
	awake.reset( tokensOf( a, b, c ) );
	b.wake(); b.wake();
	awake.drain();
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 1, 2 } ) );
})

TEST(Awake_AnEntityWokenTwiceWhileParkedIsListedOnce, {
	limen::scene::Awake awake;
	limen::Object a, b, c;
	awake.reset( tokensOf( a, b, c ) );
	b.sleepAt( 0, b.wakeToken() );
	limen::Object* objects[] = { &a, &b, &c };
	awake.park( [&]( size_t i ){ return sleepingAt0( *objects[i] ); } );
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 2 } ) );
	b.wake(); b.wake(); b.wake();
	awake.drain();
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 1, 2 } ) );
})

// a wake between the asleep check and the park is missed by both
TEST(Awake_AWakeBetweenTheCheckAndTheParkKeepsTheEntityOnTheList, {
	limen::scene::Awake awake;
	limen::Object a, b, c;
	awake.reset( tokensOf( a, b, c ) );
	a.sleepAt( 0, a.wakeToken() );
	limen::Object* objects[] = { &a, &b, &c };
	bool woke = false;
	awake.park( [&]( size_t i ){
		bool asleep = sleepingAt0( *objects[i] );
		if ( i == 0 && asleep && !woke ) { woke = true; a.wake(); } // after the first look, before the park
		return asleep;
	} );
	EXPECT_TRUE( woke );
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 1, 2 } ) );
	EXPECT_TRUE( a.wakeBlock()->parkedIn.load() == NULL );
	awake.drain();
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 1, 2 } ) );
})

TEST(Awake_AnEntityDestroyedWhileParkedLeavesTheQueue, {
	limen::scene::Awake awake;
	limen::Object a, c;
	{
		limen::Object b;
		awake.reset( tokensOf( a, b, c ) );
		b.sleepAt( 0, b.wakeToken() );
		limen::Object* objects[] = { &a, &b, &c };
		awake.park( [&]( size_t i ){ return sleepingAt0( *objects[i] ); } );
		b.wake(); // queued...
	} // ...and gone before the scheduler looks
	awake.drain();
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 2 } ) );
})

TEST(Awake_StartingOverForgetsTheOldList, {
	limen::scene::Awake awake;
	limen::Object a, b, c;
	awake.reset( tokensOf( a, b, c ) );
	a.sleepAt( 0, a.wakeToken() );
	limen::Object* objects[] = { &a, &b, &c };
	awake.park( [&]( size_t i ){ return sleepingAt0( *objects[i] ); } );
	a.wake(); // queued under the old list
	awake.reset( tokensOf( c, b, a ) );
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 1, 2 } ) );
	EXPECT_TRUE( a.wakeBlock()->parkedIn.load() == NULL );
	awake.drain();
	EXPECT_TRUE( awake.entries() == (Entries{ 0, 1, 2 } ) );
})

// a frozen entity is not ticked whatever wakes it (`test Freeze`)
TEST(Freeze_AnEntityIsFrozenUntilItIsThawedAndThawingWakesIt, {
	limen::Object a;
	EXPECT_FALSE( a.frozen() );
	const uint32_t token = a.wakeToken();
	a.freeze();
	EXPECT_TRUE( a.frozen() );
	EXPECT_EQ( a.wakeToken(), token );
	a.wake();
	EXPECT_TRUE( a.frozen() ); // a wake does not thaw
	const uint32_t woken = a.wakeToken();
	a.freeze( false );
	EXPECT_FALSE( a.frozen() );
	EXPECT_TRUE( a.wakeToken() != woken ); // thawing does: it takes up where it was
	limen::Object b;
	EXPECT_FALSE( b.frozen() );
})
