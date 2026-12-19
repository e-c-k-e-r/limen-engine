// a saved graph's description (its graph.json) as bytes, as a pack holds it: each table's fields in the order the exporter writes them, typed, no names;
// its metadata as what its importer made (pod::Graph::Made) and its description's values, each node's as its description's bytes. Read back as the
// tree the reader reads
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/description/description.h>
#include <uf/engine/asset/pack.h>
#include <uf/utils/memory/reader.h>
#include <uf/utils/memory/writer.h>
#include <uf/utils/io/vfs.h>

#include <deque>
#include <functional>

namespace {
	constexpr uint32_t MAGIC = 0x47524655; // "UFRG"
	constexpr uint16_t VERSION = 1;

	enum class Kind : uint8_t { STR, UINT, INT, F32, BOOL, ARR, OBJ, MAP, LEVEL, METADATA, NODE };
	struct Shape {
		Kind kind = Kind::STR;
		uf::stl::vector<std::pair<const char*, const Shape*>> fields; // (OBJ)
		const Shape* element = nullptr; // (ARR, MAP)
	};
	std::deque<Shape>& shapes() { static std::deque<Shape> made; return made; }
	const Shape* of( Kind kind ) { auto& s = shapes().emplace_back(); s.kind = kind; return &s; }
	const Shape* arr( const Shape* element ) { auto& s = shapes().emplace_back(); s.kind = Kind::ARR; s.element = element; return &s; }
	const Shape* map( const Shape* element ) { auto& s = shapes().emplace_back(); s.kind = Kind::MAP; s.element = element; return &s; }
	const Shape* obj( std::initializer_list<std::pair<const char*, const Shape*>> fields ) { auto& s = shapes().emplace_back(); s.kind = Kind::OBJ; s.fields.assign( fields.begin(), fields.end() ); return &s; }

	// what the exporter writes (uf::graph::save)
	const Shape* graphShape() {
		static const Shape* made = []{
			const auto* STR = of( Kind::STR ); const auto* UINT = of( Kind::UINT ); const auto* INT = of( Kind::INT ); const auto* F32 = of( Kind::F32 ); const auto* BOOL = of( Kind::BOOL );
			const auto* floats = arr( F32 );
			const auto* range = obj( { { "filename", STR }, { "offset", UINT }, { "length", UINT } } );
			const auto* descriptor = obj( { { "offset", UINT }, { "size", UINT }, { "format", INT }, { "name", STR }, { "type", INT }, { "components", UINT },
				{ "quantization", obj( { { "scale", floats }, { "offset", floats } } ) }, { "encoding", STR } } );
			const auto* attribute = obj( { { "descriptor", descriptor }, { "buffer", INT }, { "offset", UINT }, { "stride", UINT }, { "length", UINT } } );
			const auto* input = obj( { { "count", UINT }, { "first", UINT }, { "size", UINT }, { "offset", UINT }, { "attributes", arr( attribute ) } } );
			const auto* inputs = obj( { { "vertex", input }, { "index", input }, { "instance", input }, { "indirect", input } } );
			const auto* strip = obj( { { "topology", STR }, { "inputs", inputs }, { "buffers", arr( range ) } } );
			const auto* body = obj( { { "name", STR }, { "topology", STR }, { "inputs", inputs }, { "buffers", arr( range ) } } );
			const auto* mesh = obj( { { "name", STR }, { "topology", STR }, { "inputs", inputs }, { "buffers", arr( range ) }, { "min", body }, { "strip", strip } } );
			const auto* bvh = obj( { { "name", STR }, { "filename", STR }, { "offset", UINT }, { "length", UINT }, { "strip", range } } );
			const auto* table = obj( { { "names", arr( STR ) }, { "buffer", STR }, { "count", UINT }, { "length", UINT }, { "paths", arr( STR ) } } );
			const auto* sampler = obj( { { "min", STR }, { "mag", STR }, { "u", STR }, { "v", STR }, { "w", STR } } );
			const auto* samplers = obj( { { "names", arr( STR ) }, { "descriptors", arr( sampler ) } } );
			const auto* blob = obj( { { "buffer", STR }, { "length", UINT } } );
			const auto* tile = obj( { { "x", UINT }, { "y", UINT }, { "w", UINT }, { "h", UINT }, { "base", UINT }, { "layers", arr( obj( { { "id", INT }, { "length", UINT } } ) ) } } );
			const auto* layers = obj( { { "atlases", arr( obj( { { "image", STR }, { "tiles", arr( tile ) } } ) ) }, { "levels", arr( of( Kind::LEVEL ) ) }, { "presetStyles", BOOL }, { "buffer", STR }, { "length", UINT } } );
			const auto* primitive = obj( { { "name", STR }, { "count", UINT }, { "offset", UINT }, { "length", UINT } } );
			const auto* image = obj( { { "name", STR }, { "format", INT }, { "layers", UINT }, { "key", STR }, { "filename", STR }, { "offset", UINT }, { "length", UINT },
				{ "dtex", obj( { { "filename", STR }, { "offset", UINT }, { "length", UINT }, { "format", STR } } ) } } );
			const auto* count = obj( { { "count", UINT }, { "offset", UINT }, { "length", UINT } } );
			const auto* animation = obj( { { "name", STR }, { "start", F32 }, { "end", F32 }, { "buffer", STR },
				{ "samplers", arr( obj( { { "interpolator", STR }, { "inputs", count }, { "outputs", count } } ) ) },
				{ "channels", arr( obj( { { "path", STR }, { "node", INT }, { "sampler", UINT } } ) ) } } );
			const auto* skin = obj( { { "name", STR }, { "joints", arr( INT ) }, { "inverseBindMatrices", obj( { { "buffer", STR }, { "count", UINT }, { "offset", UINT }, { "length", UINT } } ) } } );
			const auto* transform = obj( { { "position", floats }, { "orientation", floats }, { "scale", floats } } );
			const auto* node = obj( { { "name", STR }, { "index", INT }, { "skin", INT }, { "mesh", INT }, { "parent", INT }, { "children", arr( INT ) }, { "transform", transform }, { "metadata", of( Kind::NODE ) } } );
			return obj( { { "metadata", of( Kind::METADATA ) }, { "materials", table }, { "textures", table }, { "lights", table }, { "samplers", samplers },
				{ "ambientProbes", blob }, { "lightLayers", layers }, { "primitives", arr( primitive ) }, { "images", arr( image ) }, { "meshes", arr( mesh ) },
				{ "colliders", arr( mesh ) }, { "bvhs", arr( bvh ) }, { "animations", map( animation ) }, { "skins", arr( skin ) }, { "nodes", arr( node ) }, { "root", node } } );
		}();
		return made;
	}

