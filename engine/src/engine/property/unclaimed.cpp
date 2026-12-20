// what a scene's entities' descriptions said that nothing claims (no JSON at runtime: every key read after load has an owner), said once as it starts
#include <uf/engine/property/unclaimed.h>
#include <uf/engine/property/property.h>
#include <uf/engine/description/description.h>
#include <uf/engine/settings/settings.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/utils/io/fmt.h>

#include <algorithm>
#include <mutex>

namespace {
	// engine.debug.properties
	struct Settings {
		bool unclaimed = false;
		bool json = false;
		static const uf::property::Table& properties() {
			using Self = Settings;
			static const auto table = uf::property::table<Self>( "properties", {
				UF_PROPERTY( unclaimed, "unclaimed", "log unclaimed description keys on start (dev)" ),
				UF_PROPERTY( json, "json", "log JSON made as a scene loads" ),
			} );
			return table;
		}
	} settings;
	static uf::StaticInitialization settingsBlock( []{ uf::settings::add( "engine.debug.properties", ::settings ); } );

}

namespace {
	ext::json::Built since; // (as the scene that starts next began loading)
}
void uf::property::loading() { ::since = ext::json::built(); }

namespace {
	uf::stl::vector<uf::property::Unclaimed>& kept() { static uf::stl::vector<uf::property::Unclaimed> list; return list; }
	// what it was loaded as, else its name
	uf::stl::string nameOf( uf::Entity& scene ) {
		const auto* said = scene.hasComponent<uf::SceneBehavior::Metadata>() ? &scene.getComponent<uf::SceneBehavior::Metadata>().name : nullptr;
		return said && !said->empty() ? *said : scene.getName();
	}
}
uf::property::Unclaimed uf::property::unclaimedIn( uf::Entity& scene ) {
	Unclaimed out;
	out.scene = ::nameOf( scene );
	const auto look = [&]( uf::Entity* entity ) {
		if ( !entity ) return;
		++out.entities;
	};
	look( &scene );
	scene.process( look );
	// (what the descriptions its entities were made from said that nothing claims, as they were built: each once)
	for ( const auto& [ key, example ] : uf::description::unclaimed() ) {
		auto& seen = out.keys[key];
		if ( !seen.count++ ) seen.example = example;
		++out.saying;
	}
	return out;
}
const uf::stl::vector<uf::property::Unclaimed>& uf::property::unclaimedOfScenes() { return ::kept(); }

void uf::property::reportUnclaimed( uf::Entity& scene ) {
#if UF_DEV_ENV
	auto report = uf::property::unclaimedIn( scene );
	if ( ::settings.unclaimed ) {
		uf::stl::string text = FMT_FORMAT( "Unclaimed keys in {}: its {} entities' descriptions say {} keys nothing claims", report.scene, report.entities, report.keys.size() );
		uf::stl::vector<std::pair<uf::stl::string, Unclaimed::Seen>> sorted( report.keys.begin(), report.keys.end() );
		std::stable_sort( sorted.begin(), sorted.end(), []( const auto& a, const auto& b ) { return a.second.count > b.second.count; } );
		for ( const auto& [ key, seen ] : sorted ) text += FMT_FORMAT( "\n\t{} ({}: {})", key, seen.count, seen.example );
		UF_MSG_INFO( "{}", text );
	}
	::kept().emplace_back( std::move( report ) );
#endif
	// (any build)
	if ( ::settings.json ) {
		const auto now = ext::json::built();
		UF_MSG_INFO( "JSON made as {} loaded: {} allocations, {} parses", ::nameOf( scene ), now.allocations - ::since.allocations, now.parses - ::since.parses );
	}
}
