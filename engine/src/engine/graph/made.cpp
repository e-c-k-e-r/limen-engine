// what a graph's importer made of its source beside its parts (pod::Graph::Made): its tables, by its description's keys (an export's), the same read and
// written, as JSON and as bytes
#include <uf/engine/graph/graph.h>
#include <uf/utils/string/ext.h>

uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> uf::graph::tagsOf( const uf::stl::string& text ) {
	uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> tags;
	for ( auto part : uf::string::split( text, "," ) ) {
		part = uf::string::lowercase( uf::string::trim( part ) );
		if ( part.empty() ) continue;
		const auto space = part.find_first_of( " \t" );
		if ( space == uf::stl::string::npos ) tags.emplace_back( part, "" );
		else tags.emplace_back( part.substr( 0, space ), uf::string::trim( part.substr( space + 1 ) ) );
	}
	return tags;
}

const uf::property::Table& pod::Graph::Made::Sound::properties() {
	using Self = pod::Graph::Made::Sound;
	static const auto table = uf::property::table<Self>( "sound", {
		UF_PROPERTY( waves, "waves", "its waves, one played" ),
		UF_PROPERTY( volume, "volume", "volume, between" ),
		UF_PROPERTY( pitch, "pitch", "pitch, between" ),
	} );
	return table;
}
const uf::property::Table& pod::Graph::Made::Schema::properties() {
	using Self = pod::Graph::Made::Schema;
	static const auto table = uf::property::table<Self>( "schema", {
		UF_PROPERTY( name, "name", "name" ),
		UF_PROPERTY( tags, "tags", "tags, each [ key, value ]" ),
		UF_PROPERTY( waves, "waves", "its waves, one played" ),
		UF_PROPERTY( volume, "volume", "volume" ),
		UF_PROPERTY( radius, "radius", "heard to, metres" ),
		UF_PROPERTY( once, "once", "played once (else looped)" ),
	} );
	return table;
}
const uf::property::Table& pod::Graph::Made::Region::properties() {
	using Self = pod::Graph::Made::Region;
	static const auto table = uf::property::table<Self>( "region", {
		UF_PROPERTY( id, "id", "ID" ),
		UF_PROPERTY( bounded, "bounded", "a box" ),
		UF_PROPERTY( min, "min", "box min" ),
		UF_PROPERTY( max, "max", "box max" ),
		UF_PROPERTY( anchored, "anchored", "a place" ),
		UF_PROPERTY( anchor, "anchor", "place" ),
		UF_PROPERTY( visible, "visible", "regions seen, runs [ first, last ]" ),
		UF_PROPERTY( node, "node", "node that is it; -1 = none" ),
		UF_PROPERTY( members, "members", "nodes in it" ),
		UF_PROPERTY( portals, "portals", "portals" ),
	} );
	return table;
}
const uf::property::Table& pod::Graph::Made::Portal::properties() {
	using Self = pod::Graph::Made::Portal;
	static const auto table = uf::property::table<Self>( "portal", {
		UF_PROPERTY( to, "to", "region" ),
		UF_PROPERTY( placed, "placed", "where said" ),
		UF_PROPERTY( at, "at", "where" ),
		UF_PROPERTY( radius, "radius", "radius; < 0 = none" ),
	} );
	return table;
}
const uf::property::Table& pod::Graph::Made::Model::properties() {
	using Self = pod::Graph::Made::Model;
	static const auto table = uf::property::table<Self>( "model", {
		UF_PROPERTY( mass, "mass", "mass, kg" ),
		UF_PROPERTY( surface, "surfaceprop", "surface" ),
		UF_PROPERTY( centered, "collider.centered", "collider centre said" ),
		UF_PROPERTY( center, "collider.center", "collider centre" ),
	} );
	return table;
}
const uf::property::Table& pod::Graph::Made::Place::properties() {
	using Self = pod::Graph::Made::Place;
	static const auto table = uf::property::table<Self>( "place", {
		UF_PROPERTY( name, "name", "name" ),
		UF_PROPERTY( rects, "rects", "rects [ x, z, width, depth ]" ),
	} );
	return table;
}
const uf::property::Table& pod::Graph::Made::House::properties() {
	using Self = pod::Graph::Made::House;
	static const auto table = uf::property::table<Self>( "house", {
		UF_PROPERTY( name, "name", "name" ),
		UF_PROPERTY( position, "position", "position" ),
		UF_PROPERTY( door, "door", "door" ),
		UF_PROPERTY( yaw, "yaw", "facing, degrees" ),
		UF_PROPERTY( furniture, "furniture", "furniture by kind" ),
	} );
	return table;
}
const uf::property::Table& pod::Graph::Made::properties() {
	using Self = pod::Graph::Made;
	static const auto table = uf::property::table<Self>( "made", {
		UF_PROPERTY( surfaces, "surfaces", "surface by material" ),
		UF_PROPERTY( sounds, "sounds", "sounds by surface, by event" ),
		UF_PROPERTY( schemas, "schemas", "sound schemas" ),
		UF_PROPERTY( cubemaps, "cubemaps", "cube map textures" ),
		UF_PROPERTY( sky.image, "sky.image", "sky cube map" ),
		UF_PROPERTY( sky.fogged, "sky.fog.enabled", "3D sky fogged" ),
		UF_PROPERTY( sky.color, "sky.fog.color", "3D sky fog colour, 0-255" ),
		UF_PROPERTY( sky.start, "sky.fog.start", "3D sky fog start, metres" ),
		UF_PROPERTY( sky.end, "sky.fog.end", "3D sky fog end, metres" ),
		UF_PROPERTY( fog.said, "fog.enabled", "fogged" ),
		UF_PROPERTY( fog.from, "fog.from", "fog start, metres" ),
		UF_PROPERTY( fog.to, "fog.to", "fog end, metres" ),
		UF_PROPERTY( fog.most, "fog.most", "fog at most" ),
		UF_PROPERTY( fog.color, "fog.color", "fog colour" ),
		UF_PROPERTY( lightmaps, "lightmaps", "lightmap textures by key" ),
		UF_PROPERTY( regions, "regions", "regions" ),
		UF_PROPERTY( chunks, "chunks", "regions of each world chunk" ),
		UF_PROPERTY( models, "valve.models", "models by mesh" ),
		UF_PROPERTY( nav.mesh, "nav.mesh", "nav mesh (base64)" ),
		UF_PROPERTY( nav.file, "nav.file", "nav mesh file" ),
		UF_PROPERTY( nav.build, "nav.build", "nav cell size, metres; 0 = none" ),
		UF_PROPERTY( nav.seeds, "nav.seeds", "nav build seeds" ),
		UF_PROPERTY( nav.places, "nav.places", "nav places" ),
		UF_PROPERTY( town.houses, "town.houses", "houses" ),
		UF_PROPERTY( town.sky, "town.sky", "town sky cube map" ),
		UF_PROPERTY( cache, "gi.cache", "static GI cache name; none = its name" ),
	} );
	return table;
}
