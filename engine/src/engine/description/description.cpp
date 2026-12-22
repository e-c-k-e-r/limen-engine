// an entity's description, built from JSON, bytes or code to the same bytes; see description.h
#include <limen/utils/singletons/pre_main.h>
#include <limen/engine/description/description.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/engine/asset/asset.h>
#include <limen/engine/asset/pack.h>
#include <limen/utils/serialize/serializer.h>
#include <limen/utils/math/hash.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/memory/reader.h>
#include <limen/utils/memory/writer.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/memory/map.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/memory/unordered_set.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <mutex>
#include <new>

namespace {
	using limen::description::Description;
	using limen::description::Id;
	using limen::description::Path;

	// every bound table's paths by hash and by name, former names too, and each dotted prefix of a name
	struct Registry {
		limen::stl::vector<Path> paths; // sorted by hash
		limen::stl::unordered_map<limen::stl::string, limen::stl::vector<const Path*>> names;
		limen::stl::unordered_set<limen::stl::string> known;
		size_t bound = 0;
	};
	std::mutex registryMutex;
	const Registry& registry() {
		static Registry cached;
		std::lock_guard<std::mutex> lock( registryMutex );
		const auto& bindings = limen::property::bindings();
		if ( cached.bound == bindings.size() && !cached.paths.empty() ) return cached;
		Registry r;
		r.bound = bindings.size();
		// tables sorted by name then first property: the same order on every build that has them
		limen::stl::vector<const limen::property::Binding*> sorted;
		for ( const auto& binding : bindings ) {
			if ( !binding.table || binding.table->properties.empty() ) continue;
			if ( !binding.table->construct ) { LIMEN_MSG_WARNING( "the table {} is made of no struct: no description says it", binding.table->name ); continue; }
			sorted.emplace_back( &binding );
		}
		std::stable_sort( sorted.begin(), sorted.end(), []( const auto* a, const auto* b ) {
			if ( a->table->name != b->table->name ) return a->table->name < b->table->name;
			return a->table->properties.front().name < b->table->properties.front().name;
		});
		for ( size_t rank = 0; rank < sorted.size(); ++rank ) {
			const auto& table = *sorted[rank]->table;
			for ( size_t index = 0; index < table.properties.size(); ++index ) {
				const auto& property = table.properties[index];
				Path path;
				path.hash = limen::description::hashOf( property.name );
				path.binding = sorted[rank];
				path.property = &property;
				path.rank = (uint16_t) rank;
				path.index = (uint16_t) index;
				path.components = property.codec->components;
				if ( property.codec->pack && property.codec->unpack ) r.paths.emplace_back( path );
				else { LIMEN_MSG_ERROR( "{} ({}): its codec has no bytes, no description says it", property.name, table.name ); }
			}
		}
		std::stable_sort( r.paths.begin(), r.paths.end(), []( const Path& a, const Path& b ) { return a.hash < b.hash; } );
		for ( size_t i = 1; i < r.paths.size(); ++i ) {
			const auto& a = r.paths[i - 1], & b = r.paths[i];
			if ( a.hash != b.hash ) continue;
			if ( a.property->name != b.property->name ) {
			#if LIMEN_DEV_ENV
				LIMEN_ASSERT_MSG( false, "{} and {} have one hash", a.property->name, b.property->name );
			#endif
				LIMEN_MSG_ERROR( "{} and {} have one hash: rename one", a.property->name, b.property->name );
			}
			// one name, one type: values are packed as the first table's
			else if ( a.property->codec->pack != b.property->codec->pack ) {
			#if LIMEN_DEV_ENV
				LIMEN_ASSERT_MSG( false, "{} is a {} in {} and a {} in {}", a.property->name, a.property->codec->type, a.binding->table->name, b.property->codec->type, b.binding->table->name );
			#endif
				LIMEN_MSG_ERROR( "{} is a {} in {} and a {} in {}: make them one type", a.property->name, a.property->codec->type, a.binding->table->name, b.property->codec->type, b.binding->table->name );
			}
		}
		for ( const auto& path : r.paths ) {
			r.names[path.property->name].emplace_back( &path );
			for ( const auto& older : path.property->formerly ) r.names[older].emplace_back( &path );
		}
		for ( const auto& [ name, _ ] : r.names ) for ( size_t at = name.find( '.' ); at != limen::stl::string::npos; at = name.find( '.', at + 1 ) ) r.known.insert( name.substr( 0, at ) );
		cached = std::move( r );
		return cached;
	}

	// a default-constructed struct per table, to read values into
	struct Scratch {
		limen::stl::unordered_map<const limen::property::Table*, void*> structs;
		void* of( const limen::property::Table& table ) {
			auto& at = structs[&table];
			if ( !at ) {
				at = ::operator new( table.size, std::align_val_t( std::max<size_t>( table.align, alignof( std::max_align_t ) ) ) );
				table.construct( at );
			}
			return at;
		}
		~Scratch() {
			for ( auto& [ table, at ] : structs ) {
				table->destroy( at );
				::operator delete( at, std::align_val_t( std::max<size_t>( table->align, alignof( std::max_align_t ) ) ) );
			}
		}
	};

	// a value being built: its path, bytes and which components are given
	struct Record {
		const Path* path = nullptr;
		uint32_t hash = 0;
		uint8_t mask = 0;
		limen::stl::vector<uint8_t> payload;
	};
	bool before( const Record& a, const Record& b ) {
		if ( a.path && b.path ) return a.path->rank != b.path->rank ? a.path->rank < b.path->rank : a.path->index < b.path->index;
		if ( a.path != b.path ) return a.path != nullptr; // unknown ones last
		return a.hash < b.hash;
	}
	void encode( limen::stl::vector<Record>& records, limen::description::Values& values ) {
		std::stable_sort( records.begin(), records.end(), ::before );
		limen::stl::vector<uint8_t> bytes;
		limen::stl::writer w( bytes );
		for ( const auto& record : records ) {
			w.pad( 4 );
			w.u32( record.hash );
			w.u32( (uint32_t) record.payload.size() | ( (uint32_t) record.mask << 24 ) );
			w.bytes( record.payload.data(), record.payload.size() );
		}
		w.pad( 4 );
		values.bytes = std::move( bytes );
	}
	limen::stl::vector<Record> records( const limen::description::Values& values ) {
		limen::stl::vector<Record> out;
		for ( const auto& value : limen::description::valuesOf( values ) ) {
			auto& record = out.emplace_back();
			record.hash = value.hash;
			record.mask = value.mask;
			record.payload.assign( value.data, value.data + value.size );
			const auto found = limen::description::paths( value.hash );
			record.path = found.empty() ? nullptr : found.front();
		}
		return out;
	}
	const Path* pathOf( uint32_t hash ) {
		const auto found = limen::description::paths( hash );
		return found.empty() ? nullptr : found.front();
	}

	const ext::json::Value& none() { static const ext::json::Value value; return value; }
	// the member at a dotted path, objects made on the way
	ext::json::Value& memberAt( ext::json::Value& json, const limen::stl::string& path ) {
		ext::json::Value* v = &json;
		for ( const auto& key : limen::string::split( path, "." ) ) {
			if ( !ext::json::isObject( *v ) ) *v = ext::json::object();
			v = &(*v)[key];
		}
		return *v;
	}
	const ext::json::Value& at( const ext::json::Value& json, const char* key ) { return ext::json::isObject( json ) && json.contains( key ) ? json[key] : ::none(); }
	// false for null and for objects holding only nulls
	bool nonEmpty( const ext::json::Value& value ) {
		if ( ext::json::isNull( value ) ) return false;
		if ( !ext::json::isObject( value ) ) return true;
		bool any = false;
		ext::json::forEach( value, [&]( const limen::stl::string&, const ext::json::Value& member ) { any = any || ::nonEmpty( member ); } );
		return any;
	}
	// keys a file uses for itself; any other root key is a system property
	const char* const FIELDS[] = { "name", "type", "behaviors", "assets", "import", "imports", "include", "includes", "metadata", "system", "source", "root", "ignore", "static", "transient", "id", "parent", "entities", "next id", "transform" };
	const char* const TRANSFORM[] = { "position", "orientation", "scale", "rotation", "reference", "offset", "parent", "reorient" };
	template<size_t N> bool among( const char* const (&list)[N], const limen::stl::string& key ) { for ( const char* k : list ) if ( key == k ) return true; return false; }

	void note( limen::description::Report* report, const limen::stl::string& text ) {
		if ( report ) report->messages.emplace_back( text );
		else LIMEN_MSG_WARNING( "{}", text );
	}

	// unclaimed keys the cache read, dev builds
	struct Unclaimed {
		std::mutex mutex;
		limen::stl::map<limen::stl::string, limen::stl::string> keys; // key -> a file that has it
	};
	Unclaimed& unclaimedStore() { static Unclaimed store; return store; }