	const ext::json::Value& none() { static const ext::json::Value value; return value; }
	const ext::json::Value& at( const ext::json::Value& json, const char* key ) { return ext::json::isObject( json ) && json.contains( key ) ? json[key] : ::none(); }
	void blob( uf::stl::writer& w, const uf::stl::vector<uint8_t>& bytes ) { w.varint( bytes.size() ); w.bytes( bytes.data(), bytes.size() ); }
	bool blob( uf::stl::reader& r, uf::stl::vector<uint8_t>& bytes ) {
		const size_t size = (size_t) r.varint();
		if ( !r.ok() || size > r.remaining() ) return false;
		bytes.resize( size );
		r.bytes( bytes.data(), size );
		return r.ok();
	}
	// (deep: what `made` says taken out of `json`)
	void subtract( ext::json::Value& json, const ext::json::Value& made ) {
		if ( !ext::json::isObject( json ) || !ext::json::isObject( made ) ) return;
		ext::json::forEach( made, [&]( const uf::stl::string& key, const ext::json::Value& value ) {
			if ( !json.contains( key ) ) return;
			if ( ext::json::isObject( value ) && ext::json::isObject( json[key] ) ) { subtract( json[key], value ); if ( json[key].empty() ) json.erase( key ); }
			else json.erase( key );
		});
	}
	// a node's metadata (what its entity is made of: uf::graph's metadataOf, a description's keys with its metadata's beside them) as an entity's
	// description, and back
	const char* const FIELDS[] = { "name", "type", "behaviors", "assets", "import", "imports", "include", "includes", "system", "source", "root", "ignore", "static", "id", "parent", "entities", "next id", "transform" };
	ext::json::Value asDescription( const ext::json::Value& metadata ) {
		ext::json::Value out = ext::json::object(), keys = metadata;
		for ( const char* key : ::FIELDS ) if ( keys.contains( key ) ) { out[key] = keys[key]; keys.erase( key ); }
		if ( keys.contains( "metadata" ) && ext::json::isObject( keys["metadata"] ) ) { ext::json::Value inner = keys["metadata"]; keys.erase( "metadata" ); ext::json::overlay( inner, keys ); keys = inner; }
		out["metadata"] = keys;
		return out;
	}
	ext::json::Value fromDescription( const ext::json::Value& description ) {
		ext::json::Value out = ext::json::isObject( ::at( description, "metadata" ) ) ? description["metadata"] : ext::json::Value();
		if ( !ext::json::isObject( out ) ) { out = ext::json::Value(); static_cast<ext::json::base_value&>( out ) = ext::json::base_value::object(); }
		for ( const char* key : ::FIELDS ) if ( !::at( description, key ).is_null() ) out[key] = description[key];
		return out;
	}

