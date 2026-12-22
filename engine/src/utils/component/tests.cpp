// regression: deleteComponent left the entry so hasComponent stayed true
#include <limen/utils/component/component.h>
#include <limen/engine/object/object.h>
#include <limen/utils/tests/tests.h>

namespace {
	struct ComponentProbe { int value = 7; };
	struct OtherProbe { int value = 1; };
	struct MoveOnlyProbe {
		int value = 7;
		MoveOnlyProbe() = default;
		MoveOnlyProbe( const MoveOnlyProbe& ) = delete;
		MoveOnlyProbe& operator=( const MoveOnlyProbe& ) = delete;
		MoveOnlyProbe( MoveOnlyProbe&& ) = default;
		MoveOnlyProbe& operator=( MoveOnlyProbe&& ) = default;
	};
}

TEST(Component_DeleteRemovesTheEntry, {
	limen::Object o;
	EXPECT_FALSE( o.hasComponent<ComponentProbe>() );
	o.deleteComponent<ComponentProbe>(); // nothing to delete: fine
	o.addComponent<ComponentProbe>().value = 9;
	o.addComponent<OtherProbe>().value = 5;
	EXPECT_TRUE( o.hasComponent<ComponentProbe>() );
	EXPECT_EQ( o.getComponent<ComponentProbe>().value, 9 );
	o.deleteComponent<ComponentProbe>();
	EXPECT_FALSE( o.hasComponent<ComponentProbe>() );
	EXPECT_TRUE( o.hasComponent<OtherProbe>() ); // only that one
	EXPECT_EQ( o.getComponent<OtherProbe>().value, 5 );
	EXPECT_EQ( o.addComponent<ComponentProbe>().value, 7 ); // comes back fresh
})

TEST(Component_MoveOnlyIsConstructedInPlace, {
	limen::Object o;
	auto& probe = o.addComponent<MoveOnlyProbe>();
	EXPECT_EQ( probe.value, 7 );
	probe.value = 9;
	EXPECT_EQ( o.getComponent<MoveOnlyProbe>().value, 9 );
	EXPECT_TRUE( limen::userdata::getTrait( LIMEN_USERDATA_CTTI(MoveOnlyProbe) ).constructor == NULL );

	o.deleteComponent<MoveOnlyProbe>();
	MoveOnlyProbe source;
	source.value = 11;
	auto& moved = o.addComponent<MoveOnlyProbe>( std::move( source ) );
	EXPECT_EQ( moved.value, 11 );
	EXPECT_TRUE( o.hasComponent<MoveOnlyProbe>() );
})