	limen::stl::vector<limen::stl::string> namesOf( const limen::stl::string& name ) {
		limen::stl::vector<limen::stl::string> out;
		if ( !limen::instantiator::objectBehaviors( name, out ) ) out.emplace_back( name );
		return out;
	}
	const pod::Behavior* behaviorOf( const limen::stl::string& name ) {
		return limen::instantiator::behaviorOf( name );
	}
	limen::stl::string nameOf( const pod::Behavior* behavior ) {
		return limen::instantiator::behaviorNameOf( behavior );
	}
	void addBehavior( Description& d, const limen::stl::string& entry, limen::description::Report* report ) {
		for ( const auto& name : ::namesOf( entry ) ) {
			const auto* behavior = ::behaviorOf( name );
			if ( !behavior ) { ::note( report, FMT_FORMAT( "no behavior named {}{}", name, d.source.empty() ? "" : FMT_FORMAT( " (in {})", d.source ) ) ); continue; }
			if ( std::find( d.behaviors.begin(), d.behaviors.end(), behavior ) == d.behaviors.end() ) d.behaviors.emplace_back( behavior );
		}
	}

	pod::Vector3f vec3( const ext::json::Value& json, const pod::Vector3f& fallback ) { return limen::vector::decode<float, 3>( json, fallback ); }

	void readTransform( Description& d, const ext::json::Value& json ) {
		if ( !ext::json::isObject( json ) ) return;
		auto& t = d.transform;
		if ( ::nonEmpty( ::at( json, "position" ) ) ) { t.position = ::vec3( json["position"], t.position ); d.transformSet |= Description::POSITION; }
		if ( ::nonEmpty( ::at( json, "scale" ) ) ) { t.scale = ::vec3( json["scale"], t.scale ); d.transformSet |= Description::SCALE; }
		if ( ::nonEmpty( ::at( json, "orientation" ) ) ) { t.orientation = limen::vector::decode<float, 4>( json["orientation"], t.orientation ); d.transformSet |= Description::ORIENTATION; }
		const auto& rotation = ::at( json, "rotation" );
		if ( ext::json::isObject( rotation ) && !ext::json::isNull( ::at( rotation, "axis" ) ) && !ext::json::isNull( ::at( rotation, "angle" ) ) ) {
			t.orientation = limen::quaternion::axisAngle( ::vec3( rotation["axis"], {} ), rotation["angle"].as<float>( 0.0f ) );
			d.transformSet |= Description::ORIENTATION;
		}
		if ( ::at( json, "reference" ).is<limen::stl::string>() && json["reference"].as<limen::stl::string>() == "parent" ) d.transformSet |= Description::REFERENCE;
		if ( ::at( json, "offset" ).as<bool>( false ) ) d.transformSet |= Description::OFFSET;
		if ( ::at( json, "reorient" ).as<bool>( false ) ) d.transformSet |= Description::REORIENT;
		if ( ::at( json, "parent" ).is<limen::stl::string>() ) d.anchor = json["parent"].as<limen::stl::string>();
	}
	ext::json::Value writeTransform( const Description& d ) {
		ext::json::Value json = ext::json::object();
		const auto& t = d.transform;
		const auto list = []( const float* v, size_t n ) { ext::json::Value out = ext::json::array(); for ( size_t i = 0; i < n; ++i ) out.emplace_back( v[i] ); return out; };
		if ( d.transformSet & Description::POSITION ) json["position"] = list( &t.position[0], 3 );
		if ( d.transformSet & Description::ORIENTATION ) json["orientation"] = list( &t.orientation[0], 4 );
		if ( d.transformSet & Description::SCALE ) json["scale"] = list( &t.scale[0], 3 );
		if ( d.transformSet & Description::REFERENCE ) json["reference"] = "parent";
		if ( d.transformSet & Description::OFFSET ) json["offset"] = true;
		if ( d.transformSet & Description::REORIENT ) json["reorient"] = true;
		if ( !d.anchor.empty() ) json["parent"] = d.anchor;
		return json;
	}

	// an asset entry: a JSON file is a child, anything else an asset to load
	void readAsset( Description& d, const ext::json::Value& entry, const limen::stl::string& root, limen::description::Report* report ) {
		const bool object = ext::json::isObject( entry );
		const auto filename = object ? ::at( entry, "filename" ).as<limen::stl::string>( "" ) : entry.as<limen::stl::string>( "" );
		if ( filename.empty() ) return;
		const auto uri = limen::io::resolveURI( filename, root );
		const auto payload = limen::asset::resolveToPayload( uri );
		if ( payload.type == limen::asset::Type::JSON ) {
			auto& child = d.children.emplace_back();
			child.file = uri;
			child.delay = object ? ::at( entry, "delay" ).as<float>( -1.0f ) : -1.0f;
			return;
		}
		auto& asset = d.assets.emplace_back();
		asset.uri = uri;
		asset.type = (uint8_t) payload.type;
		if ( !object ) return;
		asset.bind = ::at( entry, "bind" ).as<bool>( true );
		asset.async = ::at( entry, "async" ).as<bool>( true );
		asset.component = ::at( entry, "component" ).as<bool>( false );
		asset.delay = ::at( entry, "delay" ).as<float>( 0.0f );
	}
	void readAssets( Description& d, const ext::json::Value& json, const limen::stl::string& root, limen::description::Report* report ) {
		if ( ext::json::isArray( json ) ) ext::json::forEach( json, [&]( const ext::json::Value& entry ) { ::readAsset( d, entry, root, report ); } );
		else if ( ext::json::isObject( json ) ) ext::json::forEach( json, [&]( const limen::stl::string&, const ext::json::Value& list ) { // grouped by type: { "json": [ ... ], "lua": [ ... ] }
			ext::json::forEach( list, [&]( const ext::json::Value& entry ) { ::readAsset( d, entry, root, report ); } );
		});
	}

	// a property's JSON read the way its table reads it, packed as bytes; false when the JSON is not its kind
	bool recordOf( const Path& path, const ext::json::Value& json, Scratch& scratch, Record& record ) {
		const auto& property = *path.property;
		void* object = scratch.of( *path.binding->table );
		if ( !limen::property::read( property, object, json ) ) return false;
		record.path = &path;
		record.hash = path.hash;
		record.mask = 0;
		if ( path.components && json.is_array() ) {
			uint8_t mask = 0;
			for ( size_t i = 0; i < std::min<size_t>( path.components, json.size() ); ++i ) if ( !json[i].is_null() ) mask |= 1u << i;
			if ( !mask ) return false; // no component given
			if ( mask != ( 1u << path.components ) - 1 ) record.mask = mask;
		}
		limen::stl::writer w( record.payload );
		property.codec->pack( property.in( object ), w );
		return true;
	}

	// walks a description's keys, `system` being its root's: the properties found, the graph's nodes and ID, and unclaimed keys
	struct Walk {
		const Registry& r;
		limen::stl::unordered_map<limen::stl::string, const ext::json::Value*> found; // name or former name -> value
		limen::stl::vector<limen::stl::string> unclaimed;
		const ext::json::Value* nodes = nullptr;
		const ext::json::Value* id = nullptr;
		ext::json::Value left = ext::json::object(); // unclaimed keys, as written

		void walk( const ext::json::Value& json, const limen::stl::string& prefix ) {
			ext::json::forEach( json, [&]( const limen::stl::string& key, const ext::json::Value& value ) {
				const auto path = prefix.empty() ? key : prefix + "." + key;
				// an object under a scalar property's name holds deeper properties: a scene's light.shadows.enabled, not a light's light.shadows
				if ( auto it = r.names.find( path ); it != r.names.end() ) {
					const bool under = ext::json::isObject( value ) && r.known.count( path ) && it->second.front()->property->codec->kind != limen::property::Kind::OTHER;
					if ( !under ) { found[path] = &value; return; }
				}
				if ( path == "graph.nodes" ) { nodes = &value; return; }
				if ( path == "io.id" ) { id = &value; return; }
				if ( !::nonEmpty( value ) ) return;
				if ( r.known.count( path ) && ext::json::isObject( value ) ) return walk( value, path );
				unclaimed.emplace_back( ext::json::isObject( value ) && !r.known.count( path ) ? path + ".*" : path );
				if ( !path.starts_with( "system." ) ) ::memberAt( left, path ) = value;
			});
		}
	};
}


