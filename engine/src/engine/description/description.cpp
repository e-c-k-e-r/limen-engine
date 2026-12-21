// an entity's description: built from JSON, from its bytes or in code, the same bytes either way (see description.h)
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/description/description.h>
#include <uf/engine/instantiator/instantiator.h>
#include <uf/engine/asset/asset.h>
#include <uf/engine/asset/pack.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/math/hash.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/io/file.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/memory/reader.h>
#include <uf/utils/memory/writer.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/memory/unordered_set.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <mutex>
#include <new>

namespace {
	using uf::description::Description;
	using uf::description::Id;
	using uf::description::Path;

	// every bound table's paths: by hash, by name (and each a property was), and each path a name is under
	struct Registry {
		uf::stl::vector<Path> paths; // (by hash)
		uf::stl::unordered_map<uf::stl::string, uf::stl::vector<const Path*>> names;
		uf::stl::unordered_set<uf::stl::string> known;
		size_t bound = 0;
	};
	std::mutex registryMutex;
	const Registry& registry() {
		static Registry made;
		std::lock_guard<std::mutex> lock( registryMutex );
		const auto& bindings = uf::property::bindings();
		if ( made.bound == bindings.size() && !made.paths.empty() ) return made;
		Registry r;
		r.bound = bindings.size();
		// (tables sorted by name, then their first property's: the same order on every build that has them)
		uf::stl::vector<const uf::property::Binding*> sorted;
		for ( const auto& binding : bindings ) {
			if ( !binding.table || binding.table->properties.empty() ) continue;
			if ( !binding.table->construct ) { UF_MSG_WARNING( "the table {} is made of no struct: no description says it", binding.table->name ); continue; }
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
				path.hash = uf::description::hashOf( property.name );
				path.binding = sorted[rank];
				path.property = &property;
				path.rank = (uint16_t) rank;
				path.index = (uint16_t) index;
				path.components = property.codec->components;
				if ( property.codec->pack && property.codec->unpack ) r.paths.emplace_back( path );
				else { UF_MSG_ERROR( "{} ({}): its codec has no bytes, no description says it", property.name, table.name ); }
			}
		}
		std::stable_sort( r.paths.begin(), r.paths.end(), []( const Path& a, const Path& b ) { return a.hash < b.hash; } );
		for ( size_t i = 1; i < r.paths.size(); ++i ) {
			const auto& a = r.paths[i - 1], & b = r.paths[i];
			if ( a.hash != b.hash ) continue;
			if ( a.property->name != b.property->name ) {
			#if UF_DEV_ENV
				UF_ASSERT_MSG( false, "{} and {} have one hash", a.property->name, b.property->name );
			#endif
				UF_MSG_ERROR( "{} and {} have one hash: rename one", a.property->name, b.property->name );
			}
			// one name, one type: values are packed as the first table's
			else if ( a.property->codec->pack != b.property->codec->pack ) {
			#if UF_DEV_ENV
				UF_ASSERT_MSG( false, "{} is a {} in {} and a {} in {}", a.property->name, a.property->codec->type, a.binding->table->name, b.property->codec->type, b.binding->table->name );
			#endif
				UF_MSG_ERROR( "{} is a {} in {} and a {} in {}: make them one type", a.property->name, a.property->codec->type, a.binding->table->name, b.property->codec->type, b.binding->table->name );
			}
		}
		for ( const auto& path : r.paths ) {
			r.names[path.property->name].emplace_back( &path );
			for ( const auto& older : path.property->formerly ) r.names[older].emplace_back( &path );
		}
		for ( const auto& [ name, _ ] : r.names ) for ( size_t at = name.find( '.' ); at != uf::stl::string::npos; at = name.find( '.', at + 1 ) ) r.known.insert( name.substr( 0, at ) );
		made = std::move( r );
		return made;
	}

	// a struct of a table's, made where it can be read into (its defaults)
	struct Scratch {
		uf::stl::unordered_map<const uf::property::Table*, void*> made;
		void* of( const uf::property::Table& table ) {
			auto& at = made[&table];
			if ( !at ) {
				at = ::operator new( table.size, std::align_val_t( std::max<size_t>( table.align, alignof( std::max_align_t ) ) ) );
				table.construct( at );
			}
			return at;
		}
		~Scratch() {
			for ( auto& [ table, at ] : made ) {
				table->destroy( at );
				::operator delete( at, std::align_val_t( std::max<size_t>( table->align, alignof( std::max_align_t ) ) ) );
			}
		}
	};

	// a value as it is built: its path, its bytes, its components said
	struct Record {
		const Path* path = nullptr;
		uint32_t hash = 0;
		uint8_t mask = 0;
		uf::stl::vector<uint8_t> payload;
	};
	bool before( const Record& a, const Record& b ) {
		if ( a.path && b.path ) return a.path->rank != b.path->rank ? a.path->rank < b.path->rank : a.path->index < b.path->index;
		if ( a.path != b.path ) return a.path != nullptr; // (what is not known last)
		return a.hash < b.hash;
	}
	void encode( uf::stl::vector<Record>& records, uf::description::Values& values ) {
		std::stable_sort( records.begin(), records.end(), ::before );
		uf::stl::vector<uint8_t> bytes;
		uf::stl::writer w( bytes );
		for ( const auto& record : records ) {
			w.pad( 4 );
			w.u32( record.hash );
			w.u32( (uint32_t) record.payload.size() | ( (uint32_t) record.mask << 24 ) );
			w.bytes( record.payload.data(), record.payload.size() );
		}
		w.pad( 4 );
		values.bytes = std::move( bytes );
	}
	uf::stl::vector<Record> records( const uf::description::Values& values ) {
		uf::stl::vector<Record> out;
		for ( const auto& value : uf::description::valuesOf( values ) ) {
			auto& record = out.emplace_back();
			record.hash = value.hash;
			record.mask = value.mask;
			record.payload.assign( value.data, value.data + value.size );
			const auto found = uf::description::paths( value.hash );
			record.path = found.empty() ? nullptr : found.front();
		}
		return out;
	}
	const Path* pathOf( uint32_t hash ) {
		const auto found = uf::description::paths( hash );
		return found.empty() ? nullptr : found.front();
	}

	const ext::json::Value& none() { static const ext::json::Value value; return value; }
	// a dotted path made in JSON
	ext::json::Value& made( ext::json::Value& json, const uf::stl::string& path ) {
		ext::json::Value* v = &json;
		for ( const auto& key : uf::string::split( path, "." ) ) {
			if ( !ext::json::isObject( *v ) ) *v = ext::json::object();
			v = &(*v)[key];
		}
		return *v;
	}
	const ext::json::Value& at( const ext::json::Value& json, const char* key ) { return ext::json::isObject( json ) && json.contains( key ) ? json[key] : ::none(); }
	// whether it says anything (an object of nothing but nothings does not)
	bool says( const ext::json::Value& value ) {
		if ( ext::json::isNull( value ) ) return false;
		if ( !ext::json::isObject( value ) ) return true;
		bool any = false;
		ext::json::forEach( value, [&]( const uf::stl::string&, const ext::json::Value& member ) { any = any || ::says( member ); } );
		return any;
	}
	// what a file says of itself, not of its entity's properties (what is left at its root is its system's)
	const char* const FIELDS[] = { "name", "type", "behaviors", "assets", "import", "imports", "include", "includes", "metadata", "system", "source", "root", "ignore", "static", "id", "parent", "entities", "next id", "transform" };
	const char* const TRANSFORM[] = { "position", "orientation", "scale", "rotation", "reference", "offset", "parent", "reorient" };
	template<size_t N> bool among( const char* const (&list)[N], const uf::stl::string& key ) { for ( const char* k : list ) if ( key == k ) return true; return false; }

	void note( uf::description::Report* report, const uf::stl::string& text ) {
		if ( report ) report->messages.emplace_back( text );
		else UF_MSG_WARNING( "{}", text );
	}

	// what the cache read that nothing claims (dev builds)
	struct Unclaimed {
		std::mutex mutex;
		uf::stl::map<uf::stl::string, uf::stl::string> keys; // key -> one that says it
	};
	Unclaimed& unclaimedKept() { static Unclaimed kept; return kept; }

	uf::stl::vector<uf::stl::string> namesOf( const uf::stl::string& name ) {
		uf::stl::vector<uf::stl::string> out;
		auto& objects = *uf::instantiator::objects;
		if ( objects.has( name, false ) ) out = objects.get( name ).behaviors;
		else out.emplace_back( name );
		return out;
	}
	const pod::Behavior* behaviorOf( const uf::stl::string& name ) {
		if ( !uf::instantiator::behaviors ) return nullptr;
		auto it = uf::instantiator::behaviors->find( name );
		return it == uf::instantiator::behaviors->end() ? nullptr : &it->second;
	}
	uf::stl::string nameOf( const pod::Behavior* behavior ) {
		if ( uf::instantiator::behaviors ) for ( const auto& [ name, b ] : *uf::instantiator::behaviors ) if ( &b == behavior ) return name;
		return "";
	}
	void addBehavior( Description& d, const uf::stl::string& said, uf::description::Report* report ) {
		for ( const auto& name : ::namesOf( said ) ) {
			const auto* behavior = ::behaviorOf( name );
			if ( !behavior ) { ::note( report, FMT_FORMAT( "no behavior named {}{}", name, d.source.empty() ? "" : FMT_FORMAT( " (in {})", d.source ) ) ); continue; }
			if ( std::find( d.behaviors.begin(), d.behaviors.end(), behavior ) == d.behaviors.end() ) d.behaviors.emplace_back( behavior );
		}
	}

	pod::Vector3f vec3( const ext::json::Value& json, const pod::Vector3f& fallback ) { return uf::vector::decode<float, 3>( json, fallback ); }

	void readTransform( Description& d, const ext::json::Value& json ) {
		if ( !ext::json::isObject( json ) ) return;
		auto& t = d.transform;
		if ( ::says( ::at( json, "position" ) ) ) { t.position = ::vec3( json["position"], t.position ); d.transformSet |= Description::POSITION; }
		if ( ::says( ::at( json, "scale" ) ) ) { t.scale = ::vec3( json["scale"], t.scale ); d.transformSet |= Description::SCALE; }
		if ( ::says( ::at( json, "orientation" ) ) ) { t.orientation = uf::vector::decode<float, 4>( json["orientation"], t.orientation ); d.transformSet |= Description::ORIENTATION; }
		const auto& rotation = ::at( json, "rotation" );
		if ( ext::json::isObject( rotation ) && !ext::json::isNull( ::at( rotation, "axis" ) ) && !ext::json::isNull( ::at( rotation, "angle" ) ) ) {
			t.orientation = uf::quaternion::axisAngle( ::vec3( rotation["axis"], {} ), rotation["angle"].as<float>( 0.0f ) );
			d.transformSet |= Description::ORIENTATION;
		}
		if ( ::at( json, "reference" ).is<uf::stl::string>() && json["reference"].as<uf::stl::string>() == "parent" ) d.transformSet |= Description::REFERENCE;
		if ( ::at( json, "offset" ).as<bool>( false ) ) d.transformSet |= Description::OFFSET;
		if ( ::at( json, "reorient" ).as<bool>( false ) ) d.transformSet |= Description::REORIENT;
		if ( ::at( json, "parent" ).is<uf::stl::string>() ) d.anchor = json["parent"].as<uf::stl::string>();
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

	// an asset entry: a child (a JSON's), or what is loaded for it
	void readAsset( Description& d, const ext::json::Value& entry, const uf::stl::string& root, uf::description::Report* report ) {
		const bool object = ext::json::isObject( entry );
		const auto filename = object ? ::at( entry, "filename" ).as<uf::stl::string>( "" ) : entry.as<uf::stl::string>( "" );
		if ( filename.empty() ) return;
		const auto uri = uf::io::resolveURI( filename, root );
		const auto payload = uf::asset::resolveToPayload( uri );
		if ( payload.type == uf::asset::Type::JSON ) {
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
	void readAssets( Description& d, const ext::json::Value& json, const uf::stl::string& root, uf::description::Report* report ) {
		if ( ext::json::isArray( json ) ) ext::json::forEach( json, [&]( const ext::json::Value& entry ) { ::readAsset( d, entry, root, report ); } );
		else if ( ext::json::isObject( json ) ) ext::json::forEach( json, [&]( const uf::stl::string&, const ext::json::Value& list ) { // (by type: { "json": [ ... ], "lua": [ ... ] })
			ext::json::forEach( list, [&]( const ext::json::Value& entry ) { ::readAsset( d, entry, root, report ); } );
		});
	}

	// what a property says, read as its table reads it into a struct of its table's, as bytes; false: it is not one of its kind
	bool recordOf( const Path& path, const ext::json::Value& said, Scratch& scratch, Record& record ) {
		const auto& property = *path.property;
		void* object = scratch.of( *path.binding->table );
		if ( !uf::property::read( property, object, said ) ) return false;
		record.path = &path;
		record.hash = path.hash;
		record.mask = 0;
		if ( path.components && said.is_array() ) {
			uint8_t mask = 0;
			for ( size_t i = 0; i < std::min<size_t>( path.components, said.size() ); ++i ) if ( !said[i].is_null() ) mask |= 1u << i;
			if ( !mask ) return false; // (it says none of them)
			if ( mask != ( 1u << path.components ) - 1 ) record.mask = mask;
		}
		uf::stl::writer w( record.payload );
		property.codec->pack( property.in( object ), w );
		return true;
	}

	// walks what a description's keys say (`system` its root's): each property said, what holds them, and what nothing claims
	struct Walk {
		const Registry& r;
		uf::stl::unordered_map<uf::stl::string, const ext::json::Value*> said; // name (or one it was) -> its value
		uf::stl::vector<uf::stl::string> unclaimed;
		const ext::json::Value* nodes = nullptr;
		const ext::json::Value* id = nullptr;
		ext::json::Value left = ext::json::object(); // what nothing claims, as said

		void walk( const ext::json::Value& json, const uf::stl::string& prefix ) {
			ext::json::forEach( json, [&]( const uf::stl::string& key, const ext::json::Value& value ) {
				const auto path = prefix.empty() ? key : prefix + "." + key;
				// (an object where a property is a number and the properties under it are said: theirs, a scene's light.shadows.enabled past a light's light.shadows)
				if ( auto it = r.names.find( path ); it != r.names.end() ) {
					const bool under = ext::json::isObject( value ) && r.known.count( path ) && it->second.front()->property->codec->kind != uf::property::Kind::OTHER;
					if ( !under ) { said[path] = &value; return; }
				}
				if ( path == "graph.nodes" ) { nodes = &value; return; }
				if ( path == "io.id" ) { id = &value; return; }
				if ( !::says( value ) ) return;
				if ( r.known.count( path ) && ext::json::isObject( value ) ) return walk( value, path );
				unclaimed.emplace_back( ext::json::isObject( value ) && !r.known.count( path ) ? path + ".*" : path );
				if ( !path.starts_with( "system." ) ) ::made( left, path ) = value;
			});
		}
	};
}


uf::stl::string uf::description::Id::text() const {
	switch ( kind ) {
		case SOURCE: return FMT_FORMAT( "{}", value );
		case NODE: return FMT_FORMAT( "n{}", value );
		case LUMP: return FMT_FORMAT( "l{}", value );
		case STATIC: return FMT_FORMAT( "s{}", value );
		default: return "";
	}
}
uf::description::Id uf::description::Id::of( const uf::stl::string& text ) {
	Id id;
	if ( text.empty() ) return id;
	size_t start = 0;
	uint8_t kind = SOURCE;
	switch ( text[0] ) {
		case 'n': kind = NODE; start = 1; break;
		case 'l': kind = LUMP; start = 1; break;
		case 's': kind = STATIC; start = 1; break;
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
uf::description::Id uf::description::Id::of( const ext::json::Value& json ) {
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
	if ( json.is_string() ) return of( json.get<uf::stl::string>() );
	return {};
}

uint32_t uf::description::hashOf( const uf::stl::string& name ) { return uf::algo::fnv1a<uint32_t>( name ); }
uf::stl::vector<const uf::description::Path*> uf::description::paths( uint32_t hash ) {
	const auto& r = ::registry();
	uf::stl::vector<const Path*> out;
	auto it = std::lower_bound( r.paths.begin(), r.paths.end(), hash, []( const Path& p, uint32_t h ) { return p.hash < h; } );
	for ( ; it != r.paths.end() && it->hash == hash; ++it ) out.emplace_back( &*it );
	return out;
}
const uf::description::Path* uf::description::path( const uf::stl::string& name ) {
	const auto& r = ::registry();
	auto it = r.names.find( name );
	return it == r.names.end() || it->second.empty() ? nullptr : it->second.front();
}

uf::stl::vector<uf::description::Value> uf::description::valuesOf( const Values& values ) {
	uf::stl::vector<Value> out;
	uf::stl::reader r( values.bytes.data(), values.bytes.size() );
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
bool uf::description::find( const Values& values, uint32_t hash, Value& out ) {
	for ( const auto& value : valuesOf( values ) ) if ( value.hash == hash ) { out = value; return true; }
	return false;
}
void uf::description::put( Values& values, const Path& path, const void* field, uint8_t mask ) {
	auto list = ::records( values );
	list.erase( std::remove_if( list.begin(), list.end(), [&]( const Record& r ) { return r.hash == path.hash; } ), list.end() );
	auto& record = list.emplace_back();
	record.path = &path;
	record.hash = path.hash;
	record.mask = mask;
	uf::stl::writer w( record.payload );
	path.property->codec->pack( field, w );
	::encode( list, values );
}
void uf::description::put( Values& values, const Value& value ) {
	auto list = ::records( values );
	list.erase( std::remove_if( list.begin(), list.end(), [&]( const Record& r ) { return r.hash == value.hash; } ), list.end() );
	auto& record = list.emplace_back();
	record.path = ::pathOf( value.hash );
	record.hash = value.hash;
	record.mask = value.mask;
	record.payload.assign( value.data, value.data + value.size );
	::encode( list, values );
}
bool uf::description::erase( Values& values, uint32_t hash ) {
	auto list = ::records( values );
	const size_t was = list.size();
	list.erase( std::remove_if( list.begin(), list.end(), [&]( const Record& r ) { return r.hash == hash; } ), list.end() );
	if ( list.size() == was ) return false;
	::encode( list, values );
	return true;
}
bool uf::description::apply( const Value& value, const Path& path, void* field ) {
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
uf::stl::string uf::description::set( uf::Entity& entity, const Value& value ) {
	const auto list = paths( value.hash );
	if ( list.empty() ) return "no such property";
	const auto& path = *list.front();
	const auto bound = uf::property::find( entity, path.property->name );
	if ( !bound.binding ) return FMT_FORMAT( "it has no {}", path.property->name );
	if ( bound.property->codec->pack != path.property->codec->pack ) return FMT_FORMAT( "its {} is another type", path.property->name );
	if ( !apply( value, path, bound.property->in( bound.object ) ) ) return FMT_FORMAT( "its {} could not be read", path.property->name );
	if ( bound.binding->changed ) bound.binding->changed( entity, *bound.property );
	return "";
}
ext::json::Value uf::description::json( const Values& values, const uf::stl::string& name ) {
	const auto* p = path( name );
	Value value;
	if ( !p || !find( values, p->hash, value ) ) return ext::json::Value();
	Scratch scratch;
	void* object = scratch.of( *p->binding->table );
	auto reader = value.reader();
	if ( !p->property->codec->unpack( p->property->in( object ), reader ) ) return ext::json::Value();
	auto out = uf::property::write( *p->property, object );
	if ( value.mask && out.is_array() ) for ( size_t i = 0; i < out.size(); ++i ) if ( i >= 8 || !( value.mask & ( 1u << i ) ) ) out[i] = ext::json::Value();
	return out;
}

uf::stl::vector<const uf::description::Description*> uf::description::Description::chain() const {
	uf::stl::vector<const Description*> out{ this };
	for ( size_t i = 0; i < out.size(); ++i ) for ( const auto* prefab : out[i]->prefabs ) {
		if ( prefab && std::find( out.begin(), out.end(), prefab ) == out.end() ) out.emplace_back( prefab );
	}
	return out;
}
uf::stl::vector<const pod::Behavior*> uf::description::Description::bound() const {
	uf::stl::vector<const pod::Behavior*> out;
	for ( const auto* d : chain() ) for ( const auto* behavior : d->behaviors ) if ( std::find( out.begin(), out.end(), behavior ) == out.end() ) out.emplace_back( behavior );
	return out;
}
bool uf::description::Description::scripted() const {
	const auto* lua = ::behaviorOf( "LuaBehavior" );
	for ( const auto* d : chain() ) {
		for ( const auto& asset : d->assets ) if ( asset.type == uf::asset::Type::LUA ) return true;
		if ( lua && std::find( d->behaviors.begin(), d->behaviors.end(), lua ) != d->behaviors.end() ) return true;
	}
	return false;
}
bool uf::description::Description::graphed() const {
	for ( const auto* d : chain() ) for ( const auto& asset : d->assets ) if ( asset.type == uf::asset::Type::GRAPH ) return true;
	return false;
}
const uf::stl::string& uf::description::Description::named() const {
	for ( const auto* d : chain() ) if ( !d->name.empty() ) return d->name;
	return name;
}
const uf::stl::string& uf::description::Description::typed() const {
	for ( const auto* d : chain() ) if ( !d->type.empty() ) return d->type;
	return type;
}
bool uf::description::Description::ignored() const {
	for ( const auto* d : chain() ) if ( d->flags & IGNORE_SET ) return ( d->flags & IGNORE ) != 0;
	return false;
}
const uf::description::Description* uf::description::Description::delta( const Id& id ) const {
	for ( const auto& d : deltas ) if ( d.id == id ) return &d;
	return nullptr;
}

namespace {
	// a file's own: what it says at its root (its `system` block's where its root does not), its entity's keys (metadata, and its root as `system`)
	Description built( const ext::json::Value& file, const uf::stl::string& source, const uf::stl::string& root, uf::description::Report* report, bool nested, bool keep = false );
	void readEntities( Description& d, const ext::json::Value& json, const uf::stl::string& root, uf::description::Report* report, uf::stl::vector<Description>& into, bool ) {
		ext::json::forEach( json, [&]( const uf::stl::string& key, const ext::json::Value& value ) {
			if ( !ext::json::isObject( value ) ) return;
			const auto id = Id::of( key ); // (a graph's nodes by their IDs: uf::graph::idOf)
			if ( !id.valid() ) return ::note( report, FMT_FORMAT( "{}: {} is not an ID", d.source, key ) );
			auto entity = ::built( value, "", root, report, true );
			entity.id = id;
			into.emplace_back( std::move( entity ) );
		});
		std::stable_sort( into.begin(), into.end(), []( const Description& a, const Description& b ) { return a.id < b.id; } );
	}
	Description built( const ext::json::Value& file, const uf::stl::string& _source, const uf::stl::string& _root, uf::description::Report* report, bool nested, bool keep ) {
		Description d;
		if ( !ext::json::isObject( file ) ) return d;
		// (what is in its `system` block is at its root where that says nothing: a copy of it made only then)
		bool merges = false;
		ext::json::forEach( ::at( file, "system" ), [&]( const uf::stl::string& key, const ext::json::Value& ) { merges = merges || ext::json::isNull( ::at( file, key.c_str() ) ); } );
		ext::json::Value merged;
		if ( merges ) {
			merged = file;
			ext::json::forEach( ::at( file, "system" ), [&]( const uf::stl::string& key, const ext::json::Value& value ) { if ( ext::json::isNull( ::at( merged, key.c_str() ) ) ) merged[key] = value; } );
		}
		const ext::json::Value& json = merges ? merged : file;

		d.source = !_source.empty() ? _source : ::at( json, "source" ).as<uf::stl::string>( "" );
		const uf::stl::string root = !_root.empty() ? _root : !d.source.empty() ? uf::io::directory( d.source ) : ::at( json, "root" ).as<uf::stl::string>( "" );

		// imports: its prefabs, in order (as a chain is read: import, include, then imports and includes)
		uf::stl::vector<uf::stl::string> imports;
		for ( const char* key : { "import", "include" } ) if ( ::at( json, key ).is<uf::stl::string>() ) imports.emplace_back( json[key].as<uf::stl::string>() );
		for ( const char* key : { "imports", "includes" } ) ext::json::forEach( ::at( json, key ), [&]( const ext::json::Value& v ) { if ( v.is<uf::stl::string>() ) imports.emplace_back( v.as<uf::stl::string>() ); } );
		for ( const auto& name : imports ) {
			auto filename = uf::io::resolveURI( name, root );
			if ( uf::string::lowercase( uf::io::extension( filename, -1 ) ) == "pack" ) { const auto packed = uf::pack::rootOf( filename ); if ( !packed.empty() ) filename = packed; }
			const auto* prefab = uf::description::load( filename, report );
			if ( !prefab ) { ::note( report, FMT_FORMAT( "{}: its import {} is not there", d.source, filename ) ); continue; }
			d.prefabs.emplace_back( prefab );
		}

		if ( ::at( json, "name" ).is<uf::stl::string>() ) d.name = json["name"].as<uf::stl::string>();
		if ( ::at( json, "type" ).is<uf::stl::string>() ) d.type = json["type"].as<uf::stl::string>();
		d.id = Id::of( ::at( json, "id" ) );
		d.parent = Id::of( ::at( json, "parent" ) );
		if ( ::at( json, "ignore" ).is<bool>() ) d.flags |= Description::IGNORE_SET | ( json["ignore"].as<bool>() ? Description::IGNORE : 0 );
		if ( ::at( json, "static" ).is<bool>() ) d.flags |= Description::STATIC_SET | ( json["static"].as<bool>() ? Description::STATIC : 0 );
		if ( ::at( json, "next id" ).is_number() ) d.nextId = json["next id"].as<uint32_t>( 0 );
		ext::json::forEach( ::at( json, "behaviors" ), [&]( const ext::json::Value& name ) { if ( name.is<uf::stl::string>() ) ::addBehavior( d, name.as<uf::stl::string>(), report ); } );
		::readTransform( d, ::at( json, "transform" ) );
		::readAssets( d, ::at( json, "assets" ), root, report );

		// its entity's keys: its metadata (a file's of its own, where it names one), its root as `system` (but what is the file's)
		ext::json::Value view = ext::json::object();
		const auto& metadata = ::at( json, "metadata" );
		if ( metadata.is<uf::stl::string>() ) {
			uf::Serializer read;
			if ( read.readFromFile( uf::io::resolveURI( metadata.as<uf::stl::string>(), root ) ) ) view = (const ext::json::Value&) read;
		} else if ( ext::json::isObject( metadata ) ) view = metadata;
		ext::json::Value system = ext::json::object();
		ext::json::forEach( json, [&]( const uf::stl::string& key, const ext::json::Value& value ) {
			if ( !::among( ::FIELDS, key ) ) system[key] = value;
		});
		// (what its transform says that is not where it is: its system's, system.transform.track)
		ext::json::forEach( ::at( json, "transform" ), [&]( const uf::stl::string& key, const ext::json::Value& value ) { if ( !::among( ::TRANSFORM, key ) ) system["transform"][key] = value; } );
		if ( !system.empty() ) view["system"] = system;
		else if ( view.is_object() && view.contains( "system" ) ) ( (ext::json::base_value&) view ).erase( "system" );

		// older keys made as its tables read them, of what it says itself
		for ( const auto& binding : uf::property::bindings() ) if ( binding.upgrade ) binding.upgrade( view );

		const auto& r = ::registry();
		::Walk walk{ r };
		if ( ext::json::isObject( view ) ) walk.walk( view, "" );
		Scratch scratch;
		uf::stl::vector<Record> list;
		uf::stl::unordered_set<uint32_t> done;
		for ( const auto& [ name, value ] : walk.said ) {
			const auto& found = r.names.at( name );
			const auto* p = found.front();
			if ( done.count( p->hash ) ) continue;
			// (its own name over one it was, and the first it was)
			const ext::json::Value* said = nullptr;
			if ( auto it = walk.said.find( p->property->name ); it != walk.said.end() && !ext::json::isNull( *it->second ) ) said = it->second;
			for ( size_t i = 0; !said && i < p->property->formerly.size(); ++i ) if ( auto it = walk.said.find( p->property->formerly[i] ); it != walk.said.end() && !ext::json::isNull( *it->second ) ) said = it->second;
			done.insert( p->hash );
			if ( !said ) continue;
			Record record;
			if ( ::recordOf( *p, *said, scratch, record ) ) list.emplace_back( std::move( record ) );
			else if ( !said->is_array() || !p->components ) ::note( report, FMT_FORMAT( "{}: {} is not a {} ({})", d.source.empty() ? d.name : d.source, ext::json::encode( *said ), p->property->codec->type, p->property->name ) );
		}
		::encode( list, d.values );

		if ( walk.id && !ext::json::isNull( *walk.id ) && !d.id.valid() ) {
			d.id = Id::of( *walk.id );
			if ( !d.id.valid() ) ::note( report, FMT_FORMAT( "{}: its ID {} is not one (a number, or n, l or s and one)", d.source, ext::json::encode( *walk.id ) ) );
		}
		if ( walk.nodes ) ::readEntities( d, *walk.nodes, root, report, d.deltas, true );
		if ( ext::json::isObject( ::at( json, "entities" ) ) ) ::readEntities( d, json["entities"], root, report, d.entities, false );

		// what nothing claims: its scripts' to declare where it has some, else said (dev builds) and let go
		if ( !walk.unclaimed.empty() ) {
			const bool kept = keep || d.scripted();
			if ( kept && !walk.left.empty() ) {
				uf::stl::writer w( d.pending );
				uf::property::bytes::put( w, walk.left );
			}
			uf::stl::vector<uf::stl::string> keys;
			for ( const auto& key : walk.unclaimed ) if ( !kept || key.starts_with( "system." ) ) keys.emplace_back( key );
			if ( report ) report->unclaimed.insert( report->unclaimed.end(), keys.begin(), keys.end() );
		#if UF_DEV_ENV
			else if ( !keys.empty() ) {
				auto& collected = ::unclaimedKept();
				std::lock_guard<std::mutex> lock( collected.mutex );
				for ( const auto& key : keys ) collected.keys.emplace( key, d.source.empty() ? d.name : d.source );
			}
		#endif
		}
		return d;
	}

	void writeId( uf::stl::writer& w, const Id& id ) { w.u8( id.kind ); w.varint( id.value ); }
	Id readId( uf::stl::reader& r ) { Id id; id.kind = r.u8(); id.value = (uint32_t) r.varint(); if ( id.kind > Id::STATIC ) id = {}; return id; }
	void writeFloats( uf::stl::writer& w, const float* v, size_t n ) { for ( size_t i = 0; i < n; ++i ) uf::property::bytes::put( w, v[i] ); }
	void readFloats( uf::stl::reader& r, float* v, size_t n ) { for ( size_t i = 0; i < n; ++i ) uf::property::bytes::get( r, v[i] ); }
	constexpr uint32_t MAGIC = 0x53444655; // "UFDS"
	constexpr uint16_t VERSION = 3; // (3: a struct's values packed without their defaults, others refused; 2: what is under its file's folder said from there, ./x)

	// a path under `base` said from there (./x), so the bytes read the same wherever they are (a pack moved); and back
	uf::stl::string relativeTo( const uf::stl::string& uri, const uf::stl::string& base ) {
		if ( base.empty() || !uri.starts_with( base ) || uri.size() == base.size() ) return uri;
		return "./" + uri.substr( base.size() );
	}
	uf::stl::string resolvedFrom( const uf::stl::string& uri, const uf::stl::string& base ) {
		return uri.starts_with( "./" ) && !base.empty() ? base + uri.substr( 2 ) : uri;
	}
	uf::stl::string baseOf( const uf::stl::string& source ) {
		if ( source.empty() ) return "";
		const auto at = source.find_last_of( '/' );
		return at == uf::stl::string::npos ? uf::stl::string() : source.substr( 0, at + 1 );
	}

	void body( const Description& d, uf::stl::writer& w, const uf::stl::string& base ) {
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
			uf::property::bytes::put( w, asset.delay );
		}
		w.varint( d.children.size() );
		for ( const auto& child : d.children ) {
			::writeId( w, child.id );
			w.string( ::relativeTo( child.file, base ) );
			uf::property::bytes::put( w, child.delay );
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
	bool body( Description& d, uf::stl::reader& r, uf::description::Report* report, size_t depth, const uf::stl::string& base ) {
		if ( depth > 16 ) return false;
		d.name = r.string();
		d.type = r.string();
		d.id = ::readId( r );
		d.parent = ::readId( r );
		for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) {
			const auto uri = ::resolvedFrom( r.string(), base );
			const auto* prefab = uri.empty() ? nullptr : uf::description::load( uri, report );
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
			uf::property::bytes::get( r, asset.delay );
		}
		for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) {
			auto& child = d.children.emplace_back();
			child.id = ::readId( r );
			child.file = ::resolvedFrom( r.string(), base );
			uf::property::bytes::get( r, child.delay );
		}
		r.pad( 4 );
		const uint32_t size = r.u32();
		if ( !r.ok() || size > r.remaining() ) return false;
		uf::description::Values read;
		read.bytes.resize( size );
		r.bytes( read.bytes.data(), size );
		// (what this build does not know passed over; the rest in this build's order)
		auto list = ::records( read );
		const size_t was = list.size();
		list.erase( std::remove_if( list.begin(), list.end(), [&]( const Record& record ) {
			if ( record.path ) return false;
			::note( report, FMT_FORMAT( "{}: a value of a property this build does not have ({:08x}) passed over", d.name, record.hash ) );
			return true;
		}), list.end() );
		if ( list.size() != was || !std::is_sorted( list.begin(), list.end(), ::before ) ) ::encode( list, d.values );
		else d.values = std::move( read );
		const size_t pending = (size_t) r.varint();
		if ( !r.ok() || pending > r.remaining() ) return false;
		d.pending.resize( pending );
		r.bytes( d.pending.data(), pending );
		d.nextId = (uint32_t) r.varint();
		for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) if ( !::body( d.deltas.emplace_back(), r, report, depth + 1, base ) ) return false;
		for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) if ( !::body( d.entities.emplace_back(), r, report, depth + 1, base ) ) return false;
		return r.ok();
	}

	// what its values say as JSON, into an entity's keys (`system.*` at the file's root); what a vector does not say of its components, null
	void valuesInto( const uf::description::Values& values, ext::json::Value& metadata, ext::json::Value& root, const uf::stl::string& prefix = "" ) {
		Scratch scratch;
		for ( const auto& value : uf::description::valuesOf( values ) ) {
			const auto* p = ::pathOf( value.hash );
			if ( !p ) continue;
			const auto& name = p->property->name;
			if ( !prefix.empty() && !name.starts_with( prefix + "." ) ) continue;
			void* object = scratch.of( *p->binding->table );
			auto reader = value.reader();
			if ( !p->property->codec->unpack( p->property->in( object ), reader ) ) continue;
			auto json = uf::property::write( *p->property, object );
			if ( !prefix.empty() ) {
				auto& at = ::made( metadata, name.substr( prefix.size() + 1 ) );
				if ( value.mask && json.is_array() ) {
					if ( !at.is_array() ) at = ext::json::array();
					while ( at.size() < json.size() ) at.emplace_back();
					for ( size_t i = 0; i < json.size(); ++i ) if ( i < 8 && ( value.mask & ( 1u << i ) ) ) at[i] = json[i];
				} else at = json;
				continue;
			}
			if ( value.mask && json.is_array() ) for ( size_t i = 0; i < json.size(); ++i ) if ( i >= 8 || !( value.mask & ( 1u << i ) ) ) json[i] = ext::json::Value();
			if ( name.starts_with( "system." ) ) ::made( root, name.substr( 7 ) ) = json;
			else ::made( metadata, name ) = json;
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
			uf::stl::reader r( d.pending.data(), d.pending.size() );
			uf::property::bytes::get( r, metadata );
			if ( !ext::json::isObject( metadata ) ) metadata = ext::json::object();
		}
		::valuesInto( d.values, metadata, out );
		for ( const auto& delta : d.deltas ) ::made( metadata, "graph.nodes" )[delta.id.text()] = ::jsonOf( delta, true );
		if ( !metadata.empty() ) out["metadata"] = metadata;
		if ( !d.entities.empty() ) {
			auto& entities = out["entities"] = ext::json::object();
			for ( const auto& entity : d.entities ) entities[entity.id.text()] = ::jsonOf( entity, true );
		}
		if ( d.nextId ) out["next id"] = d.nextId;
		return out;
	}

	// the cache: each file's, by its name, read again once it changes (what is read before stays: others' prefabs point at it)
	struct Cache {
		std::recursive_mutex mutex;
		struct Entry { size_t mtime = 0; std::unique_ptr<Description> description; };
		uf::stl::unordered_map<uf::stl::string, Entry> entries;
		uf::stl::vector<std::unique_ptr<Description>> retired;
		uf::stl::unordered_set<uf::stl::string> building;
	};
	Cache& cache() { static auto* kept = new Cache; return *kept; } // (never let go: entities' descriptions point into it)
}

uf::description::Description uf::description::fromJson( const ext::json::Value& json, const uf::stl::string& source, const uf::stl::string& root, Report* report, bool pending ) {
	return ::built( json, source, root, report, false, pending );
}
void uf::description::toStream( const Description& d, uf::stl::writer& w ) {
	w.u32( ::MAGIC );
	w.u16( ::VERSION );
	w.u16( 0 );
	::body( d, w, ::baseOf( d.source ) );
}
uf::stl::vector<uint8_t> uf::description::toStream( const Description& d ) {
	uf::stl::writer w;
	toStream( d, w );
	return w.data();
}
bool uf::description::fromStream( Description& d, uf::stl::reader& r, Report* report ) {
	if ( r.u32() != ::MAGIC ) return false;
	const uint16_t version = r.u16();
	if ( version != ::VERSION ) { ::note( report, version > ::VERSION ? "a description from a newer build" : "a description from an older build (a struct's values were packed otherwise)" ); return false; }
	r.u16();
	const auto source = d.source; // (what it is read as: what ./x is from)
	if ( !::body( d, r, report, 0, ::baseOf( source ) ) ) return false;
	if ( !source.empty() ) d.source = source;
	return true;
}
uf::stl::vector<uint8_t> uf::description::streamOf( const ext::json::Value& json, const uf::stl::string& source, Report* report ) {
	return toStream( fromJson( json, source, "", report ) );
}
uf::description::Description uf::description::fromStream( const uf::stl::vector<uint8_t>& bytes, Report* report, const uf::stl::string& source ) {
	Description d;
	d.source = source;
	uf::stl::reader r( bytes.data(), bytes.size() );
	if ( !fromStream( d, r, report ) ) ::note( report, "not a description's bytes" );
	return d;
}
ext::json::Value uf::description::toJson( const Description& d ) { return ::jsonOf( d, false ); }

ext::json::Value uf::description::under( const uf::stl::vector<const Description*>& layers, const uf::stl::string& prefix ) {
	ext::json::Value out, root;
	static_cast<ext::json::base_value&>( out ) = ext::json::base_value::object(); // ({} when it says nothing: what reads it reads an object)
	for ( const auto* layer : layers ) ::valuesInto( layer->values, out, root, prefix );
	if ( prefix == "graph" ) {
		uf::stl::unordered_set<uint32_t> written;
		for ( auto it = layers.rbegin(); it != layers.rend(); ++it ) for ( const auto& delta : (*it)->deltas ) {
			if ( !written.insert( delta.id.value ).second ) continue;
			::made( out, "nodes" )[delta.id.text()] = ::jsonOf( delta, true );
		}
	}
	return out;
}
ext::json::Value uf::description::under( const Description& d, const uf::stl::string& prefix ) {
	auto layers = d.chain();
	std::reverse( layers.begin(), layers.end() );
	return under( layers, prefix );
}

namespace {
	// a value over the one under it: whole, or its components said over those under it
	void valueOver( uf::stl::vector<Record>& list, const Record& record ) {
		auto under = std::find_if( list.begin(), list.end(), [&]( const Record& r ) { return r.hash == record.hash; } );
		if ( under == list.end() ) { list.emplace_back( record ); return; }
		const auto* path = record.path;
		if ( record.mask && path && path->property->codec->merge ) {
			Scratch scratch;
			void* field = path->property->in( scratch.of( *path->binding->table ) );
			const uf::description::Value below{ under->hash, under->mask, under->payload.data(), (uint32_t) under->payload.size() };
			const uf::description::Value above{ record.hash, record.mask, record.payload.data(), (uint32_t) record.payload.size() };
			if ( uf::description::apply( below, *path, field ) && uf::description::apply( above, *path, field ) ) {
				uint8_t mask = under->mask ? (uint8_t) ( under->mask | record.mask ) : 0;
				if ( mask == ( 1u << path->components ) - 1 ) mask = 0;
				under->mask = mask;
				under->payload.clear();
				uf::stl::writer w( under->payload );
				path->property->codec->pack( field, w );
				return;
			}
		}
		*under = record;
	}
	// where it is, as an entity's load composes the two: a part said replaces, an offset adds to what is under it (over none, it stays an offset). One transform can't
	// say an offset of a part over one placed outright that says nothing of that part: it is taken as placed
	void transformOver( Description& into, const Description& over ) {
		constexpr uint8_t PARTS = Description::POSITION | Description::ORIENTATION | Description::SCALE;
		into.transformSet |= over.transformSet & ( Description::REFERENCE | Description::REORIENT );
		if ( !over.anchor.empty() ) into.anchor = over.anchor;
		const uint8_t said = over.transformSet & PARTS;
		if ( !said ) return;
		auto& t = into.transform;
		const auto& o = over.transform;
		if ( ( over.transformSet & Description::OFFSET ) && ( into.transformSet & PARTS ) ) {
			if ( said & Description::POSITION ) t.position = ( into.transformSet & Description::POSITION ) ? t.position + o.position : o.position;
			if ( said & Description::ORIENTATION ) t.orientation = ( into.transformSet & Description::ORIENTATION ) ? uf::quaternion::multiply( o.orientation, t.orientation ) : o.orientation;
			into.transformSet |= said & ( Description::POSITION | Description::ORIENTATION ); // (an offset moves and turns, it does not scale)
			return;
		}
		if ( said & Description::POSITION ) t.position = o.position;
		if ( said & Description::ORIENTATION ) t.orientation = o.orientation;
		if ( said & Description::SCALE ) t.scale = o.scale;
		into.transformSet = (uint8_t) ( ( into.transformSet & ~Description::OFFSET ) | said | ( over.transformSet & Description::OFFSET ) );
	}
	// each over the one of its ID (one it has none of, added), in order of their IDs
	void byIdOver( uf::stl::vector<Description>& into, const uf::stl::vector<Description>& over ) {
		for ( const auto& d : over ) {
			auto it = std::find_if( into.begin(), into.end(), [&]( const Description& e ) { return e.id == d.id; } );
			if ( it != into.end() ) uf::description::overlay( *it, d );
			else into.emplace_back( d );
		}
		std::stable_sort( into.begin(), into.end(), []( const Description& a, const Description& b ) { return a.id < b.id; } );
	}
}
void uf::description::overlay( Description& into, const Description& over ) {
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
	// (what it loads by its URI, what it makes by its file or ID: its entry over the one under it)
	for ( const auto& asset : over.assets ) {
		auto it = std::find_if( into.assets.begin(), into.assets.end(), [&]( const uf::description::Asset& a ) { return a.uri == asset.uri; } );
		if ( it != into.assets.end() ) *it = asset; else into.assets.emplace_back( asset );
	}
	for ( const auto& child : over.children ) {
		auto it = std::find_if( into.children.begin(), into.children.end(), [&]( const uf::description::Child& c ) { return c.file == child.file && c.id == child.id; } );
		if ( it != into.children.end() ) *it = child; else into.children.emplace_back( child );
	}
	// (what nothing claims: its scripts read the nearest over the farthest, as pendingOf does)
	if ( into.pending.empty() ) into.pending = over.pending;
	else if ( !over.pending.empty() ) {
		ext::json::Value under, said;
		uf::stl::reader a( into.pending.data(), into.pending.size() ), b( over.pending.data(), over.pending.size() );
		uf::property::bytes::get( a, under );
		uf::property::bytes::get( b, said );
		ext::json::overlay( under, said );
		into.pending.clear();
		uf::stl::writer w( into.pending );
		uf::property::bytes::put( w, under );
	}
	into.nextId = std::max( into.nextId, over.nextId );
	::byIdOver( into.entities, over.entities );
	::byIdOver( into.deltas, over.deltas );
}

uf::description::Builder& uf::description::Builder::name( const uf::stl::string& v ) { built.name = v; return *this; }
uf::description::Builder& uf::description::Builder::type( const uf::stl::string& v ) { built.type = v; return *this; }
uf::description::Builder& uf::description::Builder::id( const Id& v ) { built.id = v; return *this; }
uf::description::Builder& uf::description::Builder::parent( const Id& v ) { built.parent = v; return *this; }
uf::description::Builder& uf::description::Builder::prefab( const uf::stl::string& uri ) {
	const auto* prefab = uf::description::load( uri, &reported );
	if ( prefab ) built.prefabs.emplace_back( prefab );
	else reported.messages.emplace_back( FMT_FORMAT( "its import {} is not there", uri ) );
	return *this;
}
uf::description::Builder& uf::description::Builder::prefab( const Description* prefab ) { if ( prefab ) built.prefabs.emplace_back( prefab ); return *this; }
uf::description::Builder& uf::description::Builder::behavior( const uf::stl::string& v ) { ::addBehavior( built, v, &reported ); return *this; }
uf::description::Builder& uf::description::Builder::set( const uf::stl::string& name, const uf::property::Codec& codec, const void* value ) {
	const auto* p = uf::description::path( name );
	if ( !p ) { reported.messages.emplace_back( FMT_FORMAT( "nothing has a {}", name ) ); return *this; }
	const auto& property = *p->property;
	// a named number given by its name
	if ( !property.names.empty() && codec.kind == uf::property::Kind::STRING && ( property.codec->kind == uf::property::Kind::INT || property.codec->kind == uf::property::Kind::UINT ) ) {
		const auto& text = *(const uf::stl::string*) value;
		const auto named = std::find_if( property.names.begin(), property.names.end(), [&]( const uf::property::Name& n ) { return text == n.name; } );
		if ( named == property.names.end() ) { reported.messages.emplace_back( FMT_FORMAT( "{} is not a name of {}", text, name ) ); return *this; }
		uf::stl::writer w;
		if ( property.codec->kind == uf::property::Kind::INT ) w.zigzag( named->value ); else w.varint( (uint64_t) named->value );
		Scratch scratch;
		void* field = property.in( scratch.of( *p->binding->table ) );
		uf::stl::reader r( w.data().data(), w.data().size() );
		if ( !property.codec->unpack( field, r ) ) return *this;
		uf::description::put( built.values, *p, field );
		return *this;
	}
	if ( property.codec->pack != codec.pack ) { reported.messages.emplace_back( FMT_FORMAT( "{} is a {}, not a {}", name, property.codec->type, codec.type ) ); return *this; }
	uf::description::put( built.values, *p, value );
	return *this;
}
uf::description::Builder& uf::description::Builder::keys( const ext::json::Value& metadata, const uf::stl::string& source, const uf::stl::string& root ) {
	if ( !ext::json::isObject( metadata ) || metadata.empty() ) return *this;
	ext::json::Value file;
	file["metadata"] = metadata;
	auto read = uf::description::fromJson( file, source, root, &reported, built.scripted() ); // (what nothing claims kept for its scripts)
	if ( built.pending.empty() ) built.pending = std::move( read.pending );
	// its values over what was set
	auto list = ::records( built.values );
	for ( auto& record : ::records( read.values ) ) {
		list.erase( std::remove_if( list.begin(), list.end(), [&]( const Record& r ) { return r.hash == record.hash; } ), list.end() );
		list.emplace_back( std::move( record ) );
	}
	::encode( list, built.values );
	if ( read.id.valid() && !built.id.valid() ) built.id = read.id;
	built.behaviors.insert( built.behaviors.end(), read.behaviors.begin(), read.behaviors.end() );
	return *this;
}
uf::description::Builder& uf::description::Builder::position( const pod::Vector3f& v ) { built.transform.position = v; built.transformSet |= Description::POSITION; return *this; }
uf::description::Builder& uf::description::Builder::orientation( const pod::Quaternion<>& v ) { built.transform.orientation = v; built.transformSet |= Description::ORIENTATION; return *this; }
uf::description::Builder& uf::description::Builder::scale( const pod::Vector3f& v ) { built.transform.scale = v; built.transformSet |= Description::SCALE; return *this; }
uf::description::Builder& uf::description::Builder::referenced() { built.transformSet |= Description::REFERENCE; return *this; }
uf::description::Builder& uf::description::Builder::asset( const uf::stl::string& uri, bool bind, float delay ) {
	const auto payload = uf::asset::resolveToPayload( uri );
	if ( payload.type == uf::asset::Type::JSON ) return child( uri, delay > 0.0f ? delay : -1.0f );
	auto& asset = built.assets.emplace_back();
	asset.uri = uri;
	asset.type = (uint8_t) payload.type;
	asset.bind = bind;
	asset.delay = delay;
	return *this;
}
uf::description::Builder& uf::description::Builder::child( const uf::stl::string& file, float delay ) { built.children.push_back( { {}, file, delay } ); return *this; }
uf::description::Builder& uf::description::Builder::entity( Description&& d ) {
	built.entities.emplace_back( std::move( d ) );
	std::stable_sort( built.entities.begin(), built.entities.end(), []( const Description& a, const Description& b ) { return a.id < b.id; } );
	return *this;
}
uf::description::Builder& uf::description::Builder::delta( Description&& d ) {
	built.deltas.emplace_back( std::move( d ) );
	std::stable_sort( built.deltas.begin(), built.deltas.end(), []( const Description& a, const Description& b ) { return a.id < b.id; } );
	return *this;
}

namespace {
	constexpr uint32_t NATIVE = 0x4E444655; // "UFDN": a description's bytes, after its JSON's hash
}
uf::stl::string uf::description::nativeOf( const uf::stl::string& filename ) {
	auto layout = uf::vfs::layoutOf( filename );
	// (one not under data/: by its scheme and place, user/tmp/...)
	if ( layout.empty() ) {
		uf::stl::string prefix, relative;
		uf::io::splitUri( filename, prefix, relative );
		if ( prefix.size() <= 3 || !prefix.ends_with( "://" ) ) return "";
		while ( !relative.empty() && relative.front() == '/' ) relative.erase( 0, 1 );
		layout = prefix.substr( 0, prefix.size() - 3 ) + "/" + relative;
	}
	return "cache://" + uf::io::replace_extension( layout, "desc" );
}
bool uf::description::convert( const uf::stl::string& filename ) {
	const auto native = nativeOf( filename );
	if ( native.empty() ) return false;
	uf::stl::vector<uint8_t> json;
	if ( !uf::vfs::read( filename, json ) || json.empty() ) return false;
	Report report;
	const auto* d = load( filename, &report );
	if ( !d ) return false;
	uf::stl::writer w;
	w.write<uint32_t>( ::NATIVE );
	w.write<uint32_t>( uf::algo::fnv1a_bytes<uint32_t>( json.data(), json.size() ) );
	const auto bytes = toStream( *d );
	w.write( bytes.data(), bytes.size() );
	return uf::io::write( native, w.data().data(), w.data().size() ) == w.data().size();
}
size_t uf::description::convertAll( const uf::stl::string& folder ) {
	uf::stl::string prefix, relative;
	uf::io::splitUri( folder, prefix, relative );
	size_t made = 0;
	for ( const auto& file : uf::vfs::list( folder, ".json", true ) ) {
		const auto path = prefix + file;
		if ( path.find( "/zz_" ) != uf::stl::string::npos || uf::io::filename( path ) == "graph.json" || uf::io::filename( path ) == "pack.json" ) continue;
		made += convert( path );
	}
	return made;
}
bool uf::description::readNative( const uf::stl::string& filename, Description& d, Report* report ) {
	const auto native = nativeOf( filename );
	if ( native.empty() || !uf::io::exists( native ) ) return false;
	uf::stl::vector<uint8_t> json, bytes;
	if ( !uf::vfs::read( filename, json ) || !uf::vfs::read( native, bytes ) || bytes.size() < 8 ) return false;
	uf::stl::reader r( bytes.data(), bytes.size() );
	if ( r.u32() != ::NATIVE || r.u32() != uf::algo::fnv1a_bytes<uint32_t>( json.data(), json.size() ) ) return false; // (made of what its JSON was)
	d.source = filename;
	return fromStream( d, r, report );
}

const uf::description::Description* uf::description::load( const uf::stl::string& filename, Report* report ) {
	auto& kept = ::cache();
	std::lock_guard<std::recursive_mutex> lock( kept.mutex );
	const size_t mtime = uf::io::mtime( filename );
	auto it = kept.entries.find( filename );
	// (kept while neither it nor what it imports changed: a template's change reaches what imports it)
	std::function<bool( const Description& )> fresh = [&]( const Description& d ) {
		for ( const auto* prefab : d.prefabs ) {
			if ( !prefab || prefab->source.empty() ) continue;
			auto at = kept.entries.find( prefab->source );
			if ( at == kept.entries.end() || at->second.description.get() != prefab || at->second.mtime != uf::io::mtime( prefab->source ) || !fresh( *prefab ) ) return false;
		}
		return true;
	};
	if ( it != kept.entries.end() && it->second.mtime == mtime && it->second.description && fresh( *it->second.description ) ) return it->second.description.get();
	if ( kept.building.count( filename ) ) { ::note( report, FMT_FORMAT( "{} imports itself", filename ) ); return nullptr; }
	kept.building.insert( filename );
	std::unique_ptr<Description> made;
	// (a pack's entry written as its bytes)
	if ( uf::vfs::format( filename ) == "native" ) {
		uf::stl::vector<uint8_t> bytes;
		auto native = std::make_unique<Description>();
		native->source = filename;
		const bool read = uf::vfs::read( filename, bytes ) && !bytes.empty();
		uf::stl::reader r( bytes.data(), bytes.size() );
		if ( !read || !fromStream( *native, r, report ) ) { ::note( report, FMT_FORMAT( "{}: not a description's bytes", filename ) ); kept.building.erase( filename ); return nullptr; }
		made = std::move( native );
	}
#if UF_ENV_DREAMCAST
	// (its bytes, where they are made of what its JSON is now: what this build lacks of them passed over quietly, a PC's own)
	{
		auto native = std::make_unique<Description>();
		Report quiet;
		if ( !made && readNative( filename, *native, &quiet ) ) { made = std::move( native ); UF_MSG_DEBUG( "Description: {} read from its bytes ({} values this build passed over)", filename, quiet.messages.size() ); }
	}
#endif
	if ( !made ) {
		uf::Serializer json;
		if ( !json.readFromFile( filename ) || !ext::json::isObject( json ) ) { kept.building.erase( filename ); return nullptr; }
		made = std::make_unique<Description>( ::built( json, filename, "", report, false ) );
	}
	kept.building.erase( filename );
	auto& entry = kept.entries[filename];
	if ( entry.description ) kept.retired.emplace_back( std::move( entry.description ) );
	entry.mtime = mtime;
	entry.description = std::move( made );
	return entry.description.get();
}
void uf::description::clear() {
	auto& kept = ::cache();
	std::lock_guard<std::recursive_mutex> lock( kept.mutex );
	for ( auto& [ name, entry ] : kept.entries ) if ( entry.description ) kept.retired.emplace_back( std::move( entry.description ) );
	kept.entries.clear();
}
void uf::description::forget( const uf::stl::string& filename ) {
	auto& kept = ::cache();
	std::lock_guard<std::recursive_mutex> lock( kept.mutex );
	auto it = kept.entries.find( filename );
	if ( it == kept.entries.end() ) return;
	if ( it->second.description ) kept.retired.emplace_back( std::move( it->second.description ) );
	kept.entries.erase( it );
}
uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> uf::description::unclaimed() {
	auto& kept = ::unclaimedKept();
	std::lock_guard<std::mutex> lock( kept.mutex );
	uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> out( kept.keys.begin(), kept.keys.end() );
	kept.keys.clear();
	return out;
}

// a pack's description: a folder's JSON as its bytes (one that reads wholly as a description), and back (what is beside it said from there)
namespace {
	void relative( ext::json::Value& json, const uf::stl::string& base ) {
		if ( json.is_string() ) { const auto said = json.as<uf::stl::string>(); if ( !base.empty() && said.starts_with( base ) && said.size() > base.size() ) json = "./" + said.substr( base.size() ); }
		else if ( json.is_array() || json.is_object() ) ext::json::forEach( json, [&]( ext::json::Value& item ) { relative( item, base ); } );
	}
	static uf::StaticInitialization DescriptionConverter( []{
		uf::pack::Converter converter;
		converter.pack = []( const uf::stl::string& path, const ext::json::Value& json, const uf::stl::string& at, uf::stl::vector<uint8_t>& bytes ) {
			if ( !path.ends_with( ".json" ) || uf::io::filename( path ) == "graph.json" || uf::io::filename( path ) == "pack.json" ) return false;
			uf::description::Report report;
			const auto d = uf::description::fromJson( json, at, "", &report );
			if ( !report.unclaimed.empty() || !report.messages.empty() ) return false;
			bytes = uf::description::toStream( d );
			return true;
		};
		converter.unpack = []( const uf::stl::string& path, const uf::stl::vector<uint8_t>& bytes, const uf::stl::string& at, ext::json::Value& json ) {
			if ( bytes.size() < 4 ) return false;
			uf::stl::reader r( bytes.data(), bytes.size() );
			uf::description::Description d;
			d.source = at;
			if ( !uf::description::fromStream( d, r ) ) return false;
			json = uf::description::toJson( d );
			::relative( json, ::baseOf( at ) );
			return true;
		};
		uf::pack::registerConverter( converter );
	} );
}
