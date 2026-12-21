// a graph exported on request, the editor's Export: read again from its source with the exporter on, into a store of its own
#include <uf/engine/graph/graph.h>
#include <uf/engine/description/description.h>
#include <uf/engine/asset/asset.h>
#include <uf/utils/io/file.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/string/ext.h>

#include <algorithm>

uf::stl::vector<uf::stl::string> uf::graph::sourcesOf( uf::Object& entity ) {
	uf::stl::vector<uf::stl::string> sources;
	const auto* origin = uf::description::originOf( entity );
	if ( !origin || !origin->description ) return sources;
	for ( const auto* link : origin->description->chain() ) for ( const auto& asset : link->assets ) {
		const auto& uri = asset.uri;
		const auto extension = uf::string::lowercase( uf::io::extension( uri, -1 ) );
		if ( extension == "pack" || uf::io::filename( uri ).starts_with( "graph." ) ) continue; // already an export
		const auto* loader = uf::asset::loaderOf( uri );
		if ( !loader || loader->type != uf::asset::Type::GRAPH ) continue;
		if ( std::find( sources.begin(), sources.end(), uri ) == sources.end() ) sources.emplace_back( uri );
	}
	return sources;
}

uf::stl::vector<uf::stl::string> uf::graph::exportsOf( uf::Object& entity ) {
	uf::stl::vector<uf::stl::string> exports;
	const auto* origin = uf::description::originOf( entity );
	if ( !origin || !origin->description ) return exports;
	for ( const auto* link : origin->description->chain() ) for ( const auto& asset : link->assets ) {
		const auto& uri = asset.uri;
		if ( uf::string::lowercase( uf::io::extension( uri, -1 ) ) != "pack" && !uf::io::filename( uri ).starts_with( "graph." ) ) continue;
		if ( std::find( exports.begin(), exports.end(), uri ) == exports.end() ) exports.emplace_back( uri );
	}
	return exports;
}

uf::stl::string uf::graph::exportFrom( const uf::stl::string& source, const uf::stl::vector<std::shared_ptr<const uf::description::Description>>& layers, uf::graph::Exporter exporter ) {
#if UF_ENV_DREAMCAST
	return "";
#else
	exporter.enabled = true;
	if ( exporter.path.empty() && exporter.into.empty() ) exporter.path = uf::asset::exportOf( source ); // a game's archives are never written to
	// this load's settings, over the source's layers; not exported themselves
	uf::description::Builder overrides;
	overrides.set( "graph.storage.own", true ); // not merged into the scene's resources
	overrides.set( "graph.baking.enabled", false );
	overrides.set( "graph.stream.enabled", uf::property::Toggle::OFF );
	for ( const auto& property : uf::graph::exporterTable().properties ) overrides.set( property.name, *property.codec, property.in( &exporter ) );

	uf::graph::ImportContext import;
	uf::graph::storeOf( import ); // a store of its own, freed with it
	import.layers = layers;
	import.layers.emplace_back( std::make_shared<const uf::description::Description>( overrides.build() ) );
	uf::graph::load( import, source );
	return import.exported;
#endif
}