limen::stl::string limen::description::Id::text() const {
	switch ( kind ) {
		case SOURCE: return FMT_FORMAT( "{}", value );
		case NODE: return FMT_FORMAT( "n{}", value );
		case LUMP: return FMT_FORMAT( "l{}", value );
		case STATIC: return FMT_FORMAT( "s{}", value );
		case SPAWN: return FMT_FORMAT( "r{}", value );
		default: return "";
	}
}
limen::description::Id limen::description::Id::of( const limen::stl::string& text ) {
	Id id;
	if ( text.empty() ) return id;
	size_t start = 0;
	uint8_t kind = SOURCE;
	switch ( text[0] ) {
		case 'n': kind = NODE; start = 1; break;
		case 'l': kind = LUMP; start = 1; break;
		case 's': kind = STATIC; start = 1; break;
		case 'r': kind = SPAWN; start = 1; break;
		default: break;
	}
	if ( start >= text.size() || text.size() - start > 10 ) return id;
	uint64_t value = 0;
	for ( size_t i = start; i < text.size(); ++i ) {
		if ( text[i] < '0' || text[i] > '9' ) return id;
		value = value * 10 + ( text[i] - '0' );
	}
	if ( value > 0xFFFFFFFFull ) return id;
	id.kind = kind;
	id.value = (uint32_t) value;
	return id;
}
limen::description::Id limen::description::Id::of( const ext::json::Value& json ) {
	if ( json.is_number_integer() || json.is_number_unsigned() ) {
		const int64_t v = json.get<int64_t>();
		if ( v < 0 || v > 0xFFFFFFFFll ) return {};
		return Id{ SOURCE, (uint32_t) v };
	}
	if ( json.is_number_float() ) {
		const double v = json.get<double>();
		if ( v < 0 || v > 4294967295.0 || v != (double) (uint32_t) v ) return {};
		return Id{ SOURCE, (uint32_t) v };
	}
	// (a spawn's is never a file's)
	if ( json.is_string() ) { const auto id = of( json.get<limen::stl::string>() ); return id.kind == SPAWN ? Id{} : id; }
	return {};
}

uint32_t limen::description::hashOf( const limen::stl::string& name ) { return limen::algo::fnv1a<uint32_t>( name ); }
limen::stl::vector<const limen::description::Path*> limen::description::paths( uint32_t hash ) {
	const auto& r = ::registry();
	limen::stl::vector<const Path*> out;
	auto it = std::lower_bound( r.paths.begin(), r.paths.end(), hash, []( const Path& p, uint32_t h ) { return p.hash < h; } );
	for ( ; it != r.paths.end() && it->hash == hash; ++it ) out.emplace_back( &*it );
	return out;
}
const limen::description::Path* limen::description::path( const limen::stl::string& name ) {
	const auto& r = ::registry();
	auto it = r.names.find( name );
	return it == r.names.end() || it->second.empty() ? nullptr : it->second.front();
}

limen::stl::vector<limen::description::Value> limen::description::valuesOf( const Values& values ) {
	limen::stl::vector<Value> out;
	limen::stl::reader r( values.bytes.data(), values.bytes.size() );
	while ( r.remaining() >= 8 ) {
		r.pad( 4 );
		if ( r.remaining() < 8 ) break;
		Value value;
		value.hash = r.u32();
		const uint32_t info = r.u32();
		value.size = info & 0xFFFFFF;
		value.mask = (uint8_t) ( info >> 24 );
		if ( value.size > r.remaining() ) break;
		value.data = values.bytes.data() + r.offset();
		r.skip( value.size );
		out.emplace_back( value );
	}
	return out;
}
bool limen::description::find( const Values& values, uint32_t hash, Value& out ) {
	for ( const auto& value : valuesOf( values ) ) if ( value.hash == hash ) { out = value; return true; }
	return false;
}
void limen::description::put( Values& values, const Path& path, const void* field, uint8_t mask ) {
	auto list = ::records( values );
	list.erase( std::remove_if( list.begin(), list.end(), [&]( const Record& r ) { return r.hash == path.hash; } ), list.end() );
	auto& record = list.emplace_back();
	record.path = &path;
	record.hash = path.hash;
	record.mask = mask;
	limen::stl::writer w( record.payload );
	path.property->codec->pack( field, w );
	::encode( list, values );
}
void limen::description::put( Values& values, const Value& value ) {
	auto list = ::records( values );
	list.erase( std::remove_if( list.begin(), list.end(), [&]( const Record& r ) { return r.hash == value.hash; } ), list.end() );
	auto& record = list.emplace_back();
	record.path = ::pathOf( value.hash );
	record.hash = value.hash;
	record.mask = value.mask;
	record.payload.assign( value.data, value.data + value.size );
	::encode( list, values );
}
bool limen::description::erase( Values& values, uint32_t hash ) {
	auto list = ::records( values );
	const size_t count = list.size();
	list.erase( std::remove_if( list.begin(), list.end(), [&]( const Record& r ) { return r.hash == hash; } ), list.end() );
	if ( list.size() == count ) return false;
	::encode( list, values );
	return true;
}
bool limen::description::apply( const Value& value, const Path& path, void* field ) {
	const auto& codec = *path.property->codec;
	auto reader = value.reader();
	if ( !value.mask ) return codec.unpack( field, reader );
	// only the masked components go over the field
	if ( !codec.merge ) return false;
	Scratch scratch;
	void* object = scratch.of( *path.binding->table );
	if ( !codec.unpack( path.property->in( object ), reader ) ) return false;
	codec.merge( field, path.property->in( object ), value.mask );
	return true;
}
limen::stl::string limen::description::set( limen::Entity& entity, const Value& value ) {
	const auto list = paths( value.hash );
	if ( list.empty() ) return "no such property";
	const auto& path = *list.front();
	const auto bound = limen::property::find( entity, path.property->name );
	if ( !bound.binding ) return FMT_FORMAT( "it has no {}", path.property->name );
	if ( bound.property->codec->pack != path.property->codec->pack ) return FMT_FORMAT( "its {} is another type", path.property->name );
	if ( !apply( value, path, bound.property->in( bound.object ) ) ) return FMT_FORMAT( "its {} could not be read", path.property->name );
	if ( bound.binding->changed ) bound.binding->changed( entity, *bound.property );
	return "";
}
void limen::description::filesOf( const Values& values, const limen::property::Found& found ) {
	Scratch scratch;
	for ( const auto& value : valuesOf( values ) ) {
		const auto* p = ::pathOf( value.hash );
		if ( !p || ( !p->property->findFiles && !p->property->codec->files ) ) continue; // names none
		void* field = p->property->in( scratch.of( *p->binding->table ) );
		if ( apply( value, *p, field ) ) limen::property::filesIn( *p->property, field, found );
	}
}
ext::json::Value limen::description::json( const Values& values, const limen::stl::string& name ) {
	const auto* p = path( name );
	Value value;
	if ( !p || !find( values, p->hash, value ) ) return ext::json::Value();
	Scratch scratch;
	void* object = scratch.of( *p->binding->table );
	auto reader = value.reader();
	if ( !p->property->codec->unpack( p->property->in( object ), reader ) ) return ext::json::Value();
	auto out = limen::property::write( *p->property, object );
	if ( value.mask && out.is_array() ) for ( size_t i = 0; i < out.size(); ++i ) if ( i >= 8 || !( value.mask & ( 1u << i ) ) ) out[i] = ext::json::Value();
	return out;
}

limen::stl::vector<const limen::description::Description*> limen::description::Description::chain() const {
	limen::stl::vector<const Description*> out{ this };
	for ( size_t i = 0; i < out.size(); ++i ) for ( const auto* prefab : out[i]->prefabs ) {
		if ( prefab && std::find( out.begin(), out.end(), prefab ) == out.end() ) out.emplace_back( prefab );
	}
	return out;
}
limen::stl::vector<const pod::Behavior*> limen::description::Description::bound() const {
	limen::stl::vector<const pod::Behavior*> out;
	for ( const auto* d : chain() ) for ( const auto* behavior : d->behaviors ) if ( std::find( out.begin(), out.end(), behavior ) == out.end() ) out.emplace_back( behavior );
	return out;
}
bool limen::description::Description::scripted() const {
	const auto* lua = ::behaviorOf( "LuaBehavior" );
	for ( const auto* d : chain() ) {
		for ( const auto& asset : d->assets ) if ( asset.type == limen::asset::Type::LUA ) return true;
		if ( lua && std::find( d->behaviors.begin(), d->behaviors.end(), lua ) != d->behaviors.end() ) return true;
	}
	return false;
}
bool limen::description::Description::graphed() const {
	for ( const auto* d : chain() ) for ( const auto& asset : d->assets ) if ( asset.type == limen::asset::Type::GRAPH ) return true;
	return false;
}
const limen::stl::string& limen::description::Description::named() const {
	for ( const auto* d : chain() ) if ( !d->name.empty() ) return d->name;
	return name;
}
const limen::stl::string& limen::description::Description::typed() const {
	for ( const auto* d : chain() ) if ( !d->type.empty() ) return d->type;
	return type;
}
bool limen::description::Description::ignored() const {
	for ( const auto* d : chain() ) if ( d->flags & IGNORE_SET ) return ( d->flags & IGNORE ) != 0;
	return false;
}
bool limen::description::Description::transient() const {
	for ( const auto* d : chain() ) if ( d->flags & TRANSIENT_SET ) return ( d->flags & TRANSIENT ) != 0;
	return false;
}
const limen::description::Description* limen::description::Description::delta( const Id& id ) const {
	for ( const auto& d : deltas ) if ( d.id == id ) return &d;
	return nullptr;
}

