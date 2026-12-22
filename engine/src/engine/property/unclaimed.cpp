// description keys of a scene's entities that nothing claims, logged once as it starts: no JSON at runtime, so every key needs an owner
#include <limen/engine/property/unclaimed.h>
#include <limen/engine/property/property.h>
#include <limen/engine/description/description.h>
#include <limen/engine/settings/settings.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/memory/map.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/singletons/pre_main.h>
#include <limen/utils/io/fmt.h>

#include <algorithm>
#include <mutex>

namespace {
	// engine.debug.properties
	struct Settings {
		bool unclaimed = false;
		bool json = false;
		static const limen::property::Table& properties() {
			using Self = Settings;
			static const auto table = limen::property::table<Self>( "properties", {
				LIMEN_PROPERTY( unclaimed, "unclaimed", "log unclaimed description keys on start (dev)" ),
				LIMEN_PROPERTY( json, "json", "log JSON made as a scene loads" ),
			} );
			return table;
		}
	} settings;
	static limen::StaticInitialization settingsBlock( []{ limen::settings::add( "engine.debug.properties", ::settings ); } );

}

namespace {
	ext::json::Built since; // when the next scene began loading
}
void limen::property::loading() { ::since = ext::json::built(); }

namespace {
	limen::stl::vector<limen::property::Unclaimed>& reports() { static limen::stl::vector<limen::property::Unclaimed> list; return list; }
	// what it was loaded as, else its name
	limen::stl::string nameOf( limen::Entity& scene ) {
		const auto* loadedAs = scene.hasComponent<limen::SceneBehavior::State>() ? &scene.getComponent<limen::SceneBehavior::State>().name : nullptr;
		return loadedAs && !loadedAs->empty() ? *loadedAs : scene.name();
	}
}
limen::property::Unclaimed limen::property::unclaimedIn( limen::Entity& scene ) {
	Unclaimed out;
	out.scene = ::nameOf( scene );
	for ( const auto& [ key, file ] : limen::description::unclaimed() ) out.keys.emplace( key, file );
	return out;
}
const limen::stl::vector<limen::property::Unclaimed>& limen::property::unclaimedOfScenes() { return ::reports(); }

void limen::property::reportUnclaimed( limen::Entity& scene ) {
#if LIMEN_DEV_ENV
	auto report = limen::property::unclaimedIn( scene );
	if ( ::settings.unclaimed ) {
		limen::stl::string text = FMT_FORMAT( "Unclaimed keys as {} started: the descriptions read since say {} keys nothing claims", report.scene, report.keys.size() );
		for ( const auto& [ key, file ] : report.keys ) text += FMT_FORMAT( "\n\t{} ({})", key, file );
		LIMEN_MSG_INFO( "{}", text );
	}
	::reports().emplace_back( std::move( report ) );
#endif
	// any build
	if ( ::settings.json ) {
		const auto now = ext::json::built();
		LIMEN_MSG_INFO( "JSON made as {} loaded: {} allocations, {} parses", ::nameOf( scene ), now.allocations - ::since.allocations, now.parses - ::since.parses );
	}
}
