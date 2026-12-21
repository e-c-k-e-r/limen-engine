// what an export says of its graph: one struct, a folder's graph.json as its JSON and a pack's entry as its bytes (both of its properties' tables)
#include <uf/engine/graph/manifest.h>
#include <uf/engine/asset/pack.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/io/file.h>

namespace {
	constexpr uint32_t MAGIC = 0x47524655; // "UFRG"
	constexpr uint16_t VERSION = 8; // (others are refused; 8: its properties packed without their defaults)
}

const uf::property::Table& uf::graph::Manifest::Range::properties() {
	using Self = uf::graph::Manifest::Range;
	static const auto table = uf::property::table<Self>( "range", {
		UF_PROPERTY( filename, "filename", "file, beside it" ),
		UF_PROPERTY( offset, "offset", "from" ),
		UF_PROPERTY( length, "length", "bytes; 0 = all" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Table::properties() {
	using Self = uf::graph::Manifest::Table;
	static const auto table = uf::property::table<Self>( "table", {
		UF_PROPERTY( names, "names", "names" ),
		UF_PROPERTY( buffer, "buffer", "their structs' file" ),
		UF_PROPERTY( count, "count", "how many" ),
		UF_PROPERTY( length, "length", "bytes" ),
		UF_PROPERTY( paths, "paths", "where each is written apart; \"\" = not" ),
		UF_PROPERTY( surfaces, "surfaces", "each one's surface; \"\" = none" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Sampler::properties() {
	using Self = uf::graph::Manifest::Sampler;
	static const auto table = uf::property::table<Self>( "sampler", {
		UF_PROPERTY( min, "min", "minified filter" ),
		UF_PROPERTY( mag, "mag", "magnified filter" ),
		UF_PROPERTY( u, "u", "u address" ),
		UF_PROPERTY( v, "v", "v address" ),
		UF_PROPERTY( w, "w", "w address" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Samplers::properties() {
	using Self = uf::graph::Manifest::Samplers;
	static const auto table = uf::property::table<Self>( "samplers", {
		UF_PROPERTY( names, "names", "names" ),
		UF_PROPERTY( descriptors, "descriptors", "each one, by place" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Blob::properties() {
	using Self = uf::graph::Manifest::Blob;
	static const auto table = uf::property::table<Self>( "blob", {
		UF_PROPERTY( buffer, "buffer", "file" ),
		UF_PROPERTY( length, "length", "bytes" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::LightLayers::Layer::properties() {
	using Self = uf::graph::Manifest::LightLayers::Layer;
	static const auto table = uf::property::table<Self>( "light layer", {
		UF_PROPERTY( id, "id", "light" ),
		UF_PROPERTY( length, "length", "pixels' bytes" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::LightLayers::Tile::properties() {
	using Self = uf::graph::Manifest::LightLayers::Tile;
	static const auto table = uf::property::table<Self>( "light tile", {
		UF_PROPERTY( x, "x", "x" ),
		UF_PROPERTY( y, "y", "y" ),
		UF_PROPERTY( w, "w", "width" ),
		UF_PROPERTY( h, "h", "height" ),
		UF_PROPERTY( base, "base", "base pixels' bytes" ),
		UF_PROPERTY( layers, "layers", "each light's" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::LightLayers::Atlas::properties() {
	using Self = uf::graph::Manifest::LightLayers::Atlas;
	static const auto table = uf::property::table<Self>( "light atlas", {
		UF_PROPERTY( image, "image", "its image" ),
		UF_PROPERTY( tiles, "tiles", "tiles" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::LightLayers::properties() {
	using Self = uf::graph::Manifest::LightLayers;
	static const auto table = uf::property::table<Self>( "light layers", {
		UF_PROPERTY( atlases, "atlases", "atlases" ),
		UF_PROPERTY( levels, "levels", "[ light, level ]" ),
		UF_PROPERTY( presetStyles, "presetStyles", "Source light styles" ),
		UF_PROPERTY( buffer, "buffer", "pixels' file" ),
		UF_PROPERTY( length, "length", "bytes" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Primitive::properties() {
	using Self = uf::graph::Manifest::Primitive;
	static const auto table = uf::property::table<Self>( "primitive", {
		UF_PROPERTY( name, "name", "name" ),
		UF_PROPERTY( count, "count", "how many" ),
		UF_PROPERTY( offset, "offset", "from, in primitives.bin" ),
		UF_PROPERTY( length, "length", "bytes" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Image::Dtex::properties() {
	using Self = uf::graph::Manifest::Image::Dtex;
	static const auto table = uf::property::table<Self>( "dtex", {
		UF_PROPERTY( filename, "filename", "file, beside it" ),
		UF_PROPERTY( offset, "offset", "from" ),
		UF_PROPERTY( length, "length", "bytes; 0 = all" ),
		UF_PROPERTY( format, "format", "ARGB4444, RGB565, ..." ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Image::properties() {
	using Self = uf::graph::Manifest::Image;
	static const auto table = uf::property::table<Self>( "image", {
		UF_PROPERTY( name, "name", "name" ),
		UF_PROPERTY( format, "format", "format" ),
		UF_PROPERTY( layers, "layers", "layers" ),
		UF_PROPERTY( key, "key", "key of a material's written apart" ),
		UF_PROPERTY( filename, "filename", "file, beside it" ),
		UF_PROPERTY( offset, "offset", "from" ),
		UF_PROPERTY( length, "length", "bytes; 0 = all" ),
		UF_PROPERTY( dtex, "dtex", "the Dreamcast's" ),
		UF_PROPERTY( cube, "cube", "a cube map" ),
		UF_PROPERTY( lightmap, "lightmap", "its own lightmap" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Descriptor::Quantization::properties() {
	using Self = uf::graph::Manifest::Descriptor::Quantization;
	static const auto table = uf::property::table<Self>( "quantization", {
		UF_PROPERTY( scale, "scale", "q * scale + offset" ),
		UF_PROPERTY( offset, "offset", "q * scale + offset" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Descriptor::properties() {
	using Self = uf::graph::Manifest::Descriptor;
	static const auto table = uf::property::table<Self>( "attribute descriptor", {
		UF_PROPERTY( offset, "offset", "in a vertex" ),
		UF_PROPERTY( size, "size", "bytes" ),
		UF_PROPERTY( format, "format", "format" ),
		UF_PROPERTY( name, "name", "name" ),
		UF_PROPERTY( type, "type", "component type" ),
		UF_PROPERTY( components, "components", "components" ),
		UF_PROPERTY( quantization, "quantization", "quantized" ),
		UF_PROPERTY( encoding, "encoding", "octahedral, else plain" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Attribute::properties() {
	using Self = uf::graph::Manifest::Attribute;
	static const auto table = uf::property::table<Self>( "attribute", {
		UF_PROPERTY( descriptor, "descriptor", "descriptor" ),
		UF_PROPERTY( buffer, "buffer", "buffer, by place" ),
		UF_PROPERTY( offset, "offset", "in it" ),
		UF_PROPERTY( stride, "stride", "stride" ),
		UF_PROPERTY( length, "length", "bytes" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Input::properties() {
	using Self = uf::graph::Manifest::Input;
	static const auto table = uf::property::table<Self>( "input", {
		UF_PROPERTY( count, "count", "elements" ),
		UF_PROPERTY( first, "first", "first" ),
		UF_PROPERTY( size, "size", "an element's bytes" ),
		UF_PROPERTY( offset, "offset", "in its buffer" ),
		UF_PROPERTY( attributes, "attributes", "attributes" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Inputs::properties() {
	using Self = uf::graph::Manifest::Inputs;
	static const auto table = uf::property::table<Self>( "inputs", {
		UF_PROPERTY( vertex, "vertex", "vertices" ),
		UF_PROPERTY( index, "index", "indices" ),
		UF_PROPERTY( instance, "instance", "instances" ),
		UF_PROPERTY( indirect, "indirect", "draw commands" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Strip::properties() {
	using Self = uf::graph::Manifest::Strip;
	static const auto table = uf::property::table<Self>( "strip", {
		UF_PROPERTY( topology, "topology", "strip, else triangles" ),
		UF_PROPERTY( inputs, "inputs", "inputs" ),
		UF_PROPERTY( buffers, "buffers", "buffers" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Body::properties() {
	using Self = uf::graph::Manifest::Body;
	static const auto table = uf::property::table<Self>( "mesh body", {
		UF_PROPERTY( name, "name", "name" ),
		UF_PROPERTY( topology, "topology", "strip, else triangles" ),
		UF_PROPERTY( inputs, "inputs", "inputs" ),
		UF_PROPERTY( buffers, "buffers", "buffers" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Mesh::properties() {
	using Self = uf::graph::Manifest::Mesh;
	static const auto table = uf::property::table<Self>( "mesh", {
		UF_PROPERTY( name, "name", "name" ),
		UF_PROPERTY( topology, "topology", "strip, else triangles" ),
		UF_PROPERTY( inputs, "inputs", "inputs" ),
		UF_PROPERTY( buffers, "buffers", "buffers" ),
		UF_PROPERTY( min, "min", "minified" ),
		UF_PROPERTY( strip, "strip", "its strips" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Bvh::properties() {
	using Self = uf::graph::Manifest::Bvh;
	static const auto table = uf::property::table<Self>( "bvh", {
		UF_PROPERTY( name, "name", "its mesh" ),
		UF_PROPERTY( filename, "filename", "file, beside it" ),
		UF_PROPERTY( offset, "offset", "from" ),
		UF_PROPERTY( length, "length", "bytes" ),
		UF_PROPERTY( strip, "strip", "its strips'" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Animation::Count::properties() {
	using Self = uf::graph::Manifest::Animation::Count;
	static const auto table = uf::property::table<Self>( "animation values", {
		UF_PROPERTY( count, "count", "how many" ),
		UF_PROPERTY( offset, "offset", "from" ),
		UF_PROPERTY( length, "length", "bytes" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Animation::Sampler::properties() {
	using Self = uf::graph::Manifest::Animation::Sampler;
	static const auto table = uf::property::table<Self>( "animation sampler", {
		UF_PROPERTY( interpolator, "interpolator", "interpolator" ),
		UF_PROPERTY( inputs, "inputs", "times" ),
		UF_PROPERTY( outputs, "outputs", "values" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Animation::Channel::properties() {
	using Self = uf::graph::Manifest::Animation::Channel;
	static const auto table = uf::property::table<Self>( "animation channel", {
		UF_PROPERTY( path, "path", "what it moves" ),
		UF_PROPERTY( node, "node", "node" ),
		UF_PROPERTY( sampler, "sampler", "sampler" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Animation::properties() {
	using Self = uf::graph::Manifest::Animation;
	static const auto table = uf::property::table<Self>( "animation", {
		UF_PROPERTY( name, "name", "name" ),
		UF_PROPERTY( start, "start", "start" ),
		UF_PROPERTY( end, "end", "end" ),
		UF_PROPERTY( buffer, "buffer", "file" ),
		UF_PROPERTY( samplers, "samplers", "samplers" ),
		UF_PROPERTY( channels, "channels", "channels" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Skin::Matrices::properties() {
	using Self = uf::graph::Manifest::Skin::Matrices;
	static const auto table = uf::property::table<Self>( "skin matrices", {
		UF_PROPERTY( buffer, "buffer", "file" ),
		UF_PROPERTY( count, "count", "how many" ),
		UF_PROPERTY( offset, "offset", "from" ),
		UF_PROPERTY( length, "length", "bytes" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Skin::properties() {
	using Self = uf::graph::Manifest::Skin;
	static const auto table = uf::property::table<Self>( "skin", {
		UF_PROPERTY( name, "name", "name" ),
		UF_PROPERTY( joints, "joints", "joints' nodes" ),
		UF_PROPERTY( inverseBindMatrices, "inverseBindMatrices", "inverse bind matrices" ),
		UF_PROPERTY( posed, "posed", "a pose: joints where their nodes were put" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Player::properties() {
	using Self = uf::graph::Manifest::Player;
	static const auto table = uf::property::table<Self>( "player", {
		UF_PROPERTY( name, "name", "its animation" ),
		UF_PROPERTY( skin, "skin", "skin; -1 = none" ),
		UF_PROPERTY( speed, "speed", "speed" ),
		UF_PROPERTY( once, "once", "held at its end, else it loops" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::Node::properties() {
	using Self = uf::graph::Manifest::Node;
	static const auto table = uf::property::table<Self>( "node", {
		UF_PROPERTY( index, "index", "its place (read by nothing)" ),
		UF_PROPERTY( skin, "skin", "skin; -1 = none" ),
		UF_PROPERTY( mesh, "mesh", "mesh; -1 = none" ),
		UF_PROPERTY( parent, "parent", "parent; -1 = none" ),
		UF_PROPERTY( children, "children", "children" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Manifest::properties() {
	using Self = uf::graph::Manifest;
	static const auto table = uf::property::table<Self>( "graph manifest", {
		UF_PROPERTY( key, "key", "its key when saved" ),
		UF_PROPERTY( materials, "materials", "materials" ),
		UF_PROPERTY( textures, "textures", "textures" ),
		UF_PROPERTY( samplers, "samplers", "samplers" ),
		UF_PROPERTY( ambientProbes, "ambientProbes", "ambient probes" ),
		UF_PROPERTY( lightLayers, "lightLayers", "lightmaps' light layers" ),
		UF_PROPERTY( primitives, "primitives", "primitives" ),
		UF_PROPERTY( images, "images", "images" ),
		UF_PROPERTY( meshes, "meshes", "meshes" ),
		UF_PROPERTY( colliders, "colliders", "collision models" ),
		UF_PROPERTY( bvhs, "bvhs", "meshes' BVHs" ),
		UF_PROPERTY( animations, "animations", "animations, by name" ),
		UF_PROPERTY( skins, "skins", "skins" ),
		UF_PROPERTY( players, "players", "clips played on one skin each" ),
		UF_PROPERTY( nodes, "nodes", "nodes" ),
		UF_PROPERTY( root, "root", "its root" ),
	} );
	return table;
}

namespace {
	const ext::json::Value& none() { static const ext::json::Value value; return value; }
	const ext::json::Value& at( const ext::json::Value& json, const char* key ) { return ext::json::isObject( json ) && json.contains( key ) ? json[key] : ::none(); }
	// what says nothing: null, "", false, [] or {} of nothing (what each of the manifest's is as made)
	bool unsaid( const ext::json::Value& v ) {
		if ( v.is_null() ) return true;
		if ( v.is_string() ) return v.as<uf::stl::string>( "" ).empty();
		if ( v.is_boolean() ) return !v.as<bool>( false );
		if ( v.is_array() ) return v.empty();
		if ( !v.is_object() ) return false;
		bool any = false;
		ext::json::forEach( v, [&]( const ext::json::Value& member, bool& stop ) { stop = any = !::unsaid( member ); } );
		return !any;
	}
	// what says nothing taken out of an object, its members' too (an array's places kept)
	void lean( ext::json::Value& json ) {
		if ( json.is_array() ) { ext::json::forEach( json, []( ext::json::Value& element ) { ::lean( element ); } ); return; }
		if ( !json.is_object() ) return;
		uf::stl::vector<uf::stl::string> left;
		ext::json::forEach( json, [&]( const uf::stl::string& key, ext::json::Value& member ) {
			::lean( member );
			if ( ::unsaid( member ) ) left.emplace_back( key );
		});
		for ( const auto& key : left ) ( (ext::json::base_value&) json ).erase( key );
	}
	// what `said` says is all in `written` (its descriptions aside: read as they are): nothing of it is lost in its bytes
	bool kept( const ext::json::Value& written, const ext::json::Value& said ) {
		if ( ::unsaid( said ) ) return true;
		if ( said.is_object() ) {
			if ( !written.is_object() ) return false;
			bool all = true;
			ext::json::forEach( said, [&]( const uf::stl::string& key, const ext::json::Value& member, bool& stop ) {
				if ( key == "imported" || key == "description" ) return;
				stop = !( all = ::kept( ::at( written, key.c_str() ), member ) );
			});
			return all;
		}
		if ( said.is_array() ) {
			if ( !written.is_array() || written.size() != said.size() ) return false;
			for ( size_t i = 0; i < said.size(); ++i ) if ( !::kept( written[i], said[i] ) ) return false;
			return true;
		}
		if ( said.is_number() && written.is_number() && ( said.is_number_float() || written.is_number_float() ) ) return (float) said.as<double>( 0 ) == (float) written.as<double>( 0 ); // (a float's)
		return (const ext::json::base_value&) said == (const ext::json::base_value&) written;
	}

	using Described = std::shared_ptr<const uf::description::Description>;
	// its bytes, read from wherever they are (paths as they are: none from its file's folder)
	void put( uf::stl::writer& w, const Described& description ) {
		if ( !description ) { w.varint( 0 ); return; }
		uf::stl::vector<uint8_t> bytes;
		if ( description->source.empty() ) bytes = uf::description::toStream( *description );
		else {
			auto apart = *description;
			apart.source.clear();
			bytes = uf::description::toStream( apart );
		}
		w.varint( bytes.size() );
		w.bytes( bytes.data(), bytes.size() );
	}
	bool get( uf::stl::reader& r, Described& description ) {
		const size_t size = (size_t) r.varint();
		if ( !r.ok() || size > r.remaining() ) return false;
		if ( size == 0 ) { description = nullptr; return true; }
		uf::stl::vector<uint8_t> bytes( size );
		r.bytes( bytes.data(), size );
		if ( !r.ok() ) return false;
		description = std::make_shared<const uf::description::Description>( uf::description::fromStream( bytes ) );
		return true;
	}
}

ext::json::Value uf::graph::Manifest::toJson() const {
	ext::json::Value json;
	uf::property::save( properties(), this, json );
	::lean( json );
	if ( !ext::json::isObject( json ) ) json = ext::json::object();
	if ( imported ) json["imported"] = uf::description::toJson( *imported );
	for ( size_t i = 0; i < nodes.size(); ++i ) if ( nodes[i].description ) json["nodes"][i]["description"] = uf::description::toJson( *nodes[i].description );
	if ( root.description ) json["root"]["description"] = uf::description::toJson( *root.description );
	return json;
}
bool uf::graph::Manifest::fromJson( const ext::json::Value& json, const uf::stl::string& folder ) {
	*this = {};
	if ( !ext::json::isObject( json ) ) return false;
	uf::property::load( properties(), this, json );
	// (what nothing claims kept for its scripts, as its bytes keep it)
	const auto described = [&]( const ext::json::Value& said ) -> ::Described {
		return ext::json::isObject( said ) ? std::make_shared<const uf::description::Description>( uf::description::fromJson( said, "", folder, NULL, true ) ) : nullptr;
	};
	imported = described( ::at( json, "imported" ) );
	const auto& said = ::at( json, "nodes" );
	for ( size_t i = 0; i < nodes.size() && ext::json::isArray( said ) && i < said.size(); ++i ) nodes[i].description = described( ::at( said[i], "description" ) );
	root.description = described( ::at( ::at( json, "root" ), "description" ) );
	return true;
}
uf::stl::vector<uint8_t> uf::graph::Manifest::toBytes() const {
	uf::stl::writer w;
	w.u32( ::MAGIC );
	w.u16( ::VERSION );
	w.u16( 0 );
	uf::property::packAll( properties(), this, w );
	// its descriptions after: the import's, each node's, the root's (none: 0)
	::put( w, imported );
	w.varint( nodes.size() );
	for ( const auto& node : nodes ) ::put( w, node.description );
	::put( w, root.description );
	return w.data();
}
bool uf::graph::Manifest::fromBytes( const uf::stl::vector<uint8_t>& bytes ) {
	*this = {};
	uf::stl::reader r( bytes.data(), bytes.size() );
	if ( bytes.size() < 8 || r.u32() != ::MAGIC || r.u16() != ::VERSION ) return false;
	r.u16();
	if ( !uf::property::unpackAll( properties(), this, r ) || !::get( r, imported ) ) return false;
	if ( (size_t) r.varint() != nodes.size() ) return false;
	for ( auto& node : nodes ) if ( !::get( r, node.description ) ) return false;
	return ::get( r, root.description ) && r.ok();
}
bool uf::graph::readManifest( const uf::stl::string& filename, Manifest& manifest, const uf::stl::string& folder, bool* refused ) {
	manifest = {};
	if ( refused ) *refused = false;
	if ( uf::vfs::format( filename ) == "native" ) {
		uf::stl::vector<uint8_t> bytes;
		if ( !uf::vfs::read( filename, bytes ) ) return false;
		if ( manifest.fromBytes( bytes ) ) return true;
		UF_MSG_ERROR( "{}: an export of another form (its bytes are not this build's, version {}): export it again from its source", filename, ::VERSION );
		if ( refused ) *refused = true;
		return false;
	}
	uf::Serializer serializer;
	if ( !serializer.readFromFile( filename ) ) return false;
	const ext::json::Value& json = serializer;
	// one written before its nodes were their descriptions (its `metadata`): not read (half of what it is would be lost: what its importer said of it,
	// that a map is not baked)
	const auto& nodes = ::at( json, "nodes" );
	const auto has = []( const ext::json::Value& v, const char* key ) { return ext::json::isObject( v ) && v.contains( key ); };
	if ( has( json, "metadata" ) || ( ext::json::isArray( nodes ) && nodes.size() > 0 && has( nodes[0], "transform" ) ) ) {
		UF_MSG_ERROR( "{}: an export of an older form (its nodes not wholly their descriptions): export it again from its source", filename );
		if ( refused ) *refused = true;
		return false;
	}
	if ( has( json, "made" ) ) UF_MSG_WARNING( "{}: an export of an older form (what its importer made beside its parts apart from its description): its regions, ways and sounds are not read, export it again", filename );
	return manifest.fromJson( json, folder );
}

// a pack's graph.json: its bytes, made of its JSON where nothing it says has no place in them (else kept as its JSON); read back as JSON
static uf::StaticInitialization graphManifestConverter( []{
	uf::pack::Converter converter;
	converter.pack = []( const uf::stl::string& path, const ext::json::Value& json, const uf::stl::string&, uf::stl::vector<uint8_t>& bytes ) {
		if ( uf::io::filename( path ) != "graph.json" ) return false;
		uf::graph::Manifest manifest;
		if ( !manifest.fromJson( json ) || !::kept( manifest.toJson(), json ) ) return false;
		bytes = manifest.toBytes();
		return true;
	};
	converter.unpack = []( const uf::stl::string& path, const uf::stl::vector<uint8_t>& bytes, const uf::stl::string&, ext::json::Value& json ) {
		uf::graph::Manifest manifest;
		if ( uf::io::filename( path ) != "graph.json" || !manifest.fromBytes( bytes ) ) return false;
		json = manifest.toJson();
		return true;
	};
	uf::pack::registerConverter( converter );
} );