namespace {
	// what an import of a file reads: a pack's root description, else the file
	limen::stl::string importOf( const limen::stl::string& filename ) {
		if ( limen::string::lowercase( limen::io::extension( filename, -1 ) ) != "pack" ) return filename;
		const auto packed = limen::pack::rootOf( filename );
		return packed.empty() ? filename : packed;
	}
	// one file's description: its root keys, its `system` block where the root lacks them, and its entity's keys (metadata, the root as `system`)
	Description parseFile( const ext::json::Value& file, const limen::stl::string& source, const limen::stl::string& root, limen::description::Report* report, bool keep = false );
	// a file's entities, or its node deltas (`deltas`); a layer over another description, a node's delta or an entry over a prefab's entity, makes
	// no assets nor child files: listing them is refused
	void readEntities( Description& d, const ext::json::Value& json, const limen::stl::string& root, limen::description::Report* report, limen::stl::vector<Description>& into, bool deltas ) {
		const auto overAPrefabs = [&]( const Id& id ) {
			for ( const auto* prefab : d.prefabs ) for ( const auto* link : prefab->chain() ) for ( const auto& entity : link->entities ) if ( entity.id == id ) return true;
			return false;
		};
		ext::json::forEach( json, [&]( const limen::stl::string& key, const ext::json::Value& value ) {
			if ( !ext::json::isObject( value ) ) return;
			const auto id = Id::of( key ); // graph nodes are keyed by limen::graph::idOf
			if ( !id.valid() || id.kind == Id::SPAWN ) return ::note( report, FMT_FORMAT( "{}: {} is not an ID", d.source, key ) );
			auto entity = ::parseFile( value, "", root, report );
			entity.id = id;
			if ( ( !entity.assets.empty() || !entity.children.empty() ) && ( deltas || overAPrefabs( id ) ) ) {
				const auto text = FMT_FORMAT( "{}: {} {} lists assets or files, which a layer over {} cannot make: dropped", d.source.empty() ? d.name : d.source, deltas ? "node" : "entity", key, deltas ? "a node" : "its prefab's entity" );
				if ( report ) report->messages.emplace_back( text ); else LIMEN_MSG_ERROR( "{}", text );
				entity.assets.clear();
				entity.children.clear();
			}
			into.emplace_back( std::move( entity ) );
		});
		std::stable_sort( into.begin(), into.end(), []( const Description& a, const Description& b ) { return a.id < b.id; } );
	}
	Description parseFile( const ext::json::Value& file, const limen::stl::string& _source, const limen::stl::string& _root, limen::description::Report* report, bool keep ) {
		Description d;
		if ( !ext::json::isObject( file ) ) return d;
		// the `system` block fills root keys the root lacks; copied only when it does
		bool needsMerge = false;
		ext::json::forEach( ::at( file, "system" ), [&]( const limen::stl::string& key, const ext::json::Value& ) { needsMerge = needsMerge || ext::json::isNull( ::at( file, key.c_str() ) ); } );
		ext::json::Value merged;
		if ( needsMerge ) {
			merged = file;
			ext::json::forEach( ::at( file, "system" ), [&]( const limen::stl::string& key, const ext::json::Value& value ) { if ( ext::json::isNull( ::at( merged, key.c_str() ) ) ) merged[key] = value; } );
		}
		const ext::json::Value& json = needsMerge ? merged : file;

		d.source = !_source.empty() ? _source : ::at( json, "source" ).as<limen::stl::string>( "" );
		const limen::stl::string root = !_root.empty() ? _root : !d.source.empty() ? limen::io::directory( d.source ) : ::at( json, "root" ).as<limen::stl::string>( "" );

		// prefabs in chain order: import, include, then imports and includes
		limen::stl::vector<limen::stl::string> imports;
		for ( const char* key : { "import", "include" } ) if ( ::at( json, key ).is<limen::stl::string>() ) imports.emplace_back( json[key].as<limen::stl::string>() );
		for ( const char* key : { "imports", "includes" } ) ext::json::forEach( ::at( json, key ), [&]( const ext::json::Value& v ) { if ( v.is<limen::stl::string>() ) imports.emplace_back( v.as<limen::stl::string>() ); } );
		for ( const auto& name : imports ) {
			const auto filename = ::importOf( limen::io::resolveURI( name, root ) );
			const auto* prefab = limen::description::load( filename, report );
			if ( !prefab ) { ::note( report, FMT_FORMAT( "{}: its import {} is not there", d.source, filename ) ); continue; }
			d.prefabs.emplace_back( prefab );
		}

		if ( ::at( json, "name" ).is<limen::stl::string>() ) d.name = json["name"].as<limen::stl::string>();
		if ( ::at( json, "type" ).is<limen::stl::string>() ) d.type = json["type"].as<limen::stl::string>();
		d.id = Id::of( ::at( json, "id" ) );
		d.parent = Id::of( ::at( json, "parent" ) );
		if ( ::at( json, "ignore" ).is<bool>() ) d.flags |= Description::IGNORE_SET | ( json["ignore"].as<bool>() ? Description::IGNORE : 0 );
		if ( ::at( json, "static" ).is<bool>() ) d.flags |= Description::STATIC_SET | ( json["static"].as<bool>() ? Description::STATIC : 0 );
		if ( ::at( json, "transient" ).is<bool>() ) d.flags |= Description::TRANSIENT_SET | ( json["transient"].as<bool>() ? Description::TRANSIENT : 0 );
		if ( ::at( json, "next id" ).is_number() ) d.nextId = json["next id"].as<uint32_t>( 0 );
		ext::json::forEach( ::at( json, "behaviors" ), [&]( const ext::json::Value& name ) { if ( name.is<limen::stl::string>() ) ::addBehavior( d, name.as<limen::stl::string>(), report ); } );
		::readTransform( d, ::at( json, "transform" ) );
		::readAssets( d, ::at( json, "assets" ), root, report );

		// its entity's keys: metadata (or the file metadata names), plus root keys that are not the file's own as `system`
		ext::json::Value view = ext::json::object();
		const auto& metadata = ::at( json, "metadata" );
		if ( metadata.is<limen::stl::string>() ) {
			limen::Serializer metadataFile;
			if ( metadataFile.readFromFile( limen::io::resolveURI( metadata.as<limen::stl::string>(), root ) ) ) view = (const ext::json::Value&) metadataFile;
		} else if ( ext::json::isObject( metadata ) ) view = metadata;
		ext::json::Value system = ext::json::object();
		ext::json::forEach( json, [&]( const limen::stl::string& key, const ext::json::Value& value ) {
			if ( !::among( ::FIELDS, key ) ) system[key] = value;
		});
		// non-placement transform keys are system ones, e.g. system.transform.track
		ext::json::forEach( ::at( json, "transform" ), [&]( const limen::stl::string& key, const ext::json::Value& value ) { if ( !::among( ::TRANSFORM, key ) ) system["transform"][key] = value; } );
		if ( !system.empty() ) view["system"] = system;
		else if ( view.is_object() && view.contains( "system" ) ) ( (ext::json::base_value&) view ).erase( "system" );

		// tables upgrade older keys, from this file's own keys only
		for ( const auto& binding : limen::property::bindings() ) if ( binding.upgrade ) binding.upgrade( view );

		const auto& r = ::registry();
		::Walk walk{ r };
		if ( ext::json::isObject( view ) ) walk.walk( view, "" );
		Scratch scratch;
		limen::stl::vector<Record> list;
		limen::stl::unordered_set<uint32_t> done;
		for ( const auto& [ name, value ] : walk.found ) {
			const auto& candidates = r.names.at( name );
			const auto* p = candidates.front();
			if ( done.count( p->hash ) ) continue;
			// its own name over a former one, the first former one over later ones
			const ext::json::Value* chosen = nullptr;
			if ( auto it = walk.found.find( p->property->name ); it != walk.found.end() && !ext::json::isNull( *it->second ) ) chosen = it->second;
			for ( size_t i = 0; !chosen && i < p->property->formerly.size(); ++i ) if ( auto it = walk.found.find( p->property->formerly[i] ); it != walk.found.end() && !ext::json::isNull( *it->second ) ) chosen = it->second;
			done.insert( p->hash );
			if ( !chosen ) continue;
			Record record;
			if ( ::recordOf( *p, *chosen, scratch, record ) ) list.emplace_back( std::move( record ) );
			else if ( !chosen->is_array() || !p->components ) ::note( report, FMT_FORMAT( "{}: {} is not a {} ({})", d.source.empty() ? d.name : d.source, ext::json::encode( *chosen ), p->property->codec->type, p->property->name ) );
		}
		::encode( list, d.values );

		if ( walk.id && !ext::json::isNull( *walk.id ) && !d.id.valid() ) {
			d.id = Id::of( *walk.id );
			if ( !d.id.valid() ) ::note( report, FMT_FORMAT( "{}: its ID {} is not one (a number, or n, l or s and one)", d.source, ext::json::encode( *walk.id ) ) );
		}
		if ( walk.nodes ) ::readEntities( d, *walk.nodes, root, report, d.deltas, true );
		if ( ext::json::isObject( ::at( json, "entities" ) ) ) ::readEntities( d, json["entities"], root, report, d.entities, false );

		// unclaimed keys: kept for its scripts to declare if it has any, else reported (dev builds) and dropped
		if ( !walk.unclaimed.empty() ) {
			const bool forScripts = keep || d.scripted();
			if ( forScripts && !walk.left.empty() ) {
				limen::stl::writer w( d.pending );
				limen::property::bytes::put( w, walk.left );
			}
			limen::stl::vector<limen::stl::string> keys;
			for ( const auto& key : walk.unclaimed ) if ( !forScripts || key.starts_with( "system." ) ) keys.emplace_back( key );
			if ( report ) report->unclaimed.insert( report->unclaimed.end(), keys.begin(), keys.end() );
		#if LIMEN_DEV_ENV
			else if ( !keys.empty() ) {
				auto& store = ::unclaimedStore();
				std::lock_guard<std::mutex> lock( store.mutex );
				for ( const auto& key : keys ) store.keys.emplace( key, d.source.empty() ? d.name : d.source );
			}
		#endif
		}
		return d;
	}

