#include <limen/utils/module/module.h>
#include <limen/utils/init/init.h>
#include <limen/utils/io/console.h>
#include <limen/utils/io/file.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/object/behavior.h>
#include <limen/ext/ext.h>
#include <limen/utils/tests/tests.h>

TEST(Module_AFailedOpenReportsWhy, {
	limen::module::Module module;
	EXPECT_FALSE( module.loaded() );
	EXPECT_FALSE( module.open( "user://tmp/zz_no_such_module." + limen::module::extension() ) );
	EXPECT_FALSE( module.loaded() );
	EXPECT_FALSE( module.error().empty() );
	EXPECT_TRUE( module.symbol( "limen_ext_entry" ) == NULL );
	EXPECT_FALSE( module.unload() ); // not loaded
})

TEST(Module_SymbolBeforeOpenReportsWhy, {
	limen::module::Module module;
	EXPECT_TRUE( module.symbol( "limen_ext_entry" ) == NULL );
	EXPECT_FALSE( module.error().empty() );
})

TEST(Ext_TogglingAMissingAddonIsRefused, {
	EXPECT_FALSE( ext::enable( "zz_no_such_addon" ) );
	EXPECT_FALSE( ext::disable( "zz_no_such_addon" ) );
	EXPECT_FALSE( ext::enabled( "zz_no_such_addon" ) );
	EXPECT_FALSE( ext::unload( "zz_no_such_addon" ) );
})

TEST_WHEN(Module_AFixtureAddonRegistersRunsAndUnloads, !limen::module::extension().empty() && limen::io::exists( "./test_addon." + limen::module::extension() ) && !limen::scene::scenes.empty(), {
	const limen::stl::string path = "./test_addon." + limen::module::extension();
	limen::module::Module module;
	EXPECT_TRUE( module.open( path ) );
	auto* resolve = (const ext::Entry* (*)()) module.symbol( "limen_ext_entry" );
	EXPECT_TRUE( resolve != NULL );
	const auto* entry = resolve();
	EXPECT_TRUE( entry != NULL );
	EXPECT_EQ( entry->version, (uint32_t) 1 );
	EXPECT_TRUE( entry->registerAll != NULL );
	EXPECT_TRUE( entry->initialize != NULL );
	EXPECT_TRUE( entry->tick != NULL );

	auto* tickCount = (int (*)()) module.symbol( "test_addon_tick_count" );
	auto* initCount = (int (*)()) module.symbol( "test_addon_initialize_count" );
	auto* destroyCount = (int (*)()) module.symbol( "test_addon_destroy_count" );
	EXPECT_TRUE( tickCount != NULL );
	EXPECT_TRUE( initCount != NULL );
	EXPECT_TRUE( destroyCount != NULL );
	const int ticksBefore = tickCount(), initsBefore = initCount();

	limen::init::Service service( entry->name );
	entry->registerAll( service );
	auto handle = limen::init::install( std::move( service ) );
	EXPECT_TRUE( handle.valid() );
	EXPECT_TRUE( limen::console::commands.count( "test_addon_cmd" ) > 0 );
	EXPECT_EQ( limen::console::execute( "test_addon_cmd" ), limen::stl::string( "test_addon" ) );

	// a live entity wearing the addon's behavior; disabling must detach it before the module can unload
	auto* behavior = limen::instantiator::behaviorOf( "TestAddonBehavior" );
	EXPECT_TRUE( behavior != NULL );
	const pod::Behavior wearing = *behavior;
	limen::Object entity;
	limen::Scene& scene = limen::scene::current();
	scene.addChild( entity );
	scene.invalidateGraph();
	entity.addBehavior( wearing );
	EXPECT_TRUE( entity.hasBehavior( wearing ) );

	entry->initialize();
	entry->tick();
	entry->tick();
	EXPECT_EQ( initCount(), initsBefore + 1 );
	EXPECT_EQ( tickCount(), ticksBefore + 2 );

	const int destroysBefore = destroyCount();
	EXPECT_TRUE( limen::init::disable( handle ) );
	EXPECT_FALSE( limen::console::commands.count( "test_addon_cmd" ) > 0 );
	EXPECT_FALSE( entity.hasBehavior( wearing ) );
	EXPECT_EQ( destroyCount(), destroysBefore + 1 );
	EXPECT_TRUE( limen::instantiator::behaviorOf( "TestAddonBehavior" ) == NULL );

	scene.removeChild( entity );
	scene.invalidateGraph();
	EXPECT_TRUE( limen::init::enable( handle ) );
	EXPECT_TRUE( limen::console::commands.count( "test_addon_cmd" ) > 0 );
	EXPECT_TRUE( limen::instantiator::behaviorOf( "TestAddonBehavior" ) != NULL );
	EXPECT_TRUE( limen::init::remove( handle ) );
	EXPECT_FALSE( limen::console::commands.count( "test_addon_cmd" ) > 0 );
	EXPECT_TRUE( limen::instantiator::behaviorOf( "TestAddonBehavior" ) == NULL );

	EXPECT_TRUE( module.unload() );
	EXPECT_FALSE( module.loaded() );
})
