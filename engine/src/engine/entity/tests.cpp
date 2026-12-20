// entity uids: the uid -> entity index and the check for a pointer that outlived its entity (`test Entity`)
#include <uf/engine/entity/entity.h>
#include <uf/engine/instantiator/instantiator.h>
#include <uf/utils/tests/tests.h>

TEST(Entity_UidIndexFindsLiveEntities, {
	uf::Object a, b;
	EXPECT_TRUE( uf::Entity::find( 0 ) == NULL );
	a.setUid(); b.setUid();
	EXPECT_TRUE( a.getUid() != 0 );
	EXPECT_TRUE( a.getUid() != b.getUid() );
	EXPECT_TRUE( uf::Entity::find( a.getUid() ) == &a );
	EXPECT_TRUE( uf::Entity::find( b.getUid() ) == &b );
	EXPECT_TRUE( uf::Entity::globalFindByUid( a.getUid() ) == &a );
	EXPECT_TRUE( uf::Entity::alive( &a, a.getUid() ) );
	EXPECT_FALSE( uf::Entity::alive( &a, b.getUid() ) );
	EXPECT_FALSE( uf::Entity::alive( &a, 0 ) );
	EXPECT_FALSE( uf::Entity::alive( NULL, a.getUid() ) );
	a.unsetUid(); b.unsetUid();
})

TEST(Entity_UidIsGoneWithItsEntity, {
	uf::Object a;
	a.setUid();
	auto uid = a.getUid();
	auto* pointer = &a;
	a.unsetUid();
	EXPECT_EQ( a.getUid(), 0 );
	EXPECT_TRUE( uf::Entity::find( uid ) == NULL );
	EXPECT_FALSE( uf::Entity::alive( pointer, uid ) );
	// a new entity never takes the old uid, so a stale (pointer, uid) pair can't match
	a.setUid();
	EXPECT_TRUE( a.getUid() != uid );
	EXPECT_FALSE( uf::Entity::alive( pointer, uid ) );
	EXPECT_TRUE( uf::Entity::alive( pointer, a.getUid() ) );
	a.unsetUid();
})

TEST(Entity_SettingAUidTwiceDoesNotLeaveTheOldOne, {
	uf::Object a;
	a.setUid();
	auto first = a.getUid();
	a.setUid();
	EXPECT_TRUE( uf::Entity::find( first ) == NULL );
	EXPECT_TRUE( uf::Entity::find( a.getUid() ) == &a );
	a.unsetUid();
	a.unsetUid(); // twice is fine
})

TEST(Entity_ResolveFollowsTheUidNotTheDanglingPointer, {
	pod::Resolvable<uf::Object> resolvable;
	{
		uf::Object a;
		a.setUid();
		resolvable = a.resolvable<uf::Object>();
		EXPECT_TRUE( &uf::Entity::resolve( resolvable ) == &a );
	}
	EXPECT_TRUE( &uf::Entity::resolve( resolvable ) == &uf::Entity::null.as<uf::Object>() );
	// no uid to go by (never initialized): the pointer is all there is
	uf::Object b;
	auto bare = b.resolvable<uf::Object>();
	EXPECT_TRUE( &uf::Entity::resolve( bare ) == &b );
})

// freed by the collect after the next: the frame it was taken out in may have drawn it (a collect is a frame's)
namespace {
	struct CountsDestroys {};
	size_t destroys = 0, destroyedUid = 0;
	pod::Behavior counting() {
		pod::Behavior b{ .type = TYPE(CountsDestroys), .traits = { .ticks = false, .renders = false } };
		b.destroy = []( uf::Object& self ){ ++::destroys; ::destroyedUid = self.getUid(); };
		return b;
	}
	uf::Object& countedObject() {
		auto& e = uf::instantiator::instantiate<uf::Object>();
		e.setUid();
		e.addBehavior( ::counting() ); // after ObjectBehavior's
		return e;
	}
}
TEST(Entity_ATakenOutEntityIsFreedTheFrameAfter, {
	::destroys = 0;
	auto& a = ::countedObject();
	a.queueDeletion();
	uf::instantiator::collect();
	EXPECT_EQ( ::destroys, 0 );
	uf::instantiator::collect();
	EXPECT_EQ( ::destroys, 1 );
	// everything (the engine's end): what is held and what was just taken out
	auto& b = ::countedObject();
	auto& c = ::countedObject();
	b.queueDeletion();
	uf::instantiator::collect();
	c.queueDeletion();
	c.queueDeletion(); // twice is once
	uf::instantiator::collect( true );
	EXPECT_EQ( ::destroys, 3 );
})

// gone to a lookup when taken out, its uid kept for every behavior's destroy (the first one's used to unset it for the rest)
TEST(Entity_ATakenOutEntityIsNotFoundButKeepsItsUid, {
	auto& a = ::countedObject();
	const auto uid = a.getUid();
	a.queueDeletion();
	EXPECT_TRUE( uf::Entity::find( uid ) == NULL );
	EXPECT_FALSE( uf::Entity::alive( &a, uid ) );
	EXPECT_EQ( a.getUid(), uid );
	::destroyedUid = 0;
	uf::instantiator::collect();
	uf::instantiator::collect();
	EXPECT_EQ( ::destroyedUid, uid );
})

// one freed with what is under it still there (not taken out first): that is taken out too, not destroyed and never freed
TEST(Entity_WhatIsUnderOneFreedIsTakenOutToo, {
	::destroys = 0;
	auto& a = ::countedObject();
	auto& b = ::countedObject();
	a.addChild( b );
	const auto uid = b.getUid();
	uf::instantiator::free( &a );
	EXPECT_EQ( ::destroys, 1 );
	EXPECT_TRUE( uf::Entity::find( uid ) == NULL ); // (taken out)
	uf::instantiator::collect();
	uf::instantiator::collect();
	EXPECT_EQ( ::destroys, 2 );
})

// `new` and `delete` (the editor's camera): destroyed and destructed once, its memory given back once (under ASAN, twice was a use-after-poison)
TEST(Entity_NewAndDeleteDestructOnce, {
	::destroys = 0;
	auto* e = new uf::Object;
	e->setUid();
	e->addBehavior( ::counting() );
	const auto uid = e->getUid();
	delete e;
	EXPECT_EQ( ::destroys, 1 );
	EXPECT_TRUE( uf::Entity::find( uid ) == NULL );
})