	void writeId( limen::stl::writer& w, const Id& id ) { w.u8( id.kind ); w.varint( id.value ); }
	Id readId( limen::stl::reader& r ) { Id id; id.kind = r.u8(); id.value = (uint32_t) r.varint(); if ( id.kind > Id::STATIC ) id = {}; return id; }
	void writeFloats( limen::stl::writer& w, const float* v, size_t n ) { for ( size_t i = 0; i < n; ++i ) limen::property::bytes::put( w, v[i] ); }
	void readFloats( limen::stl::reader& r, float* v, size_t n ) { for ( size_t i = 0; i < n; ++i ) limen::property::bytes::get( r, v[i] ); }
	constexpr uint32_t MAGIC = 0x53444655; // "UFDS"
	constexpr uint16_t VERSION = 4; // 4: a child file is its file and delay; 3 packs struct values without their defaults, older ones are refused; 2 wrote paths under the file's folder as ./x

	// a path under `base` written as ./x, so the bytes read the same wherever they are, a moved pack too; and back
	limen::stl::string relativeTo( const limen::stl::string& uri, const limen::stl::string& base ) {
		if ( base.empty() || !uri.starts_with( base ) || uri.size() == base.size() ) return uri;
		return "./" + uri.substr( base.size() );
	}
	limen::stl::string resolvedFrom( const limen::stl::string& uri, const limen::stl::string& base ) {
		return uri.starts_with( "./" ) && !base.empty() ? base + uri.substr( 2 ) : uri;
	}
	limen::stl::string baseOf( const limen::stl::string& source ) {
		if ( source.empty() ) return "";
		const auto at = source.find_last_of( '/' );
		return at == limen::stl::string::npos ? limen::stl::string() : source.substr( 0, at + 1 );
	}

	void body( const Description& d, limen::stl::writer& w, const limen::stl::string& base ) {
		w.string( d.name );
		w.string( d.type );
		::writeId( w, d.id );
		::writeId( w, d.parent );
		w.varint( d.prefabs.size() );
		for ( const auto* prefab : d.prefabs ) w.string( prefab ? ::relativeTo( prefab->source, base ) : "" );
		w.varint( d.behaviors.size() );
		for ( const auto* behavior : d.behaviors ) w.string( ::nameOf( behavior ) );
		w.u8( d.transformSet );
		if ( d.transformSet & Description::POSITION ) ::writeFloats( w, &d.transform.position[0], 3 );
		if ( d.transformSet & Description::ORIENTATION ) ::writeFloats( w, &d.transform.orientation[0], 4 );
		if ( d.transformSet & Description::SCALE ) ::writeFloats( w, &d.transform.scale[0], 3 );
		w.string( d.anchor );
		w.u8( d.flags );
		w.varint( d.assets.size() );
		for ( const auto& asset : d.assets ) {
			w.string( ::relativeTo( asset.uri, base ) );
			w.u8( asset.type );
			w.u8( ( asset.bind ? 1 : 0 ) | ( asset.async ? 2 : 0 ) | ( asset.component ? 4 : 0 ) );
			limen::property::bytes::put( w, asset.delay );
		}
		w.varint( d.children.size() );
		for ( const auto& child : d.children ) {
			w.string( ::relativeTo( child.file, base ) );
			limen::property::bytes::put( w, child.delay );
		}
		w.pad( 4 );
		w.u32( (uint32_t) d.values.bytes.size() );
		w.bytes( d.values.bytes.data(), d.values.bytes.size() );
		w.varint( d.pending.size() );
		w.bytes( d.pending.data(), d.pending.size() );
		w.varint( d.nextId );
		w.varint( d.deltas.size() );
		for ( const auto& delta : d.deltas ) ::body( delta, w, base );
		w.varint( d.entities.size() );
		for ( const auto& entity : d.entities ) ::body( entity, w, base );
	}
	bool body( Description& d, limen::stl::reader& r, limen::description::Report* report, size_t depth, const limen::stl::string& base ) {
		if ( depth > 16 ) return false;
		d.name = r.string();
		d.type = r.string();
		d.id = ::readId( r );
		d.parent = ::readId( r );
		for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) {
			const auto uri = ::resolvedFrom( r.string(), base );
			const auto* prefab = uri.empty() ? nullptr : limen::description::load( uri, report );
			if ( prefab ) d.prefabs.emplace_back( prefab );
			else ::note( report, FMT_FORMAT( "its import {} is not there", uri ) );
		}
		for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) {
			const auto name = r.string();
			const auto* behavior = ::behaviorOf( name );
			if ( behavior ) d.behaviors.emplace_back( behavior );
			else ::note( report, FMT_FORMAT( "no behavior named {} (passed over)", name ) );
		}
		d.transformSet = r.u8();
		if ( d.transformSet & Description::POSITION ) ::readFloats( r, &d.transform.position[0], 3 );
		if ( d.transformSet & Description::ORIENTATION ) ::readFloats( r, &d.transform.orientation[0], 4 );
		if ( d.transformSet & Description::SCALE ) ::readFloats( r, &d.transform.scale[0], 3 );
		d.anchor = r.string();
		d.flags = r.u8();
		for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) {
			auto& asset = d.assets.emplace_back();
			asset.uri = ::resolvedFrom( r.string(), base );
			asset.type = r.u8();
			const uint8_t bits = r.u8();
			asset.bind = bits & 1; asset.async = bits & 2; asset.component = bits & 4;
			limen::property::bytes::get( r, asset.delay );
		}
		for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) {
			auto& child = d.children.emplace_back();
			child.file = ::resolvedFrom( r.string(), base );
			limen::property::bytes::get( r, child.delay );
		}
		r.pad( 4 );
		const uint32_t size = r.u32();
		if ( !r.ok() || size > r.remaining() ) return false;
		limen::description::Values stored;
		stored.bytes.resize( size );
		r.bytes( stored.bytes.data(), size );
		// properties this build lacks are skipped; the rest re-sorted into this build's order
		auto list = ::records( stored );
		const size_t count = list.size();
		list.erase( std::remove_if( list.begin(), list.end(), [&]( const Record& record ) {
			if ( record.path ) return false;
			::note( report, FMT_FORMAT( "{}: a value of a property this build does not have ({:08x}) passed over", d.name, record.hash ) );
			return true;
		}), list.end() );
		if ( list.size() != count || !std::is_sorted( list.begin(), list.end(), ::before ) ) ::encode( list, d.values );
		else d.values = std::move( stored );
		const size_t pending = (size_t) r.varint();
		if ( !r.ok() || pending > r.remaining() ) return false;
		d.pending.resize( pending );
		r.bytes( d.pending.data(), pending );
		d.nextId = (uint32_t) r.varint();
		for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) if ( !::body( d.deltas.emplace_back(), r, report, depth + 1, base ) ) return false;
		for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) if ( !::body( d.entities.emplace_back(), r, report, depth + 1, base ) ) return false;
		return r.ok();
	}

	// values as JSON into an entity's keys, `system.*` at the file's root; a vector's components not given are null
	void valuesInto( const limen::description::Values& values, ext::json::Value& metadata, ext::json::Value& root, const limen::stl::string& prefix = "" ) {
		Scratch scratch;
		for ( const auto& value : limen::description::valuesOf( values ) ) {
			const auto* p = ::pathOf( value.hash );
			if ( !p ) continue;
			const auto& name = p->property->name;
			if ( !prefix.empty() && !name.starts_with( prefix + "." ) ) continue;
			void* object = scratch.of( *p->binding->table );
			auto reader = value.reader();
			if ( !p->property->codec->unpack( p->property->in( object ), reader ) ) continue;
			auto json = limen::property::write( *p->property, object );
			if ( !prefix.empty() ) {
				auto& at = ::memberAt( metadata, name.substr( prefix.size() + 1 ) );
				if ( value.mask && json.is_array() ) {
					if ( !at.is_array() ) at = ext::json::array();
					while ( at.size() < json.size() ) at.emplace_back();
					for ( size_t i = 0; i < json.size(); ++i ) if ( i < 8 && ( value.mask & ( 1u << i ) ) ) at[i] = json[i];
				} else at = json;
				continue;
			}
			if ( value.mask && json.is_array() ) for ( size_t i = 0; i < json.size(); ++i ) if ( i >= 8 || !( value.mask & ( 1u << i ) ) ) json[i] = ext::json::Value();
			if ( name.starts_with( "system." ) ) ::memberAt( root, name.substr( 7 ) ) = json;
			else ::memberAt( metadata, name ) = json;
		}
	}
	ext::json::Value jsonOf( const Description& d, bool nested ) {
		ext::json::Value out = ext::json::object();
		if ( !d.name.empty() ) out["name"] = d.name;
		if ( !d.type.empty() ) out["type"] = d.type;
		const auto idOf = []( const Id& id ) { ext::json::Value v; if ( id.kind == Id::SOURCE ) v = id.value; else v = id.text(); return v; };
		if ( !nested && d.id.valid() ) out["id"] = idOf( d.id );
		if ( d.parent.valid() ) out["parent"] = idOf( d.parent );
		if ( !d.prefabs.empty() ) {
			auto& imports = out["imports"] = ext::json::array();
			for ( const auto* prefab : d.prefabs ) if ( prefab ) imports.emplace_back( prefab->source );
		}
		if ( !d.behaviors.empty() ) {
			auto& behaviors = out["behaviors"] = ext::json::array();
			for ( const auto* behavior : d.behaviors ) behaviors.emplace_back( ::nameOf( behavior ) );
		}
		if ( d.transformSet || !d.anchor.empty() ) out["transform"] = ::writeTransform( d );
		if ( d.flags & Description::IGNORE_SET ) out["ignore"] = ( d.flags & Description::IGNORE ) != 0;
		if ( d.flags & Description::STATIC_SET ) out["static"] = ( d.flags & Description::STATIC ) != 0;
		if ( d.flags & Description::TRANSIENT_SET ) out["transient"] = ( d.flags & Description::TRANSIENT ) != 0;
		if ( !d.assets.empty() || !d.children.empty() ) {
			auto& assets = out["assets"] = ext::json::array();
			for ( const auto& asset : d.assets ) {
				ext::json::Value entry;
				entry["filename"] = asset.uri;
				if ( !asset.bind ) entry["bind"] = false;
				if ( !asset.async ) entry["async"] = false;
				if ( asset.component ) entry["component"] = true;
				if ( asset.delay != 0.0f ) entry["delay"] = asset.delay;
				assets.emplace_back( entry );
			}
			for ( const auto& child : d.children ) {
				ext::json::Value entry;
				entry["filename"] = child.file;
				if ( child.delay >= 0.0f ) entry["delay"] = child.delay;
				assets.emplace_back( entry );
			}
		}
		ext::json::Value metadata = ext::json::object();
		if ( !d.pending.empty() ) {
			limen::stl::reader r( d.pending.data(), d.pending.size() );
			limen::property::bytes::get( r, metadata );
			if ( !ext::json::isObject( metadata ) ) metadata = ext::json::object();
		}
		::valuesInto( d.values, metadata, out );
		for ( const auto& delta : d.deltas ) ::memberAt( metadata, "graph.nodes" )[delta.id.text()] = ::jsonOf( delta, true );
		if ( !metadata.empty() ) out["metadata"] = metadata;
		if ( !d.entities.empty() ) {
			auto& entities = out["entities"] = ext::json::object();
			for ( const auto& entity : d.entities ) entities[entity.id.text()] = ::jsonOf( entity, true );
		}
		if ( d.nextId ) out["next id"] = d.nextId;
		return out;
	}

	// descriptions by filename, re-read when the file changes; old ones are retired, not freed: other prefabs point at them
	struct Cache {
		std::recursive_mutex mutex;
		struct Entry { size_t mtime = 0; std::unique_ptr<Description> description; };
		limen::stl::unordered_map<limen::stl::string, Entry> entries;
		limen::stl::vector<std::unique_ptr<Description>> retired;
		limen::stl::unordered_set<limen::stl::string> building;
	};
	Cache& cache() { static auto* instance = new Cache; return *instance; } // never freed: entities' descriptions point into it
}

