// Portal's own (ext::valve::portal, its gun's item): its portals' frames, its gun firing both ways as often as it may, `test Valve_Portal`
#include <limen/ext/valve/portal.h>
#include <limen/ext/valve/items.h>
#include <limen/utils/io/file.h>
#include <limen/utils/tests/tests.h>

// its gun's script gives its first trigger a clip of one round of no ammo (CWeaponPortalgun never spends it): no clip, or the blue fires once
TEST_WHEN(Valve_PortalGunFiresBothWaysWithoutAClip, limen::io::exists( "valve://scripts/weapon_portalgun.txt" ), {
	const auto description = ext::valve::itemDescription( "weapon_portalgun" );
	EXPECT_TRUE( !description.empty() );
	EXPECT_TRUE( description.find( "\"portal\"" ) != limen::stl::string::npos );
	EXPECT_TRUE( description.find( "\"clip\"" ) == limen::stl::string::npos );
})

TEST(Valve_PortalClassesAreItsOwn, {
	for ( const char* classname : { "prop_portal", "func_noportal_volume", "func_portal_bumper", "trigger_portal_cleanser" } ) EXPECT_TRUE( ext::valve::portal::describesClass( classname ) );
	EXPECT_TRUE( !ext::valve::portal::describesClass( "func_door" ) );
	// (Source's asks them first)
	EXPECT_TRUE( ext::valve::describesClass( "prop_portal" ) );
})