	bool writeShape( uf::stl::writer& w, const ext::json::Value& v, const Shape& shape, const uf::stl::string& path, uf::stl::vector<uf::stl::string>& unsaid ) {
		const auto wrong = [&]{ unsaid.emplace_back( path.empty() ? "(the graph)" : path ); return false; };
		switch ( shape.kind ) {
			case Kind::STR: if ( !v.is_string() ) return wrong(); w.string( v.as<uf::stl::string>() ); return true;
			case Kind::UINT: if ( !v.is_number() || ( v.is_number_integer() && v.as<int64_t>( 0 ) < 0 ) ) return wrong(); w.varint( v.as<uint64_t>( 0 ) ); return true;
			case Kind::INT: if ( !v.is_number() ) return wrong(); w.zigzag( v.as<int64_t>( 0 ) ); return true;
			case Kind::F32: if ( !v.is_number() ) return wrong(); uf::property::bytes::put( w, v.as<float>( 0.0f ) ); return true;
			case Kind::BOOL: if ( !v.is_boolean() ) return wrong(); w.u8( v.as<bool>() ? 1 : 0 ); return true;
			case Kind::LEVEL: {
				if ( !ext::json::isArray( v ) || v.size() != 2 ) return wrong();
				w.zigzag( v[0].as<int64_t>( 0 ) ); uf::property::bytes::put( w, v[1].as<float>( 0.0f ) );
				return true;
			}
			case Kind::ARR: {
				if ( v.is_null() ) { w.varint( 0 ); return true; }
				if ( !ext::json::isArray( v ) ) return wrong();
				w.varint( v.size() );
				bool ok = true;
				for ( size_t i = 0; i < v.size(); ++i ) ok = writeShape( w, v[i], *shape.element, path + "[" + std::to_string( i ) + "]", unsaid ) && ok;
				return ok;
			}
			case Kind::MAP: {
				if ( v.is_null() ) { w.varint( 0 ); return true; }
				if ( !ext::json::isObject( v ) ) return wrong();
				w.varint( v.size() );
				bool ok = true;
				ext::json::forEach( v, [&]( const uf::stl::string& key, const ext::json::Value& item ) { w.string( key ); ok = writeShape( w, item, *shape.element, path + "." + key, unsaid ) && ok; } );
				return ok;
			}
			case Kind::OBJ: {
				if ( !ext::json::isObject( v ) ) return wrong();
				// (what says nothing, null, [] or {} of nothing, is not there)
				const std::function<bool( const ext::json::Value& )> said = [&]( const ext::json::Value& item ) {
					if ( item.is_null() ) return false;
					if ( item.is_array() ) return !item.empty();
					if ( !item.is_object() ) return true;
					bool any = false;
					ext::json::forEach( item, [&]( const ext::json::Value& member ) { any = any || said( member ); } );
					return any;
				};
				uint64_t present = 0;
				for ( size_t i = 0; i < shape.fields.size(); ++i ) if ( said( ::at( v, shape.fields[i].first ) ) ) present |= uint64_t( 1 ) << i;
				bool ok = true;
				ext::json::forEach( v, [&]( const uf::stl::string& key, const ext::json::Value& item ) {
					if ( !said( item ) ) return;
					for ( const auto& field : shape.fields ) if ( key == field.first ) return;
					unsaid.emplace_back( path.empty() ? key : path + "." + key );
					ok = false;
				});
				w.varint( present );
				for ( size_t i = 0; i < shape.fields.size(); ++i ) if ( present & ( uint64_t( 1 ) << i ) ) {
					const auto* key = shape.fields[i].first;
					ok = writeShape( w, v[key], *shape.fields[i].second, path.empty() ? uf::stl::string( key ) : path + "." + key, unsaid ) && ok;
				}
				return ok;
			}
			// what its importer made, then what else it says as its description's values (`graph.*`)
			case Kind::METADATA: {
				if ( !ext::json::isObject( v ) ) return wrong();
				pod::Graph::Made made;
				uf::graph::loadMade( made, v );
				uf::graph::packMade( made, w );
				ext::json::Value said;
				uf::graph::saveMade( made, said );
				ext::json::Value rest = v;
				::subtract( rest, said );
				ext::json::Value description;
				description["metadata"]["graph"] = rest;
				uf::description::Report report;
				::blob( w, uf::description::toStream( uf::description::fromJson( description, "", "", &report, true ) ) );
				for ( const auto& key : report.unclaimed ) unsaid.emplace_back( "metadata." + key + " (kept as its scripts' to read)" );
				return true;
			}
			case Kind::NODE: {
				if ( !ext::json::isObject( v ) ) return wrong();
				uf::description::Report report;
				::blob( w, uf::description::toStream( uf::description::fromJson( ::asDescription( v ), "", "", &report, true ) ) );
				for ( const auto& key : report.unclaimed ) unsaid.emplace_back( path + "." + key + " (kept as its scripts' to read)" );
				return true;
			}
		}
		return wrong();
	}