limen::description::Description limen::description::fromJson( const ext::json::Value& json, const limen::stl::string& source, const limen::stl::string& root, Report* report, bool pending ) {
	return ::parseFile( json, source, root, report, pending );
}
void limen::description::toStream( const Description& d, limen::stl::writer& w ) {
	w.u32( ::MAGIC );
	w.u16( ::VERSION );
	w.u16( 0 );
	::body( d, w, ::baseOf( d.source ) );
}
limen::stl::vector<uint8_t> limen::description::toStream( const Description& d ) {
	limen::stl::writer w;
	toStream( d, w );
	return w.data();
}
bool limen::description::fromStream( Description& d, limen::stl::reader& r, Report* report ) {
	if ( r.u32() != ::MAGIC ) return false;
	const uint16_t version = r.u16();
	if ( version != ::VERSION ) { ::note( report, version > ::VERSION ? "a description from a newer build" : "a description from an older build (a struct's values were packed otherwise)" ); return false; }
	r.u16();
	const auto source = d.source; // the base ./x paths resolve against
	if ( !::body( d, r, report, 0, ::baseOf( source ) ) ) return false;
	if ( !source.empty() ) d.source = source;
	return true;
}
limen::stl::vector<uint8_t> limen::description::streamOf( const ext::json::Value& json, const limen::stl::string& source, Report* report ) {
	return toStream( fromJson( json, source, "", report ) );
}
limen::description::Description limen::description::fromStream( const limen::stl::vector<uint8_t>& bytes, Report* report, const limen::stl::string& source ) {
	Description d;
	d.source = source;
	limen::stl::reader r( bytes.data(), bytes.size() );
	if ( !fromStream( d, r, report ) ) ::note( report, "not a description's bytes" );
	return d;
}
ext::json::Value limen::description::toJson( const Description& d ) { return ::jsonOf( d, false ); }
bool limen::description::isField( const limen::stl::string& key ) { return ::among( ::FIELDS, key ); }

