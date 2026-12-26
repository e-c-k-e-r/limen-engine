// a graph exported on request, the editor's Export: read again from its source with the exporter on, into a store of its own
#include <limen/engine/graph/graph.h>
#include <limen/engine/description/description.h>
#include <limen/engine/asset/asset.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/string/ext.h>

#include <algorithm>

limen::stl::vector<limen::stl::string> limen::graph::sourcesOf( limen::Object& entity ) {
	limen::stl::vector<limen::stl::string> sources;
	const auto* origin = limen::description::originOf( entity );
	if ( !origin || !origin->description ) return sources;
	for ( const auto* link : origin->description->chain() ) for ( const auto& asset : link->assets ) {
		const auto& uri = asset.uri;
		const auto extension = limen::string::lowercase( limen::io::extension( uri, -1 ) );
		if ( extension == LIMEN_PACK_EXTENSION || limen::io::filename( uri ).starts_with( "graph." ) ) continue; // already an export
		const auto* loader = limen::asset::loaderOf( uri );
		if ( !loader || loader->type != limen::asset::Type::GRAPH ) continue;
		if ( std::find( sources.begin(), sources.end(), uri ) == sources.end() ) sources.emplace_back( uri );
	}
	return sources;
}

limen::stl::vector<limen::stl::string> limen::graph::exportsOf( limen::Object& entity ) {
	limen::stl::vector<limen::stl::string> exports;
	const auto* origin = limen::description::originOf( entity );
	if ( !origin || !origin->description ) return exports;
	for ( const auto* link : origin->description->chain() ) for ( const auto& asset : link->assets ) {
		const auto& uri = asset.uri;
		if ( limen::string::lowercase( limen::io::extension( uri, -1 ) ) != LIMEN_PACK_EXTENSION && !limen::io::filename( uri ).starts_with( "graph." ) ) continue;
		if ( std::find( exports.begin(), exports.end(), uri ) == exports.end() ) exports.emplace_back( uri );
	}
	return exports;
}

limen::stl::string limen::graph::exportFrom( const limen::stl::string& source, const limen::stl::vector<std::shared_ptr<const limen::description::Description>>& layers, limen::graph::Exporter exporter ) {
#if LIMEN_ENV_DREAMCAST
	return "";
#else
	exporter.enabled = true;
	if ( exporter.path.empty() && exporter.into.empty() ) exporter.path = limen::asset::exportOf( source ); // a game's archives are never written to
	// this load's settings, over the source's layers; not exported themselves
	limen::description::Builder overrides;
	overrides.set( "graph.storage.own", true ); // not merged into the scene's resources
	overrides.set( "graph.baking.enabled", false );
	overrides.set( "graph.stream.enabled", limen::property::Toggle::OFF );
	for ( const auto& property : limen::graph::exporterTable().properties ) overrides.set( property.name, *property.codec, property.in( &exporter ) );

	limen::graph::ImportContext import;
	limen::graph::storeOf( import ); // a store of its own, freed with it
	import.layers = layers;
	import.layers.emplace_back( std::make_shared<const limen::description::Description>( overrides.build() ) );
	limen::graph::load( import, source );
	return import.exported;
#endif
}