	bool readShape( uf::stl::reader& r, ext::json::Value& v, const Shape& shape ) {
		switch ( shape.kind ) {
			case Kind::STR: v = r.string(); break;
			case Kind::UINT: v = (uint64_t) r.varint(); break;
			case Kind::INT: v = (int64_t) r.zigzag(); break;
			case Kind::F32: { float f = 0; uf::property::bytes::get( r, f ); v = f; } break;
			case Kind::BOOL: v = r.u8() != 0; break;
			case Kind::LEVEL: { v = ext::json::array(); v.emplace_back( (int64_t) r.zigzag() ); float f = 0; uf::property::bytes::get( r, f ); v.emplace_back( f ); } break;
			case Kind::ARR: {
				v = ext::json::array();
				const size_t n = (size_t) r.varint();
				for ( size_t i = 0; i < n && r.ok(); ++i ) if ( !readShape( r, v.emplace_back(), *shape.element ) ) return false;
			} break;
			case Kind::MAP: {
				v = ext::json::object();
				const size_t n = (size_t) r.varint();
				for ( size_t i = 0; i < n && r.ok(); ++i ) { const auto key = r.string(); if ( !readShape( r, v[key], *shape.element ) ) return false; }
			} break;
			case Kind::OBJ: {
				v = ext::json::object();
				const uint64_t present = r.varint();
				for ( size_t i = 0; i < shape.fields.size() && r.ok(); ++i ) if ( present & ( uint64_t( 1 ) << i ) ) {
					if ( !readShape( r, v[shape.fields[i].first], *shape.fields[i].second ) ) return false;
				}
			} break;
			case Kind::METADATA: {
				pod::Graph::Made made;
				if ( !uf::graph::unpackMade( made, r ) ) return false;
				v = ext::json::object();
				uf::graph::saveMade( made, v );
				uf::stl::vector<uint8_t> bytes;
				if ( !::blob( r, bytes ) ) return false;
				const auto description = uf::description::toJson( uf::description::fromStream( bytes ) );
				const auto& graph = ::at( ::at( description, "metadata" ), "graph" );
				if ( ext::json::isObject( graph ) ) ext::json::overlay( v, graph );
			} break;
			case Kind::NODE: {
				uf::stl::vector<uint8_t> bytes;
				if ( !::blob( r, bytes ) ) return false;
				v = ::fromDescription( uf::description::toJson( uf::description::fromStream( bytes ) ) );
			} break;
		}
		return r.ok();
	}
}

bool uf::graph::toNative( const ext::json::Value& graph, uf::stl::vector<uint8_t>& out, uf::stl::vector<uf::stl::string>* unsaid ) {
	uf::stl::writer w;
	w.u32( ::MAGIC );
	w.u16( ::VERSION );
	w.u16( 0 );
	uf::stl::vector<uf::stl::string> missed;
	const bool ok = ::writeShape( w, graph, *::graphShape(), "", missed );
	if ( unsaid ) *unsaid = missed;
	if ( !ok ) return false;
	out = w.data();
	return true;
}
bool uf::graph::fromNative( const uf::stl::vector<uint8_t>& bytes, ext::json::Value& graph ) {
	uf::stl::reader r( bytes.data(), bytes.size() );
	if ( bytes.size() < 8 || r.u32() != ::MAGIC || r.u16() > ::VERSION ) return false;
	r.u16();
	return ::readShape( r, graph, *::graphShape() );
}
bool uf::graph::readDescription( const uf::stl::string& filename, ext::json::Value& graph ) {
	if ( uf::vfs::format( filename ) == "native" ) {
		uf::stl::vector<uint8_t> bytes;
		return uf::vfs::read( filename, bytes ) && uf::graph::fromNative( bytes, graph );
	}
	uf::Serializer serializer;
	if ( !serializer.readFromFile( filename ) ) return false;
	graph = (const ext::json::Value&) serializer;
	return true;
}

static uf::StaticInitialization GraphConverter( []{
	uf::pack::Converter converter;
	converter.pack = []( const uf::stl::string& path, const ext::json::Value& json, const uf::stl::string&, uf::stl::vector<uint8_t>& bytes ) {
		return uf::io::filename( path ) == "graph.json" && uf::graph::toNative( json, bytes );
	};
	converter.unpack = []( const uf::stl::string& path, const uf::stl::vector<uint8_t>& bytes, const uf::stl::string&, ext::json::Value& json ) {
		return uf::io::filename( path ) == "graph.json" && uf::graph::fromNative( bytes, json );
	};
	uf::pack::registerConverter( converter );
} );