namespace {
	// a value over the one under it: whole, or only its given components
	void valueOver( limen::stl::vector<Record>& list, const Record& record ) {
		auto under = std::find_if( list.begin(), list.end(), [&]( const Record& r ) { return r.hash == record.hash; } );
		if ( under == list.end() ) { list.emplace_back( record ); return; }
		const auto* path = record.path;
		if ( record.mask && path && path->property->codec->merge ) {
			Scratch scratch;
			void* field = path->property->in( scratch.of( *path->binding->table ) );
			const limen::description::Value below{ under->hash, under->mask, under->payload.data(), (uint32_t) under->payload.size() };
			const limen::description::Value above{ record.hash, record.mask, record.payload.data(), (uint32_t) record.payload.size() };
			if ( limen::description::apply( below, *path, field ) && limen::description::apply( above, *path, field ) ) {
				uint8_t mask = under->mask ? (uint8_t) ( under->mask | record.mask ) : 0;
				if ( mask == ( 1u << path->components ) - 1 ) mask = 0;
				under->mask = mask;
				under->payload.clear();
				limen::stl::writer w( under->payload );
				path->property->codec->pack( field, w );
				return;
			}
		}
		*under = record;
	}
	// two transforms composed as an entity's load does: a given part replaces, an offset adds and stays an offset over nothing;
	// an offset part over a placed transform lacking that part is taken as placed
	void transformOver( Description& into, const Description& over ) {
		constexpr uint8_t PARTS = Description::POSITION | Description::ORIENTATION | Description::SCALE;
		into.transformSet |= over.transformSet & ( Description::REFERENCE | Description::REORIENT );
		if ( !over.anchor.empty() ) into.anchor = over.anchor;
		const uint8_t parts = over.transformSet & PARTS;
		if ( !parts ) return;
		auto& t = into.transform;
		const auto& o = over.transform;
		if ( ( over.transformSet & Description::OFFSET ) && ( into.transformSet & PARTS ) ) {
			if ( parts & Description::POSITION ) t.position = ( into.transformSet & Description::POSITION ) ? t.position + o.position : o.position;
			if ( parts & Description::ORIENTATION ) t.orientation = ( into.transformSet & Description::ORIENTATION ) ? limen::quaternion::multiply( o.orientation, t.orientation ) : o.orientation;
			into.transformSet |= parts & ( Description::POSITION | Description::ORIENTATION ); // an offset moves and turns, never scales
			return;
		}
		if ( parts & Description::POSITION ) t.position = o.position;
		if ( parts & Description::ORIENTATION ) t.orientation = o.orientation;
		if ( parts & Description::SCALE ) t.scale = o.scale;
		into.transformSet = (uint8_t) ( ( into.transformSet & ~Description::OFFSET ) | parts | ( over.transformSet & Description::OFFSET ) );
	}
	// each over the one of its ID, or added; sorted by ID
	void byIdOver( limen::stl::vector<Description>& into, const limen::stl::vector<Description>& over ) {
		for ( const auto& d : over ) {
			auto it = std::find_if( into.begin(), into.end(), [&]( const Description& e ) { return e.id == d.id; } );
			if ( it != into.end() ) limen::description::overlay( *it, d );
			else into.emplace_back( d );
		}
		std::stable_sort( into.begin(), into.end(), []( const Description& a, const Description& b ) { return a.id < b.id; } );
	}
}
void limen::description::overlay( Description& into, const Description& over ) {
	if ( !over.name.empty() ) into.name = over.name;
	if ( !over.type.empty() ) into.type = over.type;
	if ( over.parent.valid() ) into.parent = over.parent;
	for ( const auto* prefab : over.prefabs ) if ( prefab && std::find( into.prefabs.begin(), into.prefabs.end(), prefab ) == into.prefabs.end() ) into.prefabs.emplace_back( prefab );
	for ( const auto* behavior : over.behaviors ) if ( std::find( into.behaviors.begin(), into.behaviors.end(), behavior ) == into.behaviors.end() ) into.behaviors.emplace_back( behavior );
	if ( !over.values.empty() ) {
		auto list = ::records( into.values );
		for ( const auto& record : ::records( over.values ) ) ::valueOver( list, record );
		::encode( list, into.values );
	}
	::transformOver( into, over );
	if ( over.flags & Description::IGNORE_SET ) into.flags = (uint8_t) ( ( into.flags & ~Description::IGNORE ) | ( over.flags & ( Description::IGNORE_SET | Description::IGNORE ) ) );
	if ( over.flags & Description::STATIC_SET ) into.flags = (uint8_t) ( ( into.flags & ~Description::STATIC ) | ( over.flags & ( Description::STATIC_SET | Description::STATIC ) ) );
	if ( over.flags & Description::TRANSIENT_SET ) into.flags = (uint8_t) ( ( into.flags & ~Description::TRANSIENT ) | ( over.flags & ( Description::TRANSIENT_SET | Description::TRANSIENT ) ) );
	// assets by URI, children by file and ID: the upper entry replaces
	for ( const auto& asset : over.assets ) {
		auto it = std::find_if( into.assets.begin(), into.assets.end(), [&]( const limen::description::Asset& a ) { return a.uri == asset.uri; } );
		if ( it != into.assets.end() ) *it = asset; else into.assets.emplace_back( asset );
	}
	for ( const auto& child : over.children ) {
		auto it = std::find_if( into.children.begin(), into.children.end(), [&]( const limen::description::Child& c ) { return c.file == child.file; } );
		if ( it != into.children.end() ) *it = child; else into.children.emplace_back( child );
	}
	// unclaimed keys: nearest over farthest, as pendingOf reads them
	if ( into.pending.empty() ) into.pending = over.pending;
	else if ( !over.pending.empty() ) {
		ext::json::Value under, upper;
		limen::stl::reader a( into.pending.data(), into.pending.size() ), b( over.pending.data(), over.pending.size() );
		limen::property::bytes::get( a, under );
		limen::property::bytes::get( b, upper );
		ext::json::overlay( under, upper );
		into.pending.clear();
		limen::stl::writer w( into.pending );
		limen::property::bytes::put( w, under );
	}
	into.nextId = std::max( into.nextId, over.nextId );
	::byIdOver( into.entities, over.entities );
	::byIdOver( into.deltas, over.deltas );
}

limen::description::Builder& limen::description::Builder::name( const limen::stl::string& v ) { m_draft.name = v; return *this; }
limen::description::Builder& limen::description::Builder::type( const limen::stl::string& v ) { m_draft.type = v; return *this; }
limen::description::Builder& limen::description::Builder::id( const Id& v ) { m_draft.id = v; return *this; }
limen::description::Builder& limen::description::Builder::parent( const Id& v ) { m_draft.parent = v; return *this; }
limen::description::Builder& limen::description::Builder::prefab( const limen::stl::string& uri ) {
	const auto* prefab = limen::description::load( ::importOf( limen::io::resolveURI( uri ) ), &notes ); // resolved as a file's import is: one description of the file, by one name
	if ( prefab ) m_draft.prefabs.emplace_back( prefab );
	else notes.messages.emplace_back( FMT_FORMAT( "its import {} is not there", uri ) );
	return *this;
}
limen::description::Builder& limen::description::Builder::prefab( const Description* prefab ) { if ( prefab ) m_draft.prefabs.emplace_back( prefab ); return *this; }
limen::description::Builder& limen::description::Builder::behavior( const limen::stl::string& v ) { ::addBehavior( m_draft, v, &notes ); return *this; }
limen::description::Builder& limen::description::Builder::set( const limen::stl::string& name, const limen::property::Codec& codec, const void* value ) {
	const auto* p = limen::description::path( name );
	if ( !p ) { notes.messages.emplace_back( FMT_FORMAT( "nothing has a {}", name ) ); return *this; }
	const auto& property = *p->property;
	// a named number given by its name
	if ( !property.names.empty() && codec.kind == limen::property::Kind::STRING && ( property.codec->kind == limen::property::Kind::INT || property.codec->kind == limen::property::Kind::UINT ) ) {
		const auto& text = *(const limen::stl::string*) value;
		const auto match = std::find_if( property.names.begin(), property.names.end(), [&]( const limen::property::Name& n ) { return text == n.name; } );
		if ( match == property.names.end() ) { notes.messages.emplace_back( FMT_FORMAT( "{} is not a name of {}", text, name ) ); return *this; }
		limen::stl::writer w;
		if ( property.codec->kind == limen::property::Kind::INT ) w.zigzag( match->value ); else w.varint( (uint64_t) match->value );
		Scratch scratch;
		void* field = property.in( scratch.of( *p->binding->table ) );
		limen::stl::reader r( w.data().data(), w.data().size() );
		if ( !property.codec->unpack( field, r ) ) return *this;
		limen::description::put( m_draft.values, *p, field );
		return *this;
	}
	if ( property.codec->pack != codec.pack ) { notes.messages.emplace_back( FMT_FORMAT( "{} is a {}, not a {}", name, property.codec->type, codec.type ) ); return *this; }
	limen::description::put( m_draft.values, *p, value );
	return *this;
}
limen::description::Builder& limen::description::Builder::keys( const ext::json::Value& metadata, const limen::stl::string& source, const limen::stl::string& root ) {
	if ( !ext::json::isObject( metadata ) || metadata.empty() ) return *this;
	ext::json::Value file;
	file["metadata"] = metadata;
	auto parsed = limen::description::fromJson( file, source, root, &notes, m_draft.scripted() ); // unclaimed keys kept for its scripts
	if ( m_draft.pending.empty() ) m_draft.pending = std::move( parsed.pending );
	// its values over those already set
	auto list = ::records( m_draft.values );
	for ( auto& record : ::records( parsed.values ) ) {
		list.erase( std::remove_if( list.begin(), list.end(), [&]( const Record& r ) { return r.hash == record.hash; } ), list.end() );
		list.emplace_back( std::move( record ) );
	}
	::encode( list, m_draft.values );
	if ( parsed.id.valid() && !m_draft.id.valid() ) m_draft.id = parsed.id;
	return *this;
}
limen::description::Builder& limen::description::Builder::position( const pod::Vector3f& v ) { m_draft.transform.position = v; m_draft.transformSet |= Description::POSITION; return *this; }
limen::description::Builder& limen::description::Builder::orientation( const pod::Quaternion<>& v ) { m_draft.transform.orientation = v; m_draft.transformSet |= Description::ORIENTATION; return *this; }
limen::description::Builder& limen::description::Builder::scale( const pod::Vector3f& v ) { m_draft.transform.scale = v; m_draft.transformSet |= Description::SCALE; return *this; }
limen::description::Builder& limen::description::Builder::referenced() { m_draft.transformSet |= Description::REFERENCE; return *this; }
limen::description::Builder& limen::description::Builder::asset( const limen::stl::string& uri, bool bind, float delay ) {
	const auto payload = limen::asset::resolveToPayload( uri );
	if ( payload.type == limen::asset::Type::JSON ) return child( uri, delay > 0.0f ? delay : -1.0f );
	auto& asset = m_draft.assets.emplace_back();
	asset.uri = uri;
	asset.type = (uint8_t) payload.type;
	asset.bind = bind;
	asset.delay = delay;
	return *this;
}
limen::description::Builder& limen::description::Builder::child( const limen::stl::string& file, float delay ) { m_draft.children.push_back( { file, delay } ); return *this; }
limen::description::Builder& limen::description::Builder::entity( Description&& d ) {
	m_draft.entities.emplace_back( std::move( d ) );
	std::stable_sort( m_draft.entities.begin(), m_draft.entities.end(), []( const Description& a, const Description& b ) { return a.id < b.id; } );
	return *this;
}
limen::description::Builder& limen::description::Builder::delta( Description&& d ) {
	m_draft.deltas.emplace_back( std::move( d ) );
	std::stable_sort( m_draft.deltas.begin(), m_draft.deltas.end(), []( const Description& a, const Description& b ) { return a.id < b.id; } );
	return *this;
}

