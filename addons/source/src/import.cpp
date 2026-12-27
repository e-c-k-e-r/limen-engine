#if LIMEN_USE_VALVE
// a Source import's own settings (`graph.valve.*`), registered with the engine's graphs (limen/engine/graph/importer.h)
#include <limen/ext/valve/import.h>
#include <limen/engine/graph/importer.h>
#include <limen/utils/init/init.h>

const limen::property::Table& ext::valve::Import::properties() {
	using Self = ext::valve::Import;
	static const auto table = limen::property::table<Self>( "valve import", {
		LIMEN_PROPERTY( lod, "valve.lod", "model LOD" ),
		LIMEN_PROPERTY( scale, "valve.scale", "model scale; unset = the game's" ),
		LIMEN_PROPERTY( body, "valve.body", "model body group" ),
		LIMEN_PROPERTY( skin, "valve.skin", "model skin" ),
		LIMEN_PROPERTY( skins, "valve.skins", "more skins, each a mesh beside its skin's" ),
		LIMEN_PROPERTY( animations, "valve.animations", "sequences as animations: true = all, or names" ),
		LIMEN_PROPERTY( sequences, "valve.sequences", "sequences used as animations (ragdoll's too)" ),
		LIMEN_PROPERTY( chunkTriangles, "valve.chunks.triangles", "max triangles per world chunk" ),
		LIMEN_PROPERTY( chunkMetres, "valve.chunks.metres", "max world chunk size, metres" ),
		LIMEN_PROPERTY( brush, "valve.brush", "a map's brush model (*N) alone, at its origin; 0 the whole map" ),
	} );
	return table;
}

namespace {
	// an older form: `valve.animations` a name or a list, its sequences
	void upgrade( ext::json::Value& json ) {
		if ( !json.is_object() || !json.contains( "graph" ) || !json["graph"].is_object() ) return;
		auto& graph = json["graph"];
		if ( !graph.contains( "valve" ) || !graph["valve"].is_object() || !graph["valve"].contains( "animations" ) ) return;
		auto& valve = graph["valve"];
		auto& animations = valve["animations"];
		if ( !animations.is_string() && !animations.is_array() ) return;
		if ( !valve.contains( "sequences" ) ) {
			if ( animations.is_string() ) valve["sequences"].emplace_back( animations );
			else valve["sequences"] = animations;
		}
		valve.erase( "animations" );
	}
	static limen::init::Registration importSettings( []{ limen::graph::registerImporterSettings<ext::valve::Import>( &::upgrade ); }, []{ limen::graph::unregisterImporterSettings<ext::valve::Import>(); } );
}
#endif
