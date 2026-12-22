// regression tests for removeBehavior and unbind
#include <uf/engine/behavior/behavior.h>
#include <uf/engine/instantiator/instantiator.h>
#include <uf/utils/tests/tests.h>

namespace {
	struct BehaviorA {}; struct BehaviorB {}; struct BehaviorC {};
	void nothing( uf::Object& ) {}
	pod::Behavior make( TYPE_INDEX_T type, bool ticks = true, uf::stl::string thread = "" ) {
		pod::Behavior behavior;
		behavior.type = type;
		behavior.traits.ticks = ticks;
		behavior.traits.thread = thread;
		behavior.initialize = behavior.tick = behavior.render = behavior.destroy = &nothing;
		return behavior;
	}
}

TEST(Behaviors_AddIsIdempotentPerType, {
	uf::Object o;
	const size_t base = o.getBehaviors().size(); // an object comes with its own
	auto a = make( TYPE(BehaviorA) );
	o.addBehavior( a ); o.addBehavior( a );
	EXPECT_EQ( o.getBehaviors().size(), base + 1 );
	EXPECT_TRUE( o.hasBehavior( a ) );
	EXPECT_FALSE( o.hasBehavior( make( TYPE(BehaviorB) ) ) );
})

TEST(Behaviors_RemoveRemovesTheOneAskedFor, {
	uf::Object o;
	const size_t base = o.getBehaviors().size();
	auto a = make( TYPE(BehaviorA) ), b = make( TYPE(BehaviorB) ), c = make( TYPE(BehaviorC) );
	o.addBehavior( a ); o.addBehavior( b ); o.addBehavior( c );
	EXPECT_EQ( o.getBehaviors().size(), base + 3 );
	o.removeBehavior( b );
	EXPECT_EQ( o.getBehaviors().size(), base + 2 );
	EXPECT_TRUE( o.hasBehavior( a ) );
	EXPECT_FALSE( o.hasBehavior( b ) );
	EXPECT_TRUE( o.hasBehavior( c ) );
	o.removeBehavior( b ); // already gone: nothing else goes with it
	EXPECT_EQ( o.getBehaviors().size(), base + 2 );
	o.removeBehavior( c );
	EXPECT_TRUE( o.hasBehavior( a ) );
	EXPECT_EQ( o.getBehaviors().size(), base + 1 );
})

TEST(Behaviors_RemoveRebuildsTheTickGraph, {
	uf::Object o;
	const size_t serialBase = o.getGraph().tick.serial.size(), parallelBase = o.getGraph().tick.parallel.size(), initializeBase = o.getGraph().initialize.size();
	auto serial = make( TYPE(BehaviorA), true, "" ), parallel = make( TYPE(BehaviorB), true, "async" ), quiet = make( TYPE(BehaviorC), false );
	o.addBehavior( serial ); o.addBehavior( parallel ); o.addBehavior( quiet );
	EXPECT_EQ( o.getGraph().tick.serial.size(), serialBase + 1 );
	EXPECT_EQ( o.getGraph().tick.parallel.size(), parallelBase + 1 );
	EXPECT_EQ( o.getGraph().initialize.size(), initializeBase + 3 );
	o.removeBehavior( parallel );
	EXPECT_EQ( o.getGraph().tick.serial.size(), serialBase + 1 );
	EXPECT_EQ( o.getGraph().tick.parallel.size(), parallelBase );
	EXPECT_EQ( o.getGraph().initialize.size(), initializeBase + 2 );
})

TEST(Instantiator_UnbindOfAnUnknownNameInsertsNothing, {
	uf::Object o;
	auto before = uf::instantiator::behaviorCount();
	uf::instantiator::detach( "test:Behaviors.NobodyRegisteredThis", o );
	EXPECT_EQ( uf::instantiator::behaviorCount(), before );
	EXPECT_TRUE( uf::instantiator::behaviorOf( "test:Behaviors.NobodyRegisteredThis" ) == nullptr );
})

// a name's type is looked up, not walked to; a type named again is no longer found by its old name
TEST(Instantiator_NamedTypesAreFoundByName, {
	uf::instantiator::NamedTypes<int> types;
	types.add<BehaviorA>( "a", 1 );
	types.add<BehaviorB>( "b", 2 );
	EXPECT_TRUE( types.has( "a" ) && types.has( "b" ) );
	EXPECT_FALSE( types.has( "c" ) );
	EXPECT_TRUE( types.getType( "b" ) == TYPE(BehaviorB) );
	EXPECT_EQ( types.get( "a" ), 1 );
	types.add<BehaviorA>( "renamed", 3 );
	EXPECT_TRUE( types.has( "renamed" ) );
	EXPECT_FALSE( types.has( "a" ) );
	EXPECT_TRUE( types.getType( "renamed" ) == TYPE(BehaviorA) );
})