namespace {
	constexpr uint32_t NATIVE = 0x4E444655; // "UFDN": a description's bytes, after its JSON's hash
}
limen::stl::string limen::description::nativeOf( const limen::stl::string& filename ) {
	auto layout = limen::vfs::layoutOf( filename );
	// outside data/: by scheme and path, user/tmp/...
	if ( layout.empty() ) {
		limen::stl::string prefix, relative;
		limen::io::splitUri( filename, prefix, relative );
		if ( prefix.size() <= 3 || !prefix.ends_with( "://" ) ) return "";
		while ( !relative.empty() && relative.front() == '/' ) relative.erase( 0, 1 );
		layout = prefix.substr( 0, prefix.size() - 3 ) + "/" + relative;
	}
	return "cache://" + limen::io::replace_extension( layout, "desc" );
}
bool limen::description::convert( const limen::stl::string& filename ) {
	const auto native = nativeOf( filename );
	if ( native.empty() ) return false;
	limen::stl::vector<uint8_t> json;
	if ( !limen::vfs::read( filename, json ) || json.empty() ) return false;
	Report report;
	const auto* d = load( filename, &report );
	if ( !d ) return false;
	limen::stl::writer w;
	w.write<uint32_t>( ::NATIVE );
	w.write<uint32_t>( limen::algo::fnv1a_bytes<uint32_t>( json.data(), json.size() ) );
	const auto bytes = toStream( *d );
	w.write( bytes.data(), bytes.size() );
	return limen::io::write( native, w.data().data(), w.data().size() ) == w.data().size();
}
size_t limen::description::convertAll( const limen::stl::string& folder ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri( folder, prefix, relative );
	size_t converted = 0;
	for ( const auto& file : limen::vfs::list( folder, ".json", true ) ) {
		const auto path = prefix + file;
		if ( path.find( "/zz_" ) != limen::stl::string::npos || limen::io::filename( path ) == "graph.json" || limen::io::filename( path ) == "pack.json" ) continue;
		converted += convert( path );
	}
	return converted;
}
bool limen::description::readNative( const limen::stl::string& filename, Description& d, Report* report ) {
	const auto native = nativeOf( filename );
	if ( native.empty() || !limen::io::exists( native ) ) return false;
	limen::stl::vector<uint8_t> json, bytes;
	if ( !limen::vfs::read( filename, json ) || !limen::vfs::read( native, bytes ) || bytes.size() < 8 ) return false;
	limen::stl::reader r( bytes.data(), bytes.size() );
	if ( r.u32() != ::NATIVE || r.u32() != limen::algo::fnv1a_bytes<uint32_t>( json.data(), json.size() ) ) return false; // stale once its JSON changes
	d.source = filename;
	return fromStream( d, r, report );
}

const limen::description::Description* limen::description::load( const limen::stl::string& filename, Report* report ) {
	auto& store = ::cache();
	std::lock_guard<std::recursive_mutex> lock( store.mutex );
	const size_t mtime = limen::io::mtime( filename );
	auto it = store.entries.find( filename );
	// cached while neither it nor its imports changed, so a template's change reaches what imports it
	std::function<bool( const Description& )> fresh = [&]( const Description& d ) {
		for ( const auto* prefab : d.prefabs ) {
			if ( !prefab || prefab->source.empty() ) continue;
			auto at = store.entries.find( prefab->source );
			if ( at == store.entries.end() || at->second.description.get() != prefab || at->second.mtime != limen::io::mtime( prefab->source ) || !fresh( *prefab ) ) return false;
		}
		return true;
	};
	if ( it != store.entries.end() && it->second.mtime == mtime && it->second.description && fresh( *it->second.description ) ) return it->second.description.get();
	if ( store.building.count( filename ) ) { ::note( report, FMT_FORMAT( "{} imports itself", filename ) ); return nullptr; }
	store.building.insert( filename );
	std::unique_ptr<Description> result;
	// a pack entry stored as bytes
	if ( limen::vfs::format( filename ) == "native" ) {
		limen::stl::vector<uint8_t> bytes;
		auto native = std::make_unique<Description>();
		native->source = filename;
		const bool haveBytes = limen::vfs::read( filename, bytes ) && !bytes.empty();
		limen::stl::reader r( bytes.data(), bytes.size() );
		if ( !haveBytes || !fromStream( *native, r, report ) ) { ::note( report, FMT_FORMAT( "{}: not a description's bytes", filename ) ); store.building.erase( filename ); return nullptr; }
		result = std::move( native );
	}
#if LIMEN_ENV_DREAMCAST
	// its converted bytes while they match its JSON; values this build lacks are a PC build's, skipped quietly
	{
		auto native = std::make_unique<Description>();
		Report quiet;
		if ( !result && readNative( filename, *native, &quiet ) ) { result = std::move( native ); LIMEN_MSG_DEBUG( "Description: {} read from its bytes ({} values this build passed over)", filename, quiet.messages.size() ); }
	}
#endif
	if ( !result ) {
		limen::Serializer json;
		if ( !json.readFromFile( filename ) || !ext::json::isObject( json ) ) { store.building.erase( filename ); return nullptr; }
		result = std::make_unique<Description>( ::parseFile( json, filename, "", report ) );
	}
	store.building.erase( filename );
	auto& entry = store.entries[filename];
	if ( entry.description ) store.retired.emplace_back( std::move( entry.description ) );
	entry.mtime = mtime;
	entry.description = std::move( result );
	return entry.description.get();
}
void limen::description::clear() {
	auto& store = ::cache();
	std::lock_guard<std::recursive_mutex> lock( store.mutex );
	for ( auto& [ name, entry ] : store.entries ) if ( entry.description ) store.retired.emplace_back( std::move( entry.description ) );
	store.entries.clear();
}
void limen::description::forget( const limen::stl::string& filename ) {
	auto& store = ::cache();
	std::lock_guard<std::recursive_mutex> lock( store.mutex );
	auto it = store.entries.find( filename );
	if ( it == store.entries.end() ) return;
	if ( it->second.description ) store.retired.emplace_back( std::move( it->second.description ) );
	store.entries.erase( it );
}
limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>> limen::description::unclaimed() {
	auto& store = ::unclaimedStore();
	std::lock_guard<std::mutex> lock( store.mutex );
	limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>> out( store.keys.begin(), store.keys.end() );
	store.keys.clear();
	return out;
}
void limen::description::noteUnclaimed( const limen::stl::vector<limen::stl::string>& keys, const limen::stl::string& source ) {
#if LIMEN_DEV_ENV
	if ( keys.empty() ) return;
	auto& store = ::unclaimedStore();
	std::lock_guard<std::mutex> lock( store.mutex );
	for ( const auto& key : keys ) store.keys.emplace( key, source );
#endif
}

// pack converter: a description's JSON packed as bytes when it reads fully as one; unpacked to JSON with paths beside it written as ./x
namespace {
	void relative( ext::json::Value& json, const limen::stl::string& base ) {
		if ( json.is_string() ) { const auto text = json.as<limen::stl::string>(); if ( !base.empty() && text.starts_with( base ) && text.size() > base.size() ) json = "./" + text.substr( base.size() ); }
		else if ( json.is_array() || json.is_object() ) ext::json::forEach( json, [&]( ext::json::Value& item ) { relative( item, base ); } );
	}
	static limen::StaticInitialization DescriptionConverter( []{
		limen::pack::Converter converter;
		converter.pack = []( const limen::stl::string& path, const ext::json::Value& json, const limen::stl::string& at, limen::stl::vector<uint8_t>& bytes ) {
			if ( !path.ends_with( ".json" ) || limen::io::filename( path ) == "graph.json" || limen::io::filename( path ) == "pack.json" ) return false;
			limen::description::Report report;
			const auto d = limen::description::fromJson( json, at, "", &report );
			if ( !report.unclaimed.empty() || !report.messages.empty() ) return false;
			bytes = limen::description::toStream( d );
			return true;
		};
		converter.unpack = []( const limen::stl::string& path, const limen::stl::vector<uint8_t>& bytes, const limen::stl::string& at, ext::json::Value& json ) {
			if ( bytes.size() < 4 ) return false;
			limen::stl::reader r( bytes.data(), bytes.size() );
			limen::description::Description d;
			d.source = at;
			if ( !limen::description::fromStream( d, r ) ) return false;
			json = limen::description::toJson( d );
			::relative( json, ::baseOf( at ) );
			return true;
		};
		limen::pack::registerConverter( converter );
	} );
}
