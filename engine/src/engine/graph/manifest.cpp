// an export's graph.json: JSON in a folder, bytes in a pack, both through its property tables
#include <limen/engine/graph/manifest.h>
#include <limen/engine/asset/pack.h>
#include <limen/utils/init/init.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/io/file.h>

namespace {
	constexpr uint32_t MAGIC = 0x47524655; // "UFRG"
	constexpr uint16_t VERSION = 11; // others are refused; 9: names without the model's key, an image's wrap, no samplers; 10: a player's start time; 11: names left unkeyed
}

const limen::property::Table& limen::graph::Manifest::Range::properties() {
	using Self = limen::graph::Manifest::Range;
	static const auto table = limen::property::table<Self>( "range", {
		LIMEN_PROPERTY( filename, "filename", "file, beside it" ),
		LIMEN_PROPERTY( offset, "offset", "from" ),
		LIMEN_PROPERTY( length, "length", "bytes; 0 = all" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Table::properties() {
	using Self = limen::graph::Manifest::Table;
	static const auto table = limen::property::table<Self>( "table", {
		LIMEN_PROPERTY( names, "names", "names" ),
		LIMEN_PROPERTY( buffer, "buffer", "their structs' file" ),
		LIMEN_PROPERTY( paths, "paths", "where each is written apart; \"\" = not" ),
		LIMEN_PROPERTY( surfaces, "surfaces", "each one's surface; \"\" = none" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Blob::properties() {
	using Self = limen::graph::Manifest::Blob;
	static const auto table = limen::property::table<Self>( "blob", {
		LIMEN_PROPERTY( buffer, "buffer", "file" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::LightLayers::Layer::properties() {
	using Self = limen::graph::Manifest::LightLayers::Layer;
	static const auto table = limen::property::table<Self>( "light layer", {
		LIMEN_PROPERTY( id, "id", "light" ),
		LIMEN_PROPERTY( length, "length", "pixels' bytes" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::LightLayers::Tile::properties() {
	using Self = limen::graph::Manifest::LightLayers::Tile;
	static const auto table = limen::property::table<Self>( "light tile", {
		LIMEN_PROPERTY( x, "x", "x" ),
		LIMEN_PROPERTY( y, "y", "y" ),
		LIMEN_PROPERTY( w, "w", "width" ),
		LIMEN_PROPERTY( h, "h", "height" ),
		LIMEN_PROPERTY( base, "base", "base pixels' bytes" ),
		LIMEN_PROPERTY( layers, "layers", "each light's" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::LightLayers::Atlas::properties() {
	using Self = limen::graph::Manifest::LightLayers::Atlas;
	static const auto table = limen::property::table<Self>( "light atlas", {
		LIMEN_PROPERTY( image, "image", "its image" ),
		LIMEN_PROPERTY( tiles, "tiles", "tiles" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::LightLayers::properties() {
	using Self = limen::graph::Manifest::LightLayers;
	static const auto table = limen::property::table<Self>( "light layers", {
		LIMEN_PROPERTY( atlases, "atlases", "atlases" ),
		LIMEN_PROPERTY( levels, "levels", "[ light, level ]" ),
		LIMEN_PROPERTY( presetStyles, "presetStyles", "Source light styles" ),
		LIMEN_PROPERTY( buffer, "buffer", "pixels' file" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Primitive::properties() {
	using Self = limen::graph::Manifest::Primitive;
	static const auto table = limen::property::table<Self>( "primitive", {
		LIMEN_PROPERTY( name, "name", "name" ),
		LIMEN_PROPERTY( count, "count", "how many" ),
		LIMEN_PROPERTY( offset, "offset", "from, in primitives.bin" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Image::Dtex::properties() {
	using Self = limen::graph::Manifest::Image::Dtex;
	static const auto table = limen::property::table<Self>( "dtex", {
		LIMEN_PROPERTY( filename, "filename", "file, beside it" ),
		LIMEN_PROPERTY( offset, "offset", "from" ),
		LIMEN_PROPERTY( length, "length", "bytes; 0 = all" ),
		LIMEN_PROPERTY( format, "format", "ARGB4444, RGB565, ..." ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Image::properties() {
	using Self = limen::graph::Manifest::Image;
	static const auto table = limen::property::table<Self>( "image", {
		LIMEN_PROPERTY( name, "name", "name" ),
		LIMEN_PROPERTY( format, "format", "format" ),
		LIMEN_PROPERTY( layers, "layers", "layers" ),
		LIMEN_PROPERTY( key, "key", "key of a material's written apart" ),
		LIMEN_PROPERTY( filename, "filename", "file, beside it" ),
		LIMEN_PROPERTY( offset, "offset", "from" ),
		LIMEN_PROPERTY( length, "length", "bytes; 0 = all" ),
		LIMEN_PROPERTY( dtex, "dtex", "the Dreamcast's" ),
		LIMEN_PROPERTY( cube, "cube", "a cube map" ),
		LIMEN_PROPERTY( lightmap, "lightmap", "its own lightmap" ),
		LIMEN_PROPERTY( address, "address", "wrap" ).named( { { "repeat", (int64_t) limen::renderer::TextureAddress::REPEAT }, { "mirrored", (int64_t) limen::renderer::TextureAddress::MIRRORED_REPEAT }, { "clamp", (int64_t) limen::renderer::TextureAddress::CLAMP_TO_EDGE } } ),
		LIMEN_PROPERTY( filter, "filter", "its own filter; none = the graph's, else linear" ).named( { { "linear", (int64_t) limen::renderer::TextureFilter::LINEAR }, { "nearest", (int64_t) limen::renderer::TextureFilter::NEAREST }, { "none", 0xFF } } ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Descriptor::Quantization::properties() {
	using Self = limen::graph::Manifest::Descriptor::Quantization;
	static const auto table = limen::property::table<Self>( "quantization", {
		LIMEN_PROPERTY( scale, "scale", "q * scale + offset" ),
		LIMEN_PROPERTY( offset, "offset", "q * scale + offset" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Descriptor::properties() {
	using Self = limen::graph::Manifest::Descriptor;
	static const auto table = limen::property::table<Self>( "attribute descriptor", {
		LIMEN_PROPERTY( offset, "offset", "in a vertex" ),
		LIMEN_PROPERTY( size, "size", "bytes" ),
		LIMEN_PROPERTY( format, "format", "format" ),
		LIMEN_PROPERTY( name, "name", "name" ),
		LIMEN_PROPERTY( type, "type", "component type" ),
		LIMEN_PROPERTY( components, "components", "components" ),
		LIMEN_PROPERTY( quantization, "quantization", "quantized" ),
		LIMEN_PROPERTY( encoding, "encoding", "octahedral, else plain" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Attribute::properties() {
	using Self = limen::graph::Manifest::Attribute;
	static const auto table = limen::property::table<Self>( "attribute", {
		LIMEN_PROPERTY( descriptor, "descriptor", "descriptor" ),
		LIMEN_PROPERTY( buffer, "buffer", "buffer, by place" ),
		LIMEN_PROPERTY( offset, "offset", "in it" ),
		LIMEN_PROPERTY( stride, "stride", "stride" ),
		LIMEN_PROPERTY( length, "length", "bytes" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Input::properties() {
	using Self = limen::graph::Manifest::Input;
	static const auto table = limen::property::table<Self>( "input", {
		LIMEN_PROPERTY( count, "count", "elements" ),
		LIMEN_PROPERTY( first, "first", "first" ),
		LIMEN_PROPERTY( size, "size", "an element's bytes" ),
		LIMEN_PROPERTY( offset, "offset", "in its buffer" ),
		LIMEN_PROPERTY( attributes, "attributes", "attributes" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Inputs::properties() {
	using Self = limen::graph::Manifest::Inputs;
	static const auto table = limen::property::table<Self>( "inputs", {
		LIMEN_PROPERTY( vertex, "vertex", "vertices" ),
		LIMEN_PROPERTY( index, "index", "indices" ),
		LIMEN_PROPERTY( instance, "instance", "instances" ),
		LIMEN_PROPERTY( indirect, "indirect", "draw commands" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Strip::properties() {
	using Self = limen::graph::Manifest::Strip;
	static const auto table = limen::property::table<Self>( "strip", {
		LIMEN_PROPERTY( topology, "topology", "strip, else triangles" ),
		LIMEN_PROPERTY( inputs, "inputs", "inputs" ),
		LIMEN_PROPERTY( buffers, "buffers", "buffers" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Body::properties() {
	using Self = limen::graph::Manifest::Body;
	static const auto table = limen::property::table<Self>( "mesh body", {
		LIMEN_PROPERTY( name, "name", "name" ),
		LIMEN_PROPERTY( topology, "topology", "strip, else triangles" ),
		LIMEN_PROPERTY( inputs, "inputs", "inputs" ),
		LIMEN_PROPERTY( buffers, "buffers", "buffers" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Mesh::properties() {
	using Self = limen::graph::Manifest::Mesh;
	static const auto table = limen::property::table<Self>( "mesh", {
		LIMEN_PROPERTY( name, "name", "name" ),
		LIMEN_PROPERTY( topology, "topology", "strip, else triangles" ),
		LIMEN_PROPERTY( inputs, "inputs", "inputs" ),
		LIMEN_PROPERTY( buffers, "buffers", "buffers" ),
		LIMEN_PROPERTY( min, "min", "minified" ),
		LIMEN_PROPERTY( strip, "strip", "its strips" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Bvh::properties() {
	using Self = limen::graph::Manifest::Bvh;
	static const auto table = limen::property::table<Self>( "bvh", {
		LIMEN_PROPERTY( name, "name", "its mesh" ),
		LIMEN_PROPERTY( filename, "filename", "file, beside it" ),
		LIMEN_PROPERTY( offset, "offset", "from" ),
		LIMEN_PROPERTY( length, "length", "bytes" ),
		LIMEN_PROPERTY( strip, "strip", "its strips'" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Animation::Count::properties() {
	using Self = limen::graph::Manifest::Animation::Count;
	static const auto table = limen::property::table<Self>( "animation values", {
		LIMEN_PROPERTY( count, "count", "how many" ),
		LIMEN_PROPERTY( offset, "offset", "from" ),
		LIMEN_PROPERTY( length, "length", "bytes" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Animation::Sampler::properties() {
	using Self = limen::graph::Manifest::Animation::Sampler;
	static const auto table = limen::property::table<Self>( "animation sampler", {
		LIMEN_PROPERTY( interpolator, "interpolator", "interpolator" ),
		LIMEN_PROPERTY( inputs, "inputs", "times" ),
		LIMEN_PROPERTY( outputs, "outputs", "values" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Animation::Channel::properties() {
	using Self = limen::graph::Manifest::Animation::Channel;
	static const auto table = limen::property::table<Self>( "animation channel", {
		LIMEN_PROPERTY( path, "path", "what it moves" ),
		LIMEN_PROPERTY( node, "node", "node" ),
		LIMEN_PROPERTY( sampler, "sampler", "sampler" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Animation::properties() {
	using Self = limen::graph::Manifest::Animation;
	static const auto table = limen::property::table<Self>( "animation", {
		LIMEN_PROPERTY( name, "name", "name" ),
		LIMEN_PROPERTY( start, "start", "start" ),
		LIMEN_PROPERTY( end, "end", "end" ),
		LIMEN_PROPERTY( buffer, "buffer", "file" ),
		LIMEN_PROPERTY( samplers, "samplers", "samplers" ),
		LIMEN_PROPERTY( channels, "channels", "channels" ),
		LIMEN_PROPERTY( grid, "grid", "its pose from a grid of clips its parameters weigh" ),
		LIMEN_PROPERTY( additive, "additive", "its pose is added onto what plays under it" ),
		LIMEN_PROPERTY( local, "local", "an additive one's turns in each joint's own space, after its pose" ),
		LIMEN_PROPERTY( weights, "weights", "how much of it each joint takes, by node; none: wholly" ),
		LIMEN_PROPERTY( layers, "layers", "what plays along with it" ),
		LIMEN_PROPERTY( motion, "motion", "where it moves what plays it, at even steps from its start: x, y, z, its turn; none: in place" ),
	} );
	return table;
}
const limen::property::Table& pod::clip::Grid::properties() {
	using Self = pod::clip::Grid;
	static const auto table = limen::property::table<Self>( "clip grid", {
		LIMEN_PROPERTY( parameters, "parameters", "the animator's parameters that weigh it, one or two" ),
		LIMEN_PROPERTY( from, "from", "each parameter's value at its first cell" ),
		LIMEN_PROPERTY( to, "to", "and at its last" ),
		LIMEN_PROPERTY( columns, "columns", "cells along the first parameter" ),
		LIMEN_PROPERTY( rows, "rows", "along the second" ),
		LIMEN_PROPERTY( cells, "cells", "clips, row by row" ),
	} );
	return table;
}
const limen::property::Table& pod::clip::Layer::properties() {
	using Self = pod::clip::Layer;
	static const auto table = limen::property::table<Self>( "clip layer", {
		LIMEN_PROPERTY( clip, "clip", "the clip played along" ),
		LIMEN_PROPERTY( start, "start", "share of its length it is weighed in from" ),
		LIMEN_PROPERTY( peak, "peak", "wholly from" ),
		LIMEN_PROPERTY( tail, "tail", "weighed out from" ),
		LIMEN_PROPERTY( end, "end", "gone by; all 0: wholly throughout" ),
		LIMEN_PROPERTY( eased, "eased", "weighed along a spline" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Skin::Matrices::properties() {
	using Self = limen::graph::Manifest::Skin::Matrices;
	static const auto table = limen::property::table<Self>( "skin matrices", {
		LIMEN_PROPERTY( buffer, "buffer", "file" ),
		LIMEN_PROPERTY( count, "count", "how many" ),
		LIMEN_PROPERTY( offset, "offset", "from" ),
		LIMEN_PROPERTY( length, "length", "bytes" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Skin::properties() {
	using Self = limen::graph::Manifest::Skin;
	static const auto table = limen::property::table<Self>( "skin", {
		LIMEN_PROPERTY( name, "name", "name" ),
		LIMEN_PROPERTY( joints, "joints", "joints' nodes" ),
		LIMEN_PROPERTY( inverseBindMatrices, "inverseBindMatrices", "inverse bind matrices" ),
		LIMEN_PROPERTY( posed, "posed", "a pose: joints where their nodes were put" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Player::properties() {
	using Self = limen::graph::Manifest::Player;
	static const auto table = limen::property::table<Self>( "player", {
		LIMEN_PROPERTY( name, "name", "its animation" ),
		LIMEN_PROPERTY( skin, "skin", "skin; -1 = none" ),
		LIMEN_PROPERTY( speed, "speed", "speed" ),
		LIMEN_PROPERTY( time, "time", "start, seconds" ),
		LIMEN_PROPERTY( once, "once", "held at its end, else it loops" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::Node::properties() {
	using Self = limen::graph::Manifest::Node;
	static const auto table = limen::property::table<Self>( "node", {
		LIMEN_PROPERTY( skin, "skin", "skin; -1 = none" ),
		LIMEN_PROPERTY( mesh, "mesh", "mesh; -1 = none" ),
		LIMEN_PROPERTY( parent, "parent", "parent; -1 = none" ),
		LIMEN_PROPERTY( children, "children", "children" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Manifest::properties() {
	using Self = limen::graph::Manifest;
	static const auto table = limen::property::table<Self>( "graph manifest", {
		LIMEN_PROPERTY( materials, "materials", "materials" ),
		LIMEN_PROPERTY( textures, "textures", "textures" ),
		LIMEN_PROPERTY( ambientProbes, "ambientProbes", "ambient probes" ),
		LIMEN_PROPERTY( lightLayers, "lightLayers", "lightmaps' light layers" ),
		LIMEN_PROPERTY( primitives, "primitives", "primitives" ),
		LIMEN_PROPERTY( images, "images", "images" ),
		LIMEN_PROPERTY( meshes, "meshes", "meshes" ),
		LIMEN_PROPERTY( colliders, "colliders", "collision models" ),
		LIMEN_PROPERTY( bvhs, "bvhs", "meshes' BVHs" ),
		LIMEN_PROPERTY( animations, "animations", "animations, by name" ),
		LIMEN_PROPERTY( skins, "skins", "skins" ),
		LIMEN_PROPERTY( players, "players", "clips played on one skin each" ),
		LIMEN_PROPERTY( nodes, "nodes", "nodes" ),
		LIMEN_PROPERTY( root, "root", "its root" ),
		LIMEN_PROPERTY( shared, "shared", "names read as they are, not under the reader's key" ),
	} );
	return table;
}

namespace {
	const ext::json::Value& none() { static const ext::json::Value value; return value; }
	const ext::json::Value& at( const ext::json::Value& json, const char* key ) { return ext::json::isObject( json ) && json.contains( key ) ? json[key] : ::none(); }
	// null, "", false, [] or an object of blanks: a default-constructed manifest field
	bool blank( const ext::json::Value& v ) {
		if ( v.is_null() ) return true;
		if ( v.is_string() ) return v.as<limen::stl::string>( "" ).empty();
		if ( v.is_boolean() ) return !v.as<bool>( false );
		if ( v.is_array() ) return v.empty();
		if ( !v.is_object() ) return false;
		bool any = false;
		for ( const auto& member : v ) if ( ( any = !::blank( member ) ) ) break;
		return !any;
	}
	// drops blank members recursively; array elements stay in place
	void lean( ext::json::Value& json ) {
		if ( json.is_array() ) { for ( auto& element : json ) ::lean( element ); return; }
		if ( !json.is_object() ) return;
		limen::stl::vector<limen::stl::string> left;
		for ( auto&& [ key, member ] : json.items() ) {
			::lean( member );
			if ( ::blank( member ) ) left.emplace_back( key );
		}
		for ( const auto& key : left ) json.erase( key );
	}
	// everything in original survives in written, descriptions aside: nothing is lost by packing it as bytes
	bool covers( const ext::json::Value& written, const ext::json::Value& original ) {
		if ( ::blank( original ) ) return true;
		if ( original.is_object() ) {
			if ( !written.is_object() ) return false;
			bool all = true;
			for ( const auto& [ key, member ] : original.items() ) {
				if ( key == "imported" || key == "description" ) continue;
				if ( !( all = ::covers( ::at( written, key.c_str() ), member ) ) ) break;
			}
			return all;
		}
		if ( original.is_array() ) {
			if ( !written.is_array() || written.size() != original.size() ) return false;
			for ( size_t i = 0; i < original.size(); ++i ) if ( !::covers( written[i], original[i] ) ) return false;
			return true;
		}
		if ( original.is_number() && written.is_number() && ( original.is_number_float() || written.is_number_float() ) ) return (float) original.as<double>( 0 ) == (float) written.as<double>( 0 ); // compared as floats
		return original == written;
	}

	using Description = limen::description::Description;
	// a description's bytes without its source folder; paths stay as written
	void put( limen::stl::writer& w, const Description* description ) {
		if ( !description ) { w.varint( 0 ); return; }
		limen::stl::vector<uint8_t> bytes;
		if ( description->source.empty() ) bytes = limen::description::toStream( *description );
		else {
			auto apart = *description;
			apart.source.clear();
			bytes = limen::description::toStream( apart );
		}
		w.varint( bytes.size() );
		w.bytes( bytes.data(), bytes.size() );
	}
	bool get( limen::stl::reader& r, limen::stl::vector<std::shared_ptr<const Description>>& owned, const Description*& description ) {
		const size_t size = (size_t) r.varint();
		if ( !r.ok() || size > r.remaining() ) return false;
		if ( size == 0 ) { description = nullptr; return true; }
		limen::stl::vector<uint8_t> bytes( size );
		r.bytes( bytes.data(), size );
		if ( !r.ok() ) return false;
		owned.emplace_back( std::make_shared<const Description>( limen::description::fromStream( bytes ) ) );
		description = owned.back().get();
		return true;
	}
}

ext::json::Value limen::graph::Manifest::toJson() const {
	ext::json::Value json;
	limen::property::save( properties(), this, json );
	::lean( json );
	if ( !ext::json::isObject( json ) ) json = ext::json::object();
	if ( imported ) json["imported"] = limen::description::toJson( *imported );
	for ( size_t i = 0; i < nodes.size(); ++i ) if ( nodes[i].description ) json["nodes"][i]["description"] = limen::description::toJson( *nodes[i].description );
	if ( root.description ) json["root"]["description"] = limen::description::toJson( *root.description );
	return json;
}
bool limen::graph::Manifest::fromJson( const ext::json::Value& json, const limen::stl::string& folder ) {
	*this = {};
	if ( !ext::json::isObject( json ) ) return false;
	limen::property::load( properties(), this, json );
	// unclaimed keys are kept for scripts, as the bytes keep them
	const auto described = [&]( const ext::json::Value& value, const limen::description::Description*& out ) {
		out = nullptr;
		if ( !ext::json::isObject( value ) ) return;
		descriptions.emplace_back( std::make_shared<const limen::description::Description>( limen::description::fromJson( value, "", folder, NULL, true ) ) );
		out = descriptions.back().get();
	};
	described( ::at( json, "imported" ), imported );
	const auto& entries = ::at( json, "nodes" );
	for ( size_t i = 0; i < nodes.size() && ext::json::isArray( entries ) && i < entries.size(); ++i ) described( ::at( entries[i], "description" ), nodes[i].description );
	described( ::at( ::at( json, "root" ), "description" ), root.description );
	return true;
}
limen::stl::vector<uint8_t> limen::graph::Manifest::toBytes() const {
	limen::stl::writer w;
	w.u32( ::MAGIC );
	w.u16( ::VERSION );
	w.u16( 0 );
	limen::property::packAll( properties(), this, w );
	// descriptions after: the import's, each node's, the root's; 0 for none
	::put( w, imported );
	w.varint( nodes.size() );
	for ( const auto& node : nodes ) ::put( w, node.description );
	::put( w, root.description );
	return w.data();
}
bool limen::graph::Manifest::fromBytes( const limen::stl::vector<uint8_t>& bytes ) {
	*this = {};
	limen::stl::reader r( bytes.data(), bytes.size() );
	if ( bytes.size() < 8 || r.u32() != ::MAGIC || r.u16() != ::VERSION ) return false;
	r.u16();
	if ( !limen::property::unpackAll( properties(), this, r ) || !::get( r, descriptions, imported ) ) return false;
	if ( (size_t) r.varint() != nodes.size() ) return false;
	for ( auto& node : nodes ) if ( !::get( r, descriptions, node.description ) ) return false;
	return ::get( r, descriptions, root.description ) && r.ok();
}
bool limen::graph::readManifest( const limen::stl::string& filename, Manifest& manifest, const limen::stl::string& folder, bool* refused ) {
	manifest = {};
	if ( refused ) *refused = false;
	if ( limen::vfs::format( filename ) == "native" ) {
		limen::stl::vector<uint8_t> bytes;
		if ( !limen::vfs::read( filename, bytes ) ) return false;
		if ( manifest.fromBytes( bytes ) ) return true;
		LIMEN_MSG_ERROR( "{}: an export of another form (its bytes are not this build's, version {}): export it again from its source", filename, ::VERSION );
		if ( refused ) *refused = true;
		return false;
	}
	ext::json::Value serializer;
	if ( !ext::json::read( filename, serializer ) ) return false;
	const ext::json::Value& json = serializer;
	// refused: written before nodes were descriptions, which would lose its import description and unbaked state; or with its names under its key
	const auto& nodes = ::at( json, "nodes" );
	const auto has = []( const ext::json::Value& v, const char* key ) { return ext::json::isObject( v ) && v.contains( key ); };
	if ( has( json, "metadata" ) || has( json, "key" ) || ( ext::json::isArray( nodes ) && nodes.size() > 0 && has( nodes[0], "transform" ) ) ) {
		LIMEN_MSG_ERROR( "{}: an export of an older form (its nodes not wholly their descriptions, or its names under its key): export it again from its source", filename );
		if ( refused ) *refused = true;
		return false;
	}
	return manifest.fromJson( json, folder );
}

// a pack's graph.json as bytes when they lose nothing of its JSON, else kept as JSON; read back as JSON
static limen::init::Registration graphManifestConverter( []{
	limen::pack::Converter converter;
	converter.pack = []( const limen::stl::string& path, const ext::json::Value& json, const limen::stl::string&, limen::stl::vector<uint8_t>& bytes ) {
		if ( limen::io::filename( path ) != "graph.json" ) return false;
		limen::graph::Manifest manifest;
		if ( !manifest.fromJson( json ) || !::covers( manifest.toJson(), json ) ) return false;
		bytes = manifest.toBytes();
		return true;
	};
	converter.unpack = []( const limen::stl::string& path, const limen::stl::vector<uint8_t>& bytes, const limen::stl::string&, ext::json::Value& json ) {
		limen::graph::Manifest manifest;
		if ( limen::io::filename( path ) != "graph.json" || !manifest.fromBytes( bytes ) ) return false;
		json = manifest.toJson();
		return true;
	};
	limen::pack::registerConverter( converter );
} );
