// fixture addon built by the Makefile's test_addon target; the suite loads it through limen::module and init::Service
#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/asset/asset.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/utils/image/image.h>
#include <limen/utils/init/init.h>
#include <limen/utils/io/console.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/tests/tests.h>

#include <cstdint>
#include <cstdio>

namespace TestAddon {
	struct State : pod::Behavior::State {};
}

namespace {
	int initializes = 0;
	int ticks = 0;
	int destroys = 0;
	void behaviorDestroy( limen::Object& ) { ++destroys; }
	void registerAll( limen::init::Service& service ) {
	#if LIMEN_ENV_DREAMCAST
		LIMEN_MSG_INFO( "test_addon: registerAll" );
	#endif
		service.add(
			[]{ limen::console::registerCommand( "test_addon_cmd", "fixture addon", []()->limen::stl::string{ return limen::stl::string( "test_addon" ); } ); },
			[]{ limen::console::unregisterCommand( "test_addon_cmd" ); } );
		service.add(
			[]{
				limen::instantiator::registerBehavior( "TestAddonBehavior", pod::Behavior{
					.type = TYPE( TestAddon::State ),
					.traits = { .ticks = false, .renders = false },
					.destroy = &behaviorDestroy,
				} );
			},
			[]{ limen::instantiator::unregisterBehavior( "TestAddonBehavior" ); } );
	}
	void initialize() {
		++initializes;
	#if LIMEN_ENV_DREAMCAST
		LIMEN_MSG_INFO( "test_addon: initialize" );
	#endif
	}
	void tick() {
		++ticks;
	#if LIMEN_ENV_DREAMCAST
		if ( ticks == 1 ) LIMEN_MSG_INFO( "test_addon: tick" );
	#endif
	}
	void terminate() { std::fprintf( stderr, "[test_addon] init=%d ticks=%d destroys=%d\n", initializes, ticks, destroys ); }
}

// what it registers as it opens, undone as it closes (else it can't be unloaded): a test, and a loader
TEST(TestAddon_ItsOwnTestIsThereWhileItIsLoaded, { EXPECT_TRUE( limen::asset::loaderOf( "x.zz_test_addon" ) != NULL ); })
static limen::init::Registration ownLoader( []{
	limen::asset::registerLoader<pod::Image>( limen::asset::Type::IMAGE, { "zz_test_addon" }, []( pod::Image&, limen::asset::Payload& ){ return false; } );
}, []{ limen::asset::unregisterLoader( { "zz_test_addon" }, TYPE_HASH( pod::Image ) ); } );

extern "C" LIMEN_MODULE_EXPORT const ext::Entry* limen_ext_entry() {
	static ext::Entry entry;
	entry.version = 1;
	entry.name = "test_addon";
	entry.registerAll = &registerAll;
	entry.initialize = &initialize;
	entry.tick = &tick;
	entry.terminate = &terminate;
	return &entry;
}
extern "C" LIMEN_MODULE_EXPORT int test_addon_tick_count() { return ticks; }
extern "C" LIMEN_MODULE_EXPORT int test_addon_initialize_count() { return initializes; }
extern "C" LIMEN_MODULE_EXPORT int test_addon_destroy_count() { return destroys; }
