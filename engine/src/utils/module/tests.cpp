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

namespace {
	// the fixture library beside the program (the PC's bin/, the disc's root): the path its loader opens, and the URI to look for it at
	limen::stl::string fixtureFile() {
	#if LIMEN_ENV_DREAMCAST
		return "/cd/test_addon.elf";
	#else
		return "./test_addon." + limen::module::extension();
	#endif
	}
	limen::stl::string fixtureUri() {
	#if LIMEN_ENV_DREAMCAST
		return "sys://cd/test_addon.elf";
	#else
		return ::fixtureFile();
	#endif
	}
}

TEST_WHEN(Module_AFixtureAddonRegistersRunsAndUnloads, !limen::module::extension().empty() && limen::io::exists( ::fixtureUri() ) && !limen::scene::scenes.empty(), {
	limen::module::Module module;
	EXPECT_TRUE( module.open( ::fixtureFile() ) );
	auto* resolve = (const ext::Entry* (*)()) module.symbol( "limen_ext_entry" );
	EXPECT_TRUE( resolve != NULL );
	if ( !resolve ) { module.unload(); return; }
	const auto* entry = resolve();
	EXPECT_TRUE( entry != NULL );
	if ( !entry ) { module.unload(); return; }
	EXPECT_EQ( entry->version, (uint32_t) 1 );
	EXPECT_TRUE( entry->registerAll != NULL );
	EXPECT_TRUE( entry->initialize != NULL );
	EXPECT_TRUE( entry->tick != NULL );

	// its counters (the Dreamcast's addon wrapper exports the entry alone: they are not looked up there)
	auto* tickCount = (int (*)()) module.symbol( "test_addon_tick_count" );
	auto* initCount = (int (*)()) module.symbol( "test_addon_initialize_count" );
	auto* destroyCount = (int (*)()) module.symbol( "test_addon_destroy_count" );
#if !LIMEN_ENV_DREAMCAST
	EXPECT_TRUE( tickCount != NULL );
	EXPECT_TRUE( initCount != NULL );
	EXPECT_TRUE( destroyCount != NULL );
#endif
	const bool counted = tickCount && initCount && destroyCount;
	const int ticksBefore = counted ? tickCount() : 0, initsBefore = counted ? initCount() : 0;

	limen::init::Service service( entry->name );
	entry->registerAll( service );
	auto handle = limen::init::install( std::move( service ) );
	EXPECT_TRUE( handle.valid() );
	EXPECT_TRUE( limen::console::commands.count( "test_addon_cmd" ) > 0 );
	EXPECT_EQ( limen::console::execute( "test_addon_cmd" ), limen::stl::string( "test_addon" ) );

	// a live entity wearing the addon's behavior; disabling must detach it before the module can unload
	auto* behavior = limen::instantiator::behaviorOf( "TestAddonBehavior" );
	EXPECT_TRUE( behavior != NULL );
	if ( !behavior ) { limen::init::remove( handle ); module.unload(); return; }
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
	if ( counted ) EXPECT_EQ( initCount(), initsBefore + 1 );
	if ( counted ) EXPECT_EQ( tickCount(), ticksBefore + 2 );

	const int destroysBefore = counted ? destroyCount() : 0;
	EXPECT_TRUE( limen::init::disable( handle ) );
	EXPECT_FALSE( limen::console::commands.count( "test_addon_cmd" ) > 0 );
	EXPECT_FALSE( entity.hasBehavior( wearing ) );
	if ( counted ) EXPECT_EQ( destroyCount(), destroysBefore + 1 );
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

// a native library loads and registers into the engine through its entry: on the Dreamcast its symbols resolve through what the disc has, the
// program's table of them or (a disc built with DC_ADDONS=all) limen.syms
TEST_WHEN(Module_TheFixtureLibraryLoadsAndRegistersIntoTheEngine, !limen::module::extension().empty() && limen::io::exists( ::fixtureUri() ), {
	limen::module::Module module;
	EXPECT_TRUE( module.open( ::fixtureFile() ) );
	auto* resolve = (const ext::Entry* (*)()) module.symbol( "limen_ext_entry" );
	EXPECT_TRUE( resolve != NULL );
	const auto* entry = resolve ? resolve() : NULL;
	EXPECT_TRUE( entry != NULL && entry->registerAll != NULL );
	if ( !entry || !entry->registerAll ) { module.unload(); return; }
	limen::init::Service service( "test:Module.Fixture" );
	entry->registerAll( service );
	auto handle = limen::init::install( std::move( service ) );
	EXPECT_TRUE( handle.valid() );
	EXPECT_EQ( limen::console::execute( "test_addon_cmd" ), limen::stl::string( "test_addon" ) );
	EXPECT_TRUE( limen::instantiator::behaviorOf( "TestAddonBehavior" ) != NULL );
	EXPECT_TRUE( limen::init::remove( handle ) );
	EXPECT_FALSE( limen::console::commands.count( "test_addon_cmd" ) > 0 );
	EXPECT_TRUE( module.unload() );
})

// the engine's symbols as a file of its link lists them (a Dreamcast disc's limen.syms): read in place, ended by { NULL, 0 }; another link's,
// or not such a file, refused
TEST(Module_ASymbolFileIsReadForItsOwnLinkOnly, {
	const limen::stl::string file = "limen-symbols 1a2b3c4d\n8c010000 main\n8c0abc10 _ZN5limen4init3runEv\n";
	limen::stl::vector<uint8_t> text( file.begin(), file.end() );
	limen::stl::vector<pod::ModuleSymbol> table;
	EXPECT_TRUE( limen::module::readSymbols( text, 0x1a2b3c4d, table ) );
	EXPECT_EQ( table.size(), (size_t) 3 );
	EXPECT_TRUE( table.size() == 3 && limen::stl::string( table[0].name ) == "main" && table[0].address == 0x8c010000 );
	EXPECT_TRUE( table.size() == 3 && limen::stl::string( table[1].name ) == "_ZN5limen4init3runEv" && table[1].address == 0x8c0abc10 );
	EXPECT_TRUE( table.size() == 3 && table[2].name == NULL && table[2].address == 0 );

	limen::stl::vector<uint8_t> another( file.begin(), file.end() );
	EXPECT_FALSE( limen::module::readSymbols( another, 0x1a2b3c4e, table ) );
	const limen::stl::string notOne = "main 8c010000\n";
	limen::stl::vector<uint8_t> other( notOne.begin(), notOne.end() );
	EXPECT_FALSE( limen::module::readSymbols( other, 0x1a2b3c4d, table ) );
})
