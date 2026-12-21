// a graph exported on request (the editor's Export): read again from its source with the exporter on, into a graph of its own
#include <uf/engine/graph/graph.h>
#include <uf/engine/description/description.h>
#include <uf/engine/asset/asset.h>
#include <uf/utils/io/file.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/string/ext.h>

#include <algorithm>

uf::stl::vector<uf::stl::string> uf::graph::sourcesOf( uf::Object& entity ) {
	uf::stl::vector<uf::stl::string> sources;
	const auto* made = uf::description::originOf( entity );
	if ( !made || !made->description ) return sources;
	for ( const auto* link : made->description->chain() ) for ( const auto& asset : link->assets ) {
		const auto& uri = asset.uri;
		const auto extension = uf::string::lowercase( uf::io::extension( uri, -1 ) );
		if ( extension == "pack" || uf::io::filename( uri ).starts_with( "graph." ) ) continue; // (an export already)
		const auto* loader = uf::asset::loaderOf( uri );
		if ( !loader || loader->type != uf::asset::Type::GRAPH ) continue;
		if ( std::find( sources.begin(), sources.end(), uri ) == sources.end() ) sources.emplace_back( uri );
	}
	return sources;
}

uf::stl::vector<uf::stl::string> uf::graph::exportsOf( uf::Object& entity ) {
	uf::stl::vector<uf::stl::string> exports;
	const auto* made = uf::description::originOf( entity );
	if ( !made || !made->description ) return exports;
	for ( const auto* link : made->description->chain() ) for ( const auto& asset : link->assets ) {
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
	if ( exporter.path.empty() && exporter.into.empty() ) exporter.path = uf::asset::exportOf( source ); // (a game's archives are not written to)
	// what this load is made to do, over what loads it (not written: the export holds what reading it made)
	uf::description::Builder said;
	said.set( "graph.storage.own", true ); // (not handed to the scene's storage)
	said.set( "graph.baking.enabled", false );
	said.set( "graph.stream.enabled", uf::property::Toggle::OFF );
	for ( const auto& property : uf::graph::exporterTable().properties ) said.set( property.name, *property.codec, property.in( &exporter ) );

	uf::graph::ImportContext import;
	uf::graph::storeOf( import ); // (read into a store of its own, let go with it)
	import.layers = layers;
	import.layers.emplace_back( std::make_shared<const uf::description::Description>( said.build() ) );
	uf::graph::load( import, source );
	return import.model->uri != source ? import.model->uri : uf::stl::string();
#endif
}
