// regression: deleteComponent left the entry so hasComponent stayed true
#include <limen/utils/component/component.h>
#include <limen/engine/object/object.h>
#include <limen/utils/tests/tests.h>

namespace {
	struct ComponentProbe { int value = 7; };
	struct OtherProbe { int value = 1; };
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
